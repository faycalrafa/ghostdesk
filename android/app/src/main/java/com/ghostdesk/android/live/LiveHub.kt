package com.ghostdesk.android.live

import android.app.KeyguardManager
import android.content.Context
import android.content.Intent
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.PowerManager
import android.os.SystemClock
import android.widget.Toast
import com.ghostdesk.android.call.CALL_SERVICE
import com.ghostdesk.android.call.CallBridge
import com.ghostdesk.android.call.CallDatagramBridge
import com.ghostdesk.android.call.CallDatagrams
import com.ghostdesk.android.call.CallEngine
import com.ghostdesk.android.call.CallLines
import com.ghostdesk.android.call.CallMedia
import com.ghostdesk.android.call.CallNotices
import com.ghostdesk.android.call.CallPeer
import com.ghostdesk.android.call.CallPeople
import com.ghostdesk.android.call.CallPhase
import com.ghostdesk.android.call.CallService
import com.ghostdesk.android.call.CallState
import com.ghostdesk.android.call.ChannelCallWire
import com.ghostdesk.android.call.PictureShare
import com.ghostdesk.android.call.Pictures
import com.ghostdesk.android.call.SCREEN_LINE
import com.ghostdesk.android.call.ScreenShare
import com.ghostdesk.android.call.ScreenTrack
import com.ghostdesk.android.call.TURN_WAIT_MS
import com.ghostdesk.android.call.Way
import com.ghostdesk.android.call.awaitTurn
import com.ghostdesk.android.call.callEndWords
import com.ghostdesk.android.call.ownWay
import com.ghostdesk.android.call.shareScreen
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.master.TurnCred
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.NearbyPacket
import com.ghostdesk.android.nearby.NearbyRouteKind
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.PersonCard
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.remote.RemoteAccessibilityService
import com.ghostdesk.android.ui.call.CallShareActivity
import java.util.concurrent.Executors
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import org.webrtc.MediaStreamTrack
import org.webrtc.PeerConnection
import org.webrtc.VideoTrack

private const val TICK_MS = 200L
/** For Android's consent of an own look that needs no question; then pictures. */
private const val VIDEO_WAIT_MS = 3_000L

/** Whether an own phone look showing pictures should also open Android's video prompt now. */
internal fun shouldAskVideo(way: Way, unlocked: Boolean, screenOn: Boolean, alreadyAsked: Boolean): Boolean =
    way == Way.PICTURES && unlocked && screenOn && !alreadyAsked

/** What the screens show of the live screen session beside its [CallState]. */
data class LiveView(
    val theirScreen: VideoTrack? = null,
    /** This phone's screen is shared. */
    val screen: Boolean = false,
    /** Pictures a second and their delay, once a second while this phone looks. */
    val fps: Int = 0, val ms: Int = 0,
    /** Under 5 pictures a second for 3 s. */
    val slow: Boolean = false,
    /** As [LiveNumbers.relay]. */
    val relay: String? = null
)

private const val SLOW_FPS = 5
private const val SLOW_AFTER = 3

/**
 * The live screen session of this phone, once per process: [CallService] in `screen` mode beside [com.ghostdesk.android.call.CallHub].
 * Shares [CallEngine] with calls; no microphone, camera, sound or ringing. Main thread.
 */
