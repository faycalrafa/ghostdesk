package com.ghostdesk.android.av

import android.app.Activity
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.media.projection.MediaProjectionManager
import android.net.Uri
import android.os.Build
import android.os.IBinder
import androidx.core.app.NotificationCompat
import androidx.core.app.ServiceCompat
import androidx.core.content.ContextCompat
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.nearby.NearbyActionReceiver
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.NearbyPrompt
import com.ghostdesk.android.nearby.nearbyCode
import com.ghostdesk.android.nearby.nearbyPromptSentence
import com.ghostdesk.android.nearby.nearbyVia
import com.ghostdesk.android.nearby.nearbyPlain
import kotlinx.coroutines.MainScope
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.takeWhile
import kotlinx.coroutines.launch

private const val IN_USE = "ghostdesk_av"
private const val ASK = "ghostdesk_av_ask"
private const val IN_USE_ID = 4209
private const val ASK_ID = 4210
private const val PLAIN_ID = 4211
private const val STOP = "com.ghostdesk.android.av.STOP"
private const val SHARE = "com.ghostdesk.android.av.SHARE"
private const val CODE = "code"
private const val DATA = "data"
private const val DEVICE = "device"

private fun typeOf(shown: AvShown): Int = when {
    shown.out -> ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION
    shown.mode == AvMode.CAMERA -> ServiceInfo.FOREGROUND_SERVICE_TYPE_CAMERA
    shown.mode == AvMode.MIC -> ServiceInfo.FOREGROUND_SERVICE_TYPE_MICROPHONE
    else -> ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK
}

/** What is in use now, and the screen capture while this phone's sound is being shared. */
internal fun avTypes(shown: List<AvShown>, sharing: Boolean): Int =
    shown.fold(if (sharing) ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION else 0) { all, it -> all or typeOf(it) }

private fun channel(context: Context, id: String, name: String): NotificationManager? =
    context.getSystemService(NotificationManager::class.java)?.also {
        it.createNotificationChannel(NotificationChannel(id, name, NotificationManager.IMPORTANCE_HIGH))
    }

private fun inUse(context: Context, shown: List<AvShown>): Notification {
    channel(context, IN_USE, "Camera and sound in use")
    val stop = PendingIntent.getService(
        context, 0, Intent(context, AvForegroundService::class.java).setAction(STOP), PendingIntent.FLAG_IMMUTABLE
    )
    val lines = shown.map(::avSentence)
    return NotificationCompat.Builder(context, IN_USE)
        .setSmallIcon(android.R.drawable.stat_sys_warning)
        .setContentTitle(lines.firstOrNull() ?: "GhostDesk")
        .apply { if (lines.size > 1) setContentText(lines.drop(1).joinToString(" · ")) }
        .setOngoing(true)
        .setOnlyAlertOnce(true)
        .setForegroundServiceBehavior(NotificationCompat.FOREGROUND_SERVICE_IMMEDIATE)
        .addAction(0, "Stop", stop)
        .build()
}

/**
 * Runs while this phone's camera, microphone or sound is in use, with the notice and its "Stop". It stops itself; it is
 * never stopped from outside, since Android ends the app when a service is stopped before its notification.
 */
