package com.ghostdesk.android.remote

import android.accessibilityservice.AccessibilityService
import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.PixelFormat
import android.graphics.Point
import android.os.Build
import android.view.Gravity
import android.view.View
import android.view.WindowManager
import kotlin.math.roundToInt

private const val SIZE_DP = 24
private const val HIDE_MS = 3000L

/** The pointer: a dot in an accessibility overlay that takes no touches and hides after 3 s. Main thread only. */
class RemoteCursor(service: AccessibilityService) {
    private val windows = service.getSystemService(Context.WINDOW_SERVICE) as WindowManager
    private val size = (SIZE_DP * service.resources.displayMetrics.density).roundToInt()
    private val dot = Dot(service)
    private val away = Runnable { hide() }
    private var shown = false

    /** Its middle, in pixels of the screen. */
    var x = 0f
        private set
    var y = 0f
        private set

    private val place = WindowManager.LayoutParams(
        size, size, WindowManager.LayoutParams.TYPE_ACCESSIBILITY_OVERLAY,
        WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE or WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE or
            WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN or WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS,
        PixelFormat.TRANSLUCENT
    ).apply {
        gravity = Gravity.TOP or Gravity.LEFT // screen coordinates, whatever the language
        if (Build.VERSION.SDK_INT >= 28) {
            layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES
        }
        if (Build.VERSION.SDK_INT >= 30) fitInsetsTypes = 0
    }

    init {
        val (width, height) = screen()
        x = width / 2f
        y = height / 2f
    }

    fun screen(): Pair<Int, Int> {
        if (Build.VERSION.SDK_INT >= 30) {
            val bounds = windows.maximumWindowMetrics.bounds
            return bounds.width() to bounds.height()
        }
        val point = Point()
        @Suppress("DEPRECATION")
        windows.defaultDisplay.getRealSize(point)
        return point.x to point.y
    }

    fun move(dx: Int, dy: Int) {
        val (width, height) = screen()
        x = (x + dx).coerceIn(0f, width - 1f)
        y = (y + dy).coerceIn(0f, height - 1f)
        show()
    }

    fun show() {
        place.x = (x - size / 2f).roundToInt()
        place.y = (y - size / 2f).roundToInt()
        if (shown) windows.updateViewLayout(dot, place) else windows.addView(dot, place)
        shown = true
        dot.removeCallbacks(away)
        dot.postDelayed(away, HIDE_MS)
    }

    fun hide() {
        dot.removeCallbacks(away)
        if (shown) windows.removeView(dot)
        shown = false
    }

    private class Dot(context: Context) : View(context) {
        private val paint = Paint(Paint.ANTI_ALIAS_FLAG)

        override fun onDraw(canvas: Canvas) {
            val middle = width / 2f
            paint.color = Color.BLACK
            canvas.drawCircle(middle, middle, middle, paint)
            paint.color = Color.WHITE
            canvas.drawCircle(middle, middle, middle * 0.7f, paint)
        }
    }
}
