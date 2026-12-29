package com.ghostdesk.android.call

import android.content.Context
import android.content.Intent
import android.hardware.display.DisplayManager
import android.os.Handler
import android.os.Looper
import android.util.DisplayMetrics
import android.view.Display
import com.ghostdesk.android.data.AppLog

/**
 * The screen-sharing half of a call or live session: [ScreenLine], consent intent, [CallCapture] lifecycle,
 * and `what` detection (`"screen"` vs `"window"`). Main thread.
 */
internal class ScreenShare(
    private val context: Context,
    private val engine: () -> CallEngine,
    private val put: (ScreenTrack?) -> Unit,
    private val later: (() -> Unit) -> Unit,
    private val tell: () -> Unit,
    private val say: (String) -> Unit,
    private val ended: () -> Unit
) {
    private val main = Handler(Looper.getMainLooper())
    private val line = ScreenLine(put, later)
    private var consent: Intent? = null
    private var afterShare: () -> Unit = {}

    val current: ScreenTrack? get() = line.current
    val active: Boolean get() = line.current != null
    val free: Boolean get() = line.free
    val hasConsent: Boolean get() = consent != null
    val projecting: Boolean get() = consent != null || line.current is CallCapture
    val width: Int get() = line.current?.width ?: 0
    val height: Int get() = line.current?.height ?: 0
    var what: String = ""
        private set

    fun prepare(data: Intent, what: String = "screen", then: () -> Unit = {}): Boolean {
        if (!line.free) return false
        consent = data
        this.what = what
        afterShare = then
        return true
    }

    fun share(track: ScreenTrack, what: String = "screen") {
        this.what = what
        line.share(track)
    }

    /** From the foreground service, which now has the mediaProjection type. */
    fun projectionReady(
        onStop: () -> Unit,
        onStarted: () -> Unit = {},
        onAfter: () -> Unit = {},
        fps: Int = 30,
        isScreencast: Boolean = true
    ): Boolean {
        val data = consent ?: return false
        consent = null
        try {
            lateinit var made: CallCapture
            made = CallCapture(
                context, engine(), data,
                size = { _, _ -> main.post { if (current != null) tell() } },
                ended = { main.post { if (current === made) onStop() } },
                resized = { w, h -> main.post { if (current === made) onResized(w, h) } },
                fps = fps,
                isScreencast = isScreencast
            )
            if (what.isEmpty()) what = "screen"
            line.share(made)
            onStarted()
            tell()
            afterShare()
            onAfter()
        } catch (e: Exception) {
            AppLog.w("Call", "The screen cannot be shared: ${e.javaClass.simpleName}")
            projectionFailed()
            return false
        }
        afterShare = {}
        return true
    }

    fun projectionFailed() {
        consent = null
        afterShare = {}
        what = ""
        say("The screen cannot be shared.")
        ended()
    }

    fun stop(): Boolean {
        if (!line.stop()) return false
        what = ""
        tell()
        return true
    }

    fun release(): ScreenTrack? {
        consent = null
        afterShare = {}
        what = ""
        return line.release()
    }

    private fun onResized(w: Int, h: Int) {
        if (w <= 0 || h <= 0) return
        val next = if (matchesDisplay(w, h)) "screen" else "window"
        if (next == what) return
        what = next
        tell()
    }

    private fun matchesDisplay(w: Int, h: Int): Boolean {
        val displays = context.getSystemService(DisplayManager::class.java) ?: return true
        val display = displays.getDisplay(Display.DEFAULT_DISPLAY) ?: return true
        val metrics = DisplayMetrics()
        @Suppress("DEPRECATION")
        display.getRealMetrics(metrics)
        return (w == metrics.widthPixels && h == metrics.heightPixels) ||
            (w == metrics.heightPixels && h == metrics.widthPixels)
    }
}
