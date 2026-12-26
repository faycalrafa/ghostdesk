package com.ghostdesk.android.ui.screen

import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import kotlin.math.max
import kotlin.math.min

internal const val ZOOM_MAX = 8f
internal const val ZOOM_TAP = 3f

/**
 * Zoom and place of a [picture] in its [frame], as zoom.ts of the desktop app. [at] is the middle of the picture, from
 * the middle of the frame.
 */
internal data class PictureView(val picture: Size, val frame: Size = Size.Zero, val zoom: Float = 1f, val at: Offset = Offset.Zero) {
    /** Screen pixels for one of the picture. At zoom 1 all of it is in the frame. */
    val scale: Float get() = zoom * min(frame.width / picture.width, frame.height / picture.height)
    val corner: Offset
        get() = Offset(frame.width / 2 + at.x - picture.width * scale / 2, frame.height / 2 + at.y - picture.height * scale / 2)

    /** Its edge does not come further in than the edge of the frame. */
    private fun bounded(): PictureView {
        val x = max(0f, (picture.width * scale - frame.width) / 2)
        val y = max(0f, (picture.height * scale - frame.height) / 2)
        return copy(at = Offset(at.x.coerceIn(-x, x), at.y.coerceIn(-y, y)))
    }

    fun inFrame(frame: Size): PictureView = copy(frame = frame).bounded()

    fun moved(by: Offset): PictureView = copy(at = at + by).bounded()

    /** What lies under [finger], a place in the frame, stays there. */
    fun zoomed(factor: Float, finger: Offset = Offset(frame.width / 2, frame.height / 2)): PictureView {
        val next = (zoom * factor).coerceIn(1f, ZOOM_MAX)
        val from = finger - Offset(frame.width / 2, frame.height / 2)
        return copy(zoom = next, at = from - (from - at) * (next / zoom)).bounded()
    }

    /** All of it, or close to [finger]. */
    fun tapped(finger: Offset): PictureView = if (zoom > 1.01f) copy(zoom = 1f, at = Offset.Zero) else zoomed(ZOOM_TAP, finger)
}
