package com.ghostdesk.android.ui.screen

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.ImageDecoder
import android.os.Build
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.gestures.detectTransformGestures
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.FilterQuality
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.semantics.CustomAccessibilityAction
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.customActions
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.toSize
import com.ghostdesk.android.screen.SCREEN_SIDE_MAX
import com.ghostdesk.android.screen.ScreenPicture
import java.nio.ByteBuffer
import kotlin.math.min
import kotlin.math.roundToInt

private const val PIXELS_MAX = 64_000_000L

/** Android draws no larger bitmap than its graphics chip takes at once. */
private const val TILE = 4096

/** A picture at its full size, in parts that can be drawn. */
internal class PictureTiles(val width: Int, val height: Int, val tiles: List<Pair<IntOffset, ImageBitmap>>)

/** Null when it is too large for this phone or no picture. Takes a moment. */
internal fun pictureTiles(picture: ScreenPicture): PictureTiles? = try {
    val fits = picture.width in 1..SCREEN_SIDE_MAX && picture.height in 1..SCREEN_SIDE_MAX && picture.width.toLong() * picture.height <= PIXELS_MAX
    val whole = if (!fits) null else if (Build.VERSION.SDK_INT >= 28) {
        ImageDecoder.decodeBitmap(ImageDecoder.createSource(ByteBuffer.wrap(picture.png))) { decoder, info, _ ->
            require(info.size.width == picture.width && info.size.height == picture.height)
            decoder.allocator = ImageDecoder.ALLOCATOR_SOFTWARE
        }
    } else BitmapFactory.decodeByteArray(picture.png, 0, picture.png.size)
    whole?.let { bitmap ->
        val parts = mutableListOf<Pair<IntOffset, ImageBitmap>>()
        for (y in 0 until bitmap.height step TILE) for (x in 0 until bitmap.width step TILE) {
            val part = Bitmap.createBitmap(bitmap, x, y, min(TILE, bitmap.width - x), min(TILE, bitmap.height - y))
            parts += IntOffset(x, y) to part.asImageBitmap()
        }
        if (parts.size > 1) bitmap.recycle()
        PictureTiles(bitmap.width, bitmap.height, parts)
    }
} catch (_: Throwable) { // no memory, too
    null
}

/** The picture in its frame: two fingers zoom, one moves it, a double tap comes close and goes back. */
@Composable
internal fun ZoomPicture(picture: PictureTiles, description: String, modifier: Modifier = Modifier) {
    val size = Size(picture.width.toFloat(), picture.height.toFloat())
    // A new picture of the same screen is looked at from where the last one was.
    var view by remember(size) { mutableStateOf(PictureView(size)) }
    fun act(words: String, next: () -> PictureView) = CustomAccessibilityAction(words) {
        view = next()
        true
    }
    Canvas(
        modifier.clipToBounds().onSizeChanged { view = view.inFrame(it.toSize()) }
            .pointerInput(size) { detectTransformGestures { finger, pan, zoom, _ -> view = view.zoomed(zoom, finger).moved(pan) } }
            .pointerInput(size) { detectTapGestures(onDoubleTap = { view = view.tapped(it) }) }
            .semantics {
                contentDescription = description
                role = Role.Image
                customActions = listOf(act("Zoom in") { view.zoomed(2f) }, act("Zoom out") { view.zoomed(0.5f) })
            }
    ) {
        if (view.frame.isEmpty()) return@Canvas
        val scale = view.scale
        val corner = view.corner
        fun place(x: Int, y: Int) = Offset(corner.x + x * scale, corner.y + y * scale).let { IntOffset(it.x.roundToInt(), it.y.roundToInt()) }
        for ((at, tile) in picture.tiles) {
            val from = place(at.x, at.y)
            val to = place(at.x + tile.width, at.y + tile.height)
            drawImage(
                tile, dstOffset = from, dstSize = IntSize(to.x - from.x, to.y - from.y),
                filterQuality = if (scale < 1) FilterQuality.Medium else if (scale < 3) FilterQuality.Low else FilterQuality.None
            )
        }
    }
}
