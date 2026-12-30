package com.ghostdesk.android.call

import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.hardware.display.DisplayManager
import android.media.projection.MediaProjection
import android.os.Handler
import android.os.Looper
import android.util.DisplayMetrics
import android.view.Display
import androidx.core.app.NotificationCompat
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.ui.call.CallShareActivity
import org.webrtc.ScreenCapturerAndroid
import org.webrtc.SurfaceTextureHelper
import org.webrtc.VideoTrack

private const val LONGEST = 1280
private const val FPS = 30

/** The shared size of a screen of [width] by [height]: the longest side at most [longest], both even. */
internal fun captureSize(width: Int, height: Int, longest: Int = LONGEST): Pair<Int, Int> {
    val maxSide = maxOf(width, height)
    fun side(value: Int) = (if (maxSide > longest) value * longest / maxSide else value) and 1.inv()
    return side(width) to side(height)
}

/** This phone's screen as a track of a call. */
internal interface ScreenTrack {
    val track: VideoTrack
    val width: Int
    val height: Int
    fun close()
}

/**
 * This phone's screen as a track, from Android's consent [data]; the foreground service must have the projection type
 * already. [ended] is told when the system stops it (locked, or stopped there), [size] after a rotation. Main thread.
 */
internal class CallCapture(
    context: Context, engine: CallEngine, data: Intent, private val size: (Int, Int) -> Unit, ended: () -> Unit,
    private val resized: (Int, Int) -> Unit = { _, _ -> },
    private val fps: Int = FPS,
    isScreencast: Boolean = true
) : ScreenTrack {
    private val displays = context.getSystemService(DisplayManager::class.java)
    private var closed = false

    override var width = 0
        private set
    override var height = 0
        private set

    private val capturer: ScreenCapturerAndroid = ScreenCapturerAndroid(data, object : MediaProjection.Callback() {
        override fun onStop() {
            if (!closed) ended()
        }

        override fun onCapturedContentResize(width: Int, height: Int) {
            if (closed || width <= 0 || height <= 0) return
            val (w, h) = captureSize(width, height)
            if (w != this@CallCapture.width || h != this@CallCapture.height) {
                this@CallCapture.width = w
                this@CallCapture.height = h
                capturer.changeCaptureFormat(w, h, fps)
            }
            resized(width, height)
        }
    })
    private val helper = SurfaceTextureHelper.create("call-screen", engine.egl.eglBaseContext)
    private val source = engine.factory.createVideoSource(isScreencast)
    override val track: VideoTrack

    private val turned = object : DisplayManager.DisplayListener {
        override fun onDisplayAdded(id: Int) = Unit
        override fun onDisplayRemoved(id: Int) = Unit
        override fun onDisplayChanged(id: Int) {
            if (id != Display.DEFAULT_DISPLAY || closed) return
            val (w, h) = measure()
            if (w == width && h == height) return
            width = w
            height = h
            capturer.changeCaptureFormat(w, h, fps)
            size(w, h)
        }
    }

    init {
        val (w, h) = measure()
        width = w
        height = h
        capturer.initialize(helper, context, source.capturerObserver)
        capturer.startCapture(w, h, fps)
        track = engine.factory.createVideoTrack("screen", source)
        displays.registerDisplayListener(turned, Handler(Looper.getMainLooper()))
    }

    private fun measure(): Pair<Int, Int> {
        val metrics = DisplayMetrics()
        @Suppress("DEPRECATION")
        displays.getDisplay(Display.DEFAULT_DISPLAY).getRealMetrics(metrics)
        return captureSize(metrics.widthPixels, metrics.heightPixels)
    }

    override fun close() {
        if (closed) return
        closed = true
        displays.unregisterDisplayListener(turned)
        runCatching {
            capturer.stopCapture()
            capturer.dispose()
            track.dispose()
            source.dispose()
            helper.dispose()
        }.onFailure { AppLog.w("Call", "Sharing did not close: ${it.javaClass.simpleName}") }
    }
}

private const val ASKS = "ghostdesk_call_ask"
private const val ASK_ID = 4214
private const val CONTROLLED = "ghostdesk_call_controlled"
private const val CONTROLLED_ID = 4215

/** The notification of a question about this screen: of a look, and of a call while the app is behind. */
internal class CallNotices(private val context: Context) {
    private var shown = ""

    /** While an own device sees this screen by pictures: [name] with `Stop`, a tap asks for video. Null takes it away. */
    fun controlled(name: String?) {
        val manager = context.getSystemService(NotificationManager::class.java) ?: return
        if (name == null) return manager.cancel(CONTROLLED_ID)
        try {
            manager.createNotificationChannel(NotificationChannel(CONTROLLED, "Control by your devices", NotificationManager.IMPORTANCE_LOW))
            val smooth = PendingIntent.getActivity(
                context, 1, shareScreen(context).putExtra(CallShareActivity.SMOOTH, true),
                PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
            )
            val stop = PendingIntent.getBroadcast(
                context, 0, Intent(context, CallDeclineReceiver::class.java), PendingIntent.FLAG_IMMUTABLE
            )
            manager.notify(
                CONTROLLED_ID, NotificationCompat.Builder(context, CONTROLLED)
                    .setSmallIcon(android.R.drawable.stat_sys_warning)
                    .setContentTitle("$name controls this phone")
                    .setContentText("Tap for smooth video")
                    .setContentIntent(smooth)
                    .addAction(0, "Stop", stop)
                    .setOngoing(true)
                    .build()
            )
        } catch (e: Exception) {
            AppLog.w("Call", "The control cannot be shown: ${e.javaClass.simpleName}")
        }
    }

    fun show(state: CallState, visible: Boolean, phone: Boolean) {
        val manager = context.getSystemService(NotificationManager::class.java) ?: return
        val name = nearbyPlain(state.name)
        val words = when {
            // The app on screen asks a friend's question itself.
            state.friendLook -> if (visible) "" else "$name wants to see and control this phone"
            state.screenMode && state.phase == CallPhase.RINGING_IN ->
                "Your ${if (phone) "phone" else "computer"} $name wants to see this phone"
            state.ask.isNotEmpty() && !visible && state.ask == "control" -> "$name wants to see and control your screen."
            state.ask.isNotEmpty() && !visible -> "$name wants to see your screen."
            else -> ""
        }
        if (words == shown) return
        shown = words
        if (words.isEmpty()) return manager.cancel(ASK_ID)
        try {
            manager.createNotificationChannel(NotificationChannel(ASKS, "Screen requests", NotificationManager.IMPORTANCE_HIGH))
            val open = PendingIntent.getActivity(
                context, 0, shareScreen(context), PendingIntent.FLAG_IMMUTABLE
            )
            manager.notify(
                ASK_ID, NotificationCompat.Builder(context, ASKS)
                    .setSmallIcon(android.R.drawable.stat_sys_warning)
                    .setContentTitle(words)
                    .setContentIntent(open)
                    .setPriority(NotificationCompat.PRIORITY_HIGH)
                    .setOngoing(true)
                    .build()
            )
        } catch (e: Exception) {
            AppLog.w("Call", "A question cannot be shown: ${e.javaClass.simpleName}")
        }
    }
}

/** The screen that asks Android for this phone's screen. */
internal fun shareScreen(context: Context): Intent = Intent(context, CallShareActivity::class.java)
    .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_CLEAR_TOP)