class AvForegroundService : Service() {
    private val scope = MainScope()
    private var watching = false
    private var types = 0
    private var lastStart = 0

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        lastStart = startId
        NearbyHub.settings(this)
        val av = NearbyHub.av
        val shared = intent?.takeIf { it.action == SHARE }
        val wanted = avTypes(av.shown.value, shared != null)
        // Android demands the notification after every start, also when nothing is left to do.
        if (!show(wanted.takeIf { it != 0 } ?: ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK, must = true)) {
            stopSelf()
            return START_NOT_STICKY
        }
        if (intent?.action == STOP) av.stopAll()
        if (shared != null) share(shared)
        if (!watching) {
            watching = true
            scope.launch {
                av.shown.collect { now ->
                    val needed = avTypes(now, false)
                    when {
                        now.isEmpty() -> end()
                        // A type that is no longer in use is given up.
                        types and needed.inv() != 0 -> show(needed, must = false)
                        else -> notify(now)
                    }
                }
            }
        } else if (av.shown.value.isEmpty()) end()
        return START_NOT_STICKY
    }

    /** When Android refuses and [must] is not set, the service runs on as it was, with a new notice. */
    private fun show(wanted: Int, must: Boolean): Boolean = try {
        ServiceCompat.startForeground(this, IN_USE_ID, inUse(this, NearbyHub.av.shown.value), wanted)
        types = wanted
        held = wanted
        true
    } catch (e: Exception) {
        AppLog.w("Av", "Android refused the foreground service: ${e.javaClass.simpleName}")
        if (must) NearbyHub.av.stopAll() else notify(NearbyHub.av.shown.value)
        false
    }

    private fun notify(shown: List<AvShown>) {
        getSystemService(NotificationManager::class.java)?.notify(IN_USE_ID, inUse(this, shown))
    }

    private fun end() {
        if (!stopSelfResult(lastStart)) return
        types = 0
        held = 0
        ServiceCompat.stopForeground(this, ServiceCompat.STOP_FOREGROUND_REMOVE)
    }

    /** Android's own yes becomes a projection only while this service runs with that type. */
    private fun share(intent: Intent) {
        if (Build.VERSION.SDK_INT < 29) return
        val data = if (Build.VERSION.SDK_INT >= 33) intent.getParcelableExtra(DATA, Intent::class.java)
        else @Suppress("DEPRECATION") intent.getParcelableExtra(DATA)
        val id = intent.getStringExtra(DEVICE)
        val device = NearbyHub.devices.value.find { it.id == id }
        if (data == null || device == null) return
        try {
            val projection = getSystemService(MediaProjectionManager::class.java)
                .getMediaProjection(intent.getIntExtra(CODE, Activity.RESULT_CANCELED), data) ?: return
            val problem = NearbyHub.av.playThere(device, AndroidAvCapture(projection, NearbyHub.av::captureGone))
            if (problem != null) AppLog.w("Av", problem)
        } catch (e: Exception) {
            AppLog.w("Av", "The sound cannot be shared: ${e.javaClass.simpleName}")
        }
    }

    override fun onDestroy() {
        scope.cancel()
        held = 0
        NearbyHub.av.stopAll() // without the notice nothing stays in use
        super.onDestroy()
    }

    companion object {
        /** The types the running service has. */
        @Volatile
        private var held = 0

        private fun onlyPlays(shown: List<AvShown>) =
            shown.isNotEmpty() && shown.all { !it.out && it.mode == AvMode.SPEAKER }

        /**
         * False when Android does not allow it now; what only plays then still gets a plain notice. A running service
         * that has the types is left alone: Android may refuse a start while the app is not on screen.
         */
        fun start(context: Context): Boolean {
            val wanted = avTypes(NearbyHub.av.shown.value, false)
            if (held != 0 && held and wanted == wanted) return true
            return try {
                ContextCompat.startForegroundService(context, Intent(context, AvForegroundService::class.java))
                true
            } catch (e: Exception) {
                AppLog.w("Av", "The foreground service cannot start: ${e.javaClass.simpleName}")
                if (onlyPlays(NearbyHub.av.shown.value)) plain(context)
                false
            }
        }

        private fun plain(context: Context) {
            val manager = context.getSystemService(NotificationManager::class.java) ?: return
            MainScope().launch {
                NearbyHub.av.shown.takeWhile(::onlyPlays).collect { manager.notify(PLAIN_ID, inUse(context, it)) }
                manager.cancel(PLAIN_ID)
            }
        }

        /** After Android allowed the capture, for the device [device]. */
        fun share(context: Context, device: String, code: Int, data: Intent) {
            ContextCompat.startForegroundService(
                context,
                Intent(context, AvForegroundService::class.java).setAction(SHARE)
                    .putExtra(DEVICE, device).putExtra(CODE, code).putExtra(DATA, data)
            )
        }
    }
}

/** Requests for the microphone or camera: they open [ConsentActivity], never answer by themselves. */
internal class AvAsks(private val context: Context) {
    private var notified = emptySet<String>()
    private var opened = emptySet<String>()

    fun show(prompts: List<NearbyPrompt>, onScreen: Boolean) {
        try {
            val manager = channel(context, ASK, "Camera and microphone requests") ?: return
            val ids = prompts.map { it.id }.toSet()
            (notified - ids).forEach { manager.cancel(it, ASK_ID) }
            for (prompt in prompts) {
                if (onScreen && prompt.id !in opened) {
                    opened = opened + prompt.id
                    context.startActivity(ConsentActivity.ask(context, prompt.id))
                }
                if (prompt.id !in notified) manager.notify(prompt.id, ASK_ID, request(prompt))
            }
            notified = ids
            opened = opened intersect ids
        } catch (e: Exception) {
            AppLog.w("Av", "A request could not be shown: ${e.javaClass.simpleName}")
        }
    }

    private fun request(prompt: NearbyPrompt): Notification {
        val open = PendingIntent.getActivity(
            context, 0, ConsentActivity.ask(context, prompt.id), PendingIntent.FLAG_IMMUTABLE
        )
        val refuse = PendingIntent.getBroadcast(
            context, 0,
            Intent(
                NearbyActionReceiver.REFUSE, Uri.fromParts("nearby", prompt.id, null), context,
                NearbyActionReceiver::class.java
            ),
            PendingIntent.FLAG_IMMUTABLE
        )
        val peer = prompt.peer
        return NotificationCompat.Builder(context, ASK)
            .setSmallIcon(android.R.drawable.stat_sys_warning)
            .setContentTitle("${nearbyPlain(peer.name)} ${nearbyPromptSentence(prompt)}")
            .setContentText("Device code ${nearbyCode(peer.id).orEmpty()}${nearbyVia(peer.overTailnet)}. Tap to answer.")
            .setContentIntent(open)
            .setPriority(NotificationCompat.PRIORITY_HIGH)
            .setTimeoutAfter(60_000)
            .addAction(0, "Refuse", refuse)
            .build()
    }
}
