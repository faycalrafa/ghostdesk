package com.ghostdesk.android.call

import android.accessibilityservice.AccessibilityService
import android.app.KeyguardManager
import android.graphics.Bitmap
import android.graphics.Paint
import android.graphics.Rect
import android.os.Handler
import android.os.Looper
import android.view.Surface
import androidx.annotation.RequiresApi
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.remote.RemoteAccessibilityService
import org.webrtc.SurfaceTextureHelper
import org.webrtc.VideoTrack

/**
 * This phone's screen as a track made of the accessibility service's pictures: no question of Android, a few pictures a
 * second. [ended] is told once when the phone is locked, the service goes off or no picture comes; [size] when the
 * screen turned. Made and closed on the main thread.
 */
@RequiresApi(30)
internal class PictureShare(
    engine: CallEngine, private val service: RemoteAccessibilityService,
    private val size: (Int, Int) -> Unit, private val ended: () -> Unit
) : Pictures {
    private val main = Handler(Looper.getMainLooper())
    private val keyguard = service.getSystemService(KeyguardManager::class.java)
    private val helper = SurfaceTextureHelper.create("call-pictures", engine.egl.eglBaseContext)
    private val source = engine.factory.createVideoSource(true)
    private val surface = Surface(helper.surfaceTexture)
    private val paint = Paint(Paint.FILTER_BITMAP_FLAG)
    private val pace = PicturePace()
    private val step = Runnable { take() }
    @Volatile
    private var closed = false

    @Volatile
    override var width = 0
        private set

    @Volatile
    override var height = 0
        private set
    override val track: VideoTrack

    init {
        val metrics = service.resources.displayMetrics
        fit(metrics.widthPixels, metrics.heightPixels)
        helper.startListening { frame -> source.capturerObserver.onFrameCaptured(frame) }
        source.capturerObserver.onCapturerStarted(true)
        track = engine.factory.createVideoTrack("screen", source)
        main.post(step)
    }

    /** The buffer for a screen of [w] by [h]; true when it changed. */
    private fun fit(w: Int, h: Int): Boolean {
        val (toW, toH) = captureSize(w, h)
        if (toW == width && toH == height) return false
        width = toW
        height = toH
        helper.surfaceTexture.setDefaultBufferSize(toW, toH)
        helper.setTextureSize(toW, toH)
        return true
    }

    private fun take() {
        if (closed) return
        if (keyguard?.isKeyguardLocked == true || RemoteAccessibilityService.screen() !== service) return ended()
        try {
            service.shot { bitmap, code ->
                val came = bitmap != null && draw(bitmap)
                main.post {
                    if (closed) return@post
                    val wait = pace.next(came, code == AccessibilityService.ERROR_TAKE_SCREENSHOT_INTERVAL_TIME_SHORT)
                    if (wait == null) ended() else main.postDelayed(step, wait)
                }
            }
        } catch (e: Exception) {
            AppLog.w("Call", "No picture of the screen: ${e.javaClass.simpleName}")
            ended()
        }
    }

    @Synchronized
    private fun draw(bitmap: Bitmap): Boolean {
        try {
            if (closed) return false
            if (fit(bitmap.width, bitmap.height)) size(width, height)
            val canvas = surface.lockHardwareCanvas()
            try {
                canvas.drawBitmap(bitmap, null, Rect(0, 0, width, height), paint)
            } finally {
                surface.unlockCanvasAndPost(canvas)
            }
            return true
        } catch (e: Exception) {
            AppLog.w("Call", "A picture cannot be sent: ${e.javaClass.simpleName}")
            return false
        } finally {
            bitmap.recycle()
        }
    }

    @Synchronized
    override fun close() {
        if (closed) return
        closed = true
        main.removeCallbacks(step)
        runCatching {
            helper.stopListening()
            source.capturerObserver.onCapturerStopped()
            surface.release()
            track.dispose()
            source.dispose()
            helper.dispose()
        }.onFailure { AppLog.w("Call", "Sharing did not close: ${it.javaClass.simpleName}") }
    }
}
