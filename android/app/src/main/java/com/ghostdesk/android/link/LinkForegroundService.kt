package com.ghostdesk.android.link

import android.app.KeyguardManager
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.media.AudioManager
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.os.SystemClock
import androidx.core.app.NotificationCompat
import androidx.core.app.ServiceCompat
import androidx.core.content.ContextCompat
import com.ghostdesk.android.MainActivity
import com.ghostdesk.android.call.CallCapture
import com.ghostdesk.android.call.CallPhase
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.remote.RemoteAccessibilityService
import com.ghostdesk.android.remote.RemoteSession
import com.ghostdesk.android.remote.phoneSound
import java.security.SecureRandom
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

private const val TICK_MS = 500L
private const val PING_EVERY = 40 // ticks
private const val CONNECT_MS = 20_000L
/** For the last message to leave. */
private const val LINGER_MS = 1_000L
private const val ONGOING = "ghostdesk_link_on"
private const val ASKS = "ghostdesk_link_ask"
private const val ONGOING_ID = 4216
private const val ASK_ID = 4217
private const val STOP = "com.ghostdesk.android.link.STOP"

/** The words of the question, on screen and as a notification. */
internal fun linkQuestion(name: String) = "A browser ($name) wants to see and control this phone."

/**
 * The control link of this phone with its relays, connection, screen and input, once per process
 * (`NearbyHub.extras.link`). Its own parts run on the main thread.
 */
internal class BrowserLinkHub(private val context: Context) {
    private val main = Handler(Looper.getMainLooper())
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private val random = SecureRandom()
    private val keyguard = context.getSystemService(KeyguardManager::class.java)
    private val audio = context.getSystemService(AudioManager::class.java)
    private val calls get() = NearbyHub.calls
    private var wire: LinkWire? = null

    @Volatile
    private var peer: LinkPeer? = null
    private var capture: CallCapture? = null
    private var consent: Intent? = null
    private var connected = false
    private var locked = false
    private var asked = ""
    private var ticks = 0

    @Volatile
    private var session: RemoteSession? = null

    private val link = BrowserLink(
        SystemClock::elapsedRealtime, { System.currentTimeMillis() / 1000 },
        { ByteArray(32).also(random::nextBytes) }, { calls.state.value.phase != CallPhase.IDLE || NearbyHub.live.state.value.phase != CallPhase.IDLE },
        { text -> wire?.send(text) }, { signal -> peer?.take(signal) }
    )
    val shown get() = link.shown

    /** From the foreground service, which needs its type: also while [projectionReady] takes the screen. */
    val projecting: Boolean get() = consent != null || link.shown.value.phase == LinkPhase.LIVE

    init {
        scope.launch { link.shown.collect(::follow) }
        scope.launch {
            // An incoming call only rings; answering it, or calling, ends the link.
            calls.state.collect { if (it.phase != CallPhase.IDLE && it.phase != CallPhase.RINGING_IN) link.stop("call") }
        }
        scope.launch {
            while (true) {
                delay(TICK_MS)
                if (link.shown.value.active) tick()
            }
        }
    }

    /* ---- the owner; main thread ---- */

    /** Why no link was made, else null. */
    fun create(): String? {
        val secret = link.create() ?: return "End the call first."
        drop()
        var made: LinkWire? = null
        made = LinkWire.of(secret, NativeLinkCrypto) { text -> main.post { if (wire === made) link.receive(text) } }
        if (made == null) {
            link.stop("unavailable")
            return "A control link is not available on this phone."
        }
        wire = made
        made.start()
        LinkForegroundService.start(context)
        return null
    }

    fun agree() = link.agree()
    fun refuse() = link.refuse()
    fun stop() = link.stop()

    /** Android's consent came. */
    fun share(data: Intent) {
        if (link.shown.value.phase != LinkPhase.ASKED) return
        link.agree()
        consent = data
        LinkForegroundService.start(context)
    }

    /* ---- the connection ---- */

    /** From the foreground service, which now has the type that Android wants. */
    fun projectionReady() {
        val data = consent ?: return
        consent = null
        if (!link.letIn()) return
        try {
            val engine = calls.engine
            val screen = CallCapture(
                context, engine, data,
                size = { _, _ -> main.post { size() } },
                ended = { main.post { link.stop("ended") } }
            )
            capture = screen
            session = RemoteSession(
                false, { RemoteAccessibilityService.hands() }, { a -> phoneSound(audio, a) }, { keyguard.isKeyguardLocked },
                SystemClock::elapsedRealtime
            ) { peer?.tell(it.toString()) }
            connected = false
            lateinit var made: LinkPeer
            made = LinkPeer(
                engine,
                send = { signal -> main.post { if (peer === made) link.signalled(signal) } },
                connection = { ok ->
                    main.post {
                        if (peer !== made) return@post
                        if (ok) connected = true else link.stop(if (connected) "ended" else "noway")
                    }
                },
                opened = { main.post { if (peer === made) opened() } },
                message = { bytes ->
                    val now = session
                    if (now != null && !linkPacket(now, bytes)) main.post { if (peer === made) link.stop("ended") }
                }
            )
            peer = made
            made.offer(screen.track)
            main.postDelayed({ if (peer === made && !connected) link.stop("noway") }, CONNECT_MS)
        } catch (e: Exception) {
            AppLog.w("Link", "The screen cannot be shared: ${e.javaClass.simpleName}")
            projectionFailed()
        }
    }

    fun projectionFailed() {
        consent = null
        link.stop("unavailable")
    }