class LiveHub internal constructor(
    private val context: Context, services: NearbyServices, people: CallPeople,
    private val devices: () -> List<NearbyDevice>, card: () -> PersonCard?, reach: CallDatagrams,
    private val engine: () -> CallEngine,
    private val callSharing: () -> Boolean = { false }
) : NearbyServiceHandler {
    private val main = Handler(Looper.getMainLooper())
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private val files = Executors.newSingleThreadExecutor { Thread(it, "nearby-live").apply { isDaemon = true } }
    private val silentPeople = object : CallPeople by people {
        override fun line(contact: String, call: String, out: Boolean, ms: Long, why: String) = Unit
    }

    internal var internet: () -> Boolean = { false }
    internal var knock: (String) -> Boolean = { false }

    private val service: CallService = CallService(silentPeople, object : CallLines {
        override fun devices(): List<NearbyDevice> = this@LiveHub.devices()
        override fun card() = card()
        override fun locked() = context.getSystemService(KeyguardManager::class.java)?.isKeyguardLocked == true
        override fun want(contact: String) = knock(contact)
        override fun open(device: NearbyDevice, args: JsonObject, tag: Long, failed: (String) -> Unit): String? =
            services.open(device, CALL_SERVICE, args, tag) { channel, why -> if (channel == null) failed(why) }
        override fun bridge(device: String): CallDatagramBridge? = runCatching { CallBridge(reach, device) }
            .onFailure { AppLog.w("Live", "No way through another device: ${it.javaClass.simpleName}") }.getOrNull()
    }, SystemClock::elapsedRealtime, live = true)

    val state: StateFlow<CallState> get() = service.state
    private val shown = MutableStateFlow(LiveView())
    val view: StateFlow<LiveView> = shown.asStateFlow()

    private var peer: CallPeer? = null
    private var peerCall = ""
    private var seen = 0L
    private var turnAskedMs = 0L
    private var last = CallState()
    private var askedFor = ""
    private var askedVideo = ""
    private val notices = CallNotices(context)

    private val screenShare: ScreenShare = ScreenShare(
        context, engine,
        put = { track ->
            peer?.set(SCREEN_LINE, track?.track)
            if (track != null) {
                val dev = state.value.device
                peer?.tune(SCREEN_LINE, live = true, lan = isLan(dev), relay = relayOf(dev), width = track.width)
            }
        },
        later = { close -> if (peer == null) close() else main.postDelayed(close, 500) },
        tell = ::tell,
        say = ::say,
        ended = { if (state.value.screenMode && current !is Pictures) hangUp() }
    )
    private val current: ScreenTrack? get() = screenShare.current

    internal val projecting: Boolean get() = screenShare.projecting
    internal val sharing: Boolean get() = screenShare.active || screenShare.hasConsent
    internal val eglContext get() = engine().egl.eglBaseContext

    /* ---- the service ---- */

    override val name = CALL_SERVICE
    override val requiresFast = true
    override fun judge(ask: NearbyServiceAsk) = service.judge(ask)
    override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) = service.opened(ChannelCallWire(channel), ask)

    override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) {
        if (kind != NearbyPacket.JSON) return
        val message = runCatching { Json.parseToJsonElement(String(data)) as? JsonObject }.getOrNull() ?: return
        service.packet(ChannelCallWire(channel), message)
    }

    override fun onClose(channel: NearbyChannel, reason: String) = service.closed(ChannelCallWire(channel), reason)
    internal fun datagram(from: String, data: ByteArray) = service.datagram(from, data)

    init {
        scope.launch { service.state.collect(::follow) }
        scope.launch {
            while (true) {
                delay(TICK_MS)
                if (service.state.value.phase != CallPhase.IDLE) service.tick()
            }
        }
        scope.launch {
            var few = 0
            while (true) {
                delay(1_000)
                val looked = peer.takeIf { state.value.phase == CallPhase.OPEN }
                if (looked == null) few = 0
                looked?.stats { now ->
                    if (now != null) main.post {
                        if (peer !== looked) return@post
                        val looking = shown.value.theirScreen != null && !state.value.incoming
                        few = if (looking && now.fps < SLOW_FPS) few + 1 else 0
                        shown.value = shown.value.copy(fps = if (looking) now.fps else 0, ms = now.ms, slow = few >= SLOW_AFTER, relay = now.relay)
                    }
                }
            }
        }
    }

    /* ---- the owner; main thread ---- */

    /** Opens a live screen session with [device]; [want] is `"view"` or `"control"`. */
    fun look(device: String, want: String = "view", wrong: (String) -> Unit) {
        files.execute {
            askTurn()
            val problem = service.start(device, screen = true, want = want)
            if (problem != null) main.post { wrong(problem) }
        }
    }

    fun take(): Boolean = service.take()
    fun refuse() = service.hangUp()
    fun hangUp() = service.hangUp()
    fun ask(what: String): Boolean = service.ask(what)
    fun say(what: String, yes: Boolean): Boolean = service.say(what, yes)
    fun agreeing(what: String) = service.agreeing(what)
    fun stopControl(): Boolean = service.stopWhat("control")

    /** Any thread: see [CallService.controls]. */
    fun controls(device: String): Boolean = service.controls(device)

    /** Android's consent came: [then] runs once the screen is shared. */
    fun share(data: Intent, what: String = "screen", then: () -> Unit = {}) {
        if (callSharing()) {
            say("This screen is shared already.")
            return
        }
        val call = state.value
        if (call.screenMode && call.phase == CallPhase.RINGING_IN && !service.take()) return
        if (!state.value.live || !screenShare.prepare(data, what, then)) return
        LiveForegroundService.start(context)
    }

    internal fun projectionReady() {
        val lan = isLan(state.value.device)
        val relay = relayOf(state.value.device)
        screenShare.projectionReady(
            onStop = {
                stopShare()
                say("Sharing ended.")
            },
            onStarted = {
                notices.controlled(null)
                shown.value = shown.value.copy(screen = true)
            },
            onAfter = { look(state.value) },
            fps = if (relay == "relay443") 15 else if (lan) 60 else 30,
            isScreencast = false
        )
    }

    internal fun projectionFailed() = screenShare.projectionFailed()

    fun stopShare() {
        if (!screenShare.stop()) return
        notices.controlled(null)
        shown.value = shown.value.copy(screen = false)
        LiveForegroundService.stop()
    }

    /* ---- own control ---- */

    private fun takeOwn(way: Way, id: String) {
        if (way == Way.PICTURES) {
            pictures()
            val unlocked = context.getSystemService(KeyguardManager::class.java)?.isKeyguardLocked != true
            val screenOn = context.getSystemService(PowerManager::class.java)?.isInteractive != false
            if (shouldAskVideo(way, unlocked, screenOn, askedVideo == id)) {
                askedVideo = id
                RemoteAccessibilityService.screen()?.startActivity(
                    shareScreen(context).putExtra(CallShareActivity.SMOOTH, true)
                )
            }
            return
        }
        RemoteAccessibilityService.screen()?.startActivity(shareScreen(context))
        main.postDelayed({ if (state.value.id == id && !screenShare.active && !screenShare.hasConsent) pictures() }, VIDEO_WAIT_MS)
    }

    private fun pictures() {
        val hands = RemoteAccessibilityService.screen()
        if (Build.VERSION.SDK_INT < 30 || hands == null) return notices.show(state.value, NearbyHub.onScreen, isPhone(state.value.device))
        try {
            lateinit var made: PictureShare
            made = PictureShare(
                engine(), hands,
                size = { _, _ -> main.post { if (current != null) tell() } },
                ended = { main.post { if (current === made) hangUp() } }
            )
            if (state.value.phase == CallPhase.RINGING_IN && !service.take()) return made.close()
            screenShare.share(made, "screen")
            shown.value = shown.value.copy(screen = true)
            notices.controlled(nearbyPlain(state.value.name))
            tell()
        } catch (e: Exception) {
            AppLog.w("Live", "No pictures of the screen: ${e.javaClass.simpleName}")
            projectionFailed()
        }
    }

    private fun look(call: CallState) {
        if (!call.screenMode || call.phase != CallPhase.OPEN) return
        if (call.incoming) {
            val autoControl = (call.own || call.want == "control") &&
                RemoteAccessibilityService.hands() != null && call.what != "window"
            if (call.ask.isNotEmpty() && screenShare.active && (call.ask == "screen" || autoControl)) {
                service.say(call.ask, true)
            }
        } else if (call.theirs.screen && askedFor != call.id && call.want == "control" && isPhone(call.device)) {
            askedFor = call.id
            service.ask("control")
        }
    }

    internal fun isPhone(device: String) = devices().find { it.id == device }?.type == "phone"
    private fun isLan(device: String) = devices().find { it.id == device }?.routes?.firstOrNull()?.kind == NearbyRouteKind.LAN
    private fun relayOf(device: String) = devices().find { it.id == device }?.routes?.firstOrNull()?.relay.orEmpty()
    private fun turnCreds(): List<TurnCred> = runCatching { NearbyHub.net.masters.turnCredentials() }.getOrDefault(emptyList())
    private fun inTunnel(): Boolean = runCatching { NearbyHub.net.relay.snapshot().tunnel }.getOrDefault(false)
    private fun hasTurn(): Boolean = runCatching { NearbyHub.net.masters.hasTurnRelay() }.getOrDefault(false)
    private fun askTurn() {
        if (!internet()) return
        turnAskedMs = SystemClock.elapsedRealtime()
        runCatching { NearbyHub.net.masters.wantTurn() }
    }

    internal fun iceServers(): List<PeerConnection.IceServer> =
        if (internet()) com.ghostdesk.android.call.iceServers(turnCreds(), inTunnel()) else emptyList()

    /* ---- following the state ---- */

    private fun say(words: String) = main.post { Toast.makeText(context, words, Toast.LENGTH_LONG).show() }

    private fun follow(state: CallState) {
        val before = last
        last = state
        if (state.phase == CallPhase.RINGING_IN && before.phase == CallPhase.IDLE) askTurn()
        val way = ownWay(context, state)
        notices.show(if (way == Way.ASK) state else CallState(), NearbyHub.onScreen, isPhone(state.device))
        if (way != Way.ASK && before.id != state.id) takeOwn(way, state.id)
        if (state.phase == CallPhase.OPEN && peerCall != state.id) connect(state)
        if (state.phase == CallPhase.OPEN && peer != null) flushSignals(state)
        if (state.refused > before.refused) say("${nearbyPlain(state.name)} did not allow it.")
        if (state.stops > before.stops) stopShare()
        if (state.given != before.given && projecting) LiveForegroundService.update(state)
        look(state)
        if (state.phase == CallPhase.IDLE && before.phase != CallPhase.IDLE) {
            val words = callEndWords(state.why, nearbyPlain(state.name), before.incoming, screen = true)
            if (words.isNotEmpty()) say(words)
            finish()
        }
    }

    private fun flushSignals(state: CallState) {
        for ((n, signal) in state.signals) if (n > seen) {
            seen = n
            peer?.take(signal)
        }
    }

    private fun connect(state: CallState) {
        peerCall = state.id
        if (internet() && !inTunnel() && hasTurn() && turnCreds().isEmpty()) {
            val askedAt = if (turnAskedMs > 0L) turnAskedMs else { askTurn(); turnAskedMs }
            val waitMs = (TURN_WAIT_MS - (SystemClock.elapsedRealtime() - askedAt)).coerceIn(0L, TURN_WAIT_MS)
            if (waitMs > 0L) {
                files.execute {
                    awaitTurn(::turnCreds, { !internet() || inTunnel() || !hasTurn() }, waitMs)
                    main.post { if (peerCall == state.id && last.phase == CallPhase.OPEN) openPeer(last, iceServers()) }
                }
                return
            }
        }
        openPeer(state, iceServers())
    }

    private fun openPeer(state: CallState, ice: List<PeerConnection.IceServer>) {
        var connected = false
        try {
            val made = CallPeer(
                engine(), send = { service.signal(it) }, iceServers = ice,
                tracks = { next -> main.post { theirs(next) } },
                connection = { ok ->
                    main.post {
                        if (ok) connected = true else {
                            say(callEndWords(if (connected) "connection" else "unreachable", nearbyPlain(state.name), false, screen = true))
                            hangUp()
                        }
                    }
                }
            )
            peer = made
            current?.let { made.set(SCREEN_LINE, it.track) }
            // In a live screen the side that is looked at offers.
            if (state.incoming) made.offer()
            current?.let { made.tune(SCREEN_LINE, live = true, lan = isLan(state.device), relay = relayOf(state.device), width = it.width) }
            flushSignals(state)
        } catch (e: Exception) {
            AppLog.e("Live", "The connection cannot be made: $e")
            hangUp()
        }
    }

    private fun theirs(tracks: List<MediaStreamTrack?>) {
        if (peer == null) return
        shown.value = shown.value.copy(theirScreen = tracks.getOrNull(SCREEN_LINE) as? VideoTrack)
    }

    private fun tell(): Unit = service.media(
        CallMedia(
            screen = screenShare.active,
            w = screenShare.width,
            h = screenShare.height,
            what = if (screenShare.active) screenShare.what.ifEmpty { "screen" } else ""
        )
    )

    private fun finish() {
        if (shown.value.screen) peer?.sent { AppLog.i("Live", "Screen sent: $it") }
        val shared = screenShare.release()
        notices.controlled(null)
        LiveForegroundService.stop()
        val connection = peer
        peer = null
        peerCall = ""
        askedFor = ""
        askedVideo = ""
        turnAskedMs = 0L
        seen = last.seq
        shown.value = LiveView()
        val free = {
            runCatching { shared?.close() }
            Unit
        }
        connection?.close { main.post(free) } ?: free()
    }
}