    private fun opened() {
        size()
        if (RemoteAccessibilityService.hands() == null) peer?.tell("""{"t":"need","what":"accessibility"}""")
        locked = keyguard.isKeyguardLocked
        peer?.tell("""{"t":"locked","on":$locked}""")
    }

    private fun size() {
        val screen = capture ?: return
        peer?.tell("""{"t":"size","w":${screen.width},"h":${screen.height}}""")
    }

    private fun tick() {
        link.tick()
        if (++ticks % PING_EVERY == 0) wire?.ping()
        if (peer != null && keyguard.isKeyguardLocked != locked) {
            locked = !locked
            peer?.tell("""{"t":"locked","on":$locked}""")
        }
    }

    /* ---- following the state ---- */

    private fun follow(now: LinkShown) {
        ask(if (now.phase == LinkPhase.ASKED && !now.agreed) now.name else "")
        if (now.active) {
            if (now.phase == LinkPhase.LIVE) LinkForegroundService.update(context)
            return
        }
        if (now.phase != LinkPhase.ENDED) return
        drop()
        LinkForegroundService.stop()
    }

    /** Lets go of the connection, the screen and, a moment later, the relays. */
    private fun drop() {
        consent = null
        session?.let { it.stop(); it.end() }
        session = null
        val screen = capture
        val connection = peer
        capture = null
        peer = null
        val free = { runCatching { screen?.close() }; Unit }
        connection?.close { main.post(free) } ?: free()
        val relays = wire ?: return
        wire = null
        main.postDelayed(relays::close, LINGER_MS)
    }

    private fun ask(name: String) {
        if (name == asked) return
        asked = name
        val manager = context.getSystemService(NotificationManager::class.java) ?: return
        if (name.isEmpty()) return manager.cancel(ASK_ID)
        try {
            manager.createNotificationChannel(NotificationChannel(ASKS, "Screen requests of a browser", NotificationManager.IMPORTANCE_HIGH))
            val open = PendingIntent.getActivity(context, 0, Intent(context, MainActivity::class.java), PendingIntent.FLAG_IMMUTABLE)
            manager.notify(
                ASK_ID, NotificationCompat.Builder(context, ASKS)
                    .setSmallIcon(android.R.drawable.stat_sys_warning)
                    .setContentTitle(linkQuestion(name))
                    .setStyle(NotificationCompat.BigTextStyle().bigText(linkQuestion(name)))
                    .setContentIntent(open)
                    .setPriority(NotificationCompat.PRIORITY_HIGH)
                    .setOngoing(true)
                    .build()
            )
        } catch (e: Exception) {
            AppLog.w("Link", "A question cannot be shown: ${e.javaClass.simpleName}")
        }
    }
}

/**
 * Runs while a link is there, so that Android keeps the app and its relays; with the projection type while a browser
 * sees the screen. It stops itself.
 */
class LinkForegroundService : Service() {
    private var lastStart = 0

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        lastStart = startId
        NearbyHub.settings(this)
        val hub = NearbyHub.extras.link
        if (intent?.action == STOP) hub.stop()
        running = this
        if (!show(hub)) return START_NOT_STICKY
        if (!hub.shown.value.active) end() else if (hub.projecting) hub.projectionReady()
        return START_NOT_STICKY
    }

    /** Android demands the notification after every start, also when the link is already gone. */
    private fun show(hub: BrowserLinkHub): Boolean {
        getSystemService(NotificationManager::class.java)
            ?.createNotificationChannel(NotificationChannel(ONGOING, "Control link", NotificationManager.IMPORTANCE_LOW))
        val open = PendingIntent.getActivity(this, 0, Intent(this, MainActivity::class.java), PendingIntent.FLAG_IMMUTABLE)
        val stop = PendingIntent.getService(
            this, 0, Intent(this, LinkForegroundService::class.java).setAction(STOP), PendingIntent.FLAG_IMMUTABLE
        )
        val now = hub.shown.value
        val notification = NotificationCompat.Builder(this, ONGOING)
            .setSmallIcon(android.R.drawable.stat_sys_warning)
            .setContentTitle(if (now.phase == LinkPhase.LIVE) "${now.name} controls this phone in a browser" else "A control link is open")
            .setContentIntent(open)
            .addAction(0, "Stop", stop)
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setForegroundServiceBehavior(NotificationCompat.FOREGROUND_SERVICE_IMMEDIATE)
            .build()
        val type = if (hub.projecting) ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION
        else ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE
        return try {
            ServiceCompat.startForeground(this, ONGOING_ID, notification, type)
            true
        } catch (e: Exception) {
            AppLog.w("Link", "Android refused the foreground service: ${e.javaClass.simpleName}")
            if (hub.projecting) hub.projectionFailed()
            end()
            false
        }
    }

    private fun end() {
        running = null
        if (stopSelfResult(lastStart)) ServiceCompat.stopForeground(this, ServiceCompat.STOP_FOREGROUND_REMOVE)
    }

    override fun onDestroy() {
        running = null
        super.onDestroy()
    }

    companion object {
        private var running: LinkForegroundService? = null

        /** Also to change the type. */
        fun start(context: Context) {
            try {
                ContextCompat.startForegroundService(context, Intent(context, LinkForegroundService::class.java))
            } catch (e: Exception) {
                AppLog.w("Link", "The foreground service cannot start: ${e.javaClass.simpleName}")
            }
        }

        /** The notification says who is in. */
        internal fun update(context: Context) {
            running?.let { it.show(NearbyHub.extras.link) } ?: start(context)
        }

        /** The link is gone. Main thread. */
        fun stop() {
            running?.end()
        }
    }
}
