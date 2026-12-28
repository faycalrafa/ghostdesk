package com.ghostdesk.android.face

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Matrix
import android.graphics.Paint
import android.graphics.Rect
import android.media.ExifInterface
import android.net.Uri
import com.ghostdesk.android.data.AppLog
import java.io.ByteArrayOutputStream
import java.security.MessageDigest

/* What a picture must be (icm/docs/reach.md, R14), and how one is made from a photo. */

internal const val FACE_MAX = 49_152
internal const val FACE_SIDE = 256
internal const val FACE_ZOOM_MAX = 4f
private val QUALITIES = intArrayOf(85, 70, 55)

internal fun faceDigest(data: ByteArray): String =
    MessageDigest.getInstance("SHA-256").digest(data).joinToString("") { "%02x".format(it.toInt() and 0xFF) }

private fun at(d: ByteArray, i: Int) = d[i].toInt() and 0xFF

/**
 * FF D8 FF, one frame C0 or C2 of 256 x 256 with 1 or 3 components, no APP1 to APP15 and no comment, FF D9 at the end,
 * at most [FACE_MAX].
 */
internal fun faceJpegOk(d: ByteArray): Boolean {
    if (d.size < 4 || d.size > FACE_MAX || at(d, 0) != 0xFF || at(d, 1) != 0xD8 || at(d, 2) != 0xFF) return false
    var i = 2
    var frames = 0
    var scan = false // inside entropy-coded bytes
    while (i + 1 < d.size) {
        if (at(d, i) != 0xFF) {
            if (!scan) return false
            i++
            continue
        }
        val m = at(d, i + 1)
        if (m == 0xFF) {
            i++
            continue
        }
        if (scan && (m == 0x00 || m in 0xD0..0xD7)) {
            i += 2
            continue
        }
        if (m == 0xD9) return i + 2 == d.size && frames == 1
        if (i + 4 > d.size) return false
        val n = at(d, i + 2) shl 8 or at(d, i + 3)
        if (n < 2 || n > d.size - i - 2) return false
        if (m == 0xC0 || m == 0xC2) {
            if (n < 8 || ++frames > 1 || (at(d, i + 5) shl 8 or at(d, i + 6)) != FACE_SIDE ||
                (at(d, i + 7) shl 8 or at(d, i + 8)) != FACE_SIDE || at(d, i + 9).let { it != 1 && it != 3 }
            ) return false
        } else if (m != 0xC4 && m != 0xDA && m != 0xDB && m != 0xDD && m != 0xE0) {
            return false // other frames, metadata, comments
        }
        scan = m == 0xDA
        i += 2 + n
    }
    return false
}

/** Without APP1 to APP15 and comments, which Android may write (a colour profile) and no side takes. */
internal fun faceStrip(d: ByteArray): ByteArray {
    val out = ByteArrayOutputStream(d.size)
    var i = 2
    if (d.size < 2) return d
    out.write(d, 0, 2)
    while (i + 4 <= d.size && at(d, i) == 0xFF && at(d, i + 1) != 0xDA) {
        val m = at(d, i + 1)
        val n = 2 + (at(d, i + 2) shl 8 or at(d, i + 3))
        if (n > d.size - i) return d
        if (m !in 0xE1..0xEF && m != 0xFE) out.write(d, i, n)
        i += n
    }
    out.write(d, i, d.size - i)
    return out.toByteArray()
}

/** The square of a photo of [w] x [h] that is shown: its corner and side. */
internal data class FaceCut(val x: Int, val y: Int, val side: Int)

/** At [zoom] 1 the largest square; its middle is [cx], [cy], kept within the photo. */
internal fun faceCut(w: Int, h: Int, zoom: Float, cx: Float, cy: Float): FaceCut {
    val side = (minOf(w, h) / zoom.coerceIn(1f, FACE_ZOOM_MAX)).toInt().coerceAtLeast(1)
    return FaceCut((cx - side / 2f).toInt().coerceIn(0, w - side), (cy - side / 2f).toInt().coerceIn(0, h - side), side)
}

/** The photo behind [uri], turned upright and small enough to work with; null when it is none. Not on the main thread. */
internal fun faceLoad(context: Context, uri: Uri): Bitmap? = try {
    fun <T> stream(block: (java.io.InputStream) -> T): T? = context.contentResolver.openInputStream(uri)?.use(block)
    val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
    stream { BitmapFactory.decodeStream(it, null, bounds) }
    val short = minOf(bounds.outWidth, bounds.outHeight)
    val long = maxOf(bounds.outWidth, bounds.outHeight)
    if (short <= 0) null else {
        var sample = 1
        while (short / (sample * 2) >= FACE_SIDE * 4 || long / sample > 4096) sample *= 2
        val raw = stream { BitmapFactory.decodeStream(it, null, BitmapFactory.Options().apply { inSampleSize = sample }) }
        val turn = stream {
            ExifInterface(it).getAttributeInt(ExifInterface.TAG_ORIENTATION, ExifInterface.ORIENTATION_NORMAL)
        } ?: ExifInterface.ORIENTATION_NORMAL
        raw?.let { turned(it, turn) }
    }
} catch (e: Exception) {
    AppLog.w("Nearby", "A picture could not be read: ${e.javaClass.simpleName}")
    null
} catch (e: OutOfMemoryError) {
    null
}

private fun turned(picture: Bitmap, turn: Int): Bitmap {
    val matrix = Matrix()
    when (turn) {
        ExifInterface.ORIENTATION_FLIP_HORIZONTAL -> matrix.postScale(-1f, 1f)
        ExifInterface.ORIENTATION_ROTATE_180 -> matrix.postRotate(180f)
        ExifInterface.ORIENTATION_FLIP_VERTICAL -> matrix.postScale(1f, -1f)
        ExifInterface.ORIENTATION_TRANSPOSE -> matrix.apply { postRotate(90f); postScale(-1f, 1f) }
        ExifInterface.ORIENTATION_ROTATE_90 -> matrix.postRotate(90f)
        ExifInterface.ORIENTATION_TRANSVERSE -> matrix.apply { postRotate(270f); postScale(-1f, 1f) }
        ExifInterface.ORIENTATION_ROTATE_270 -> matrix.postRotate(270f)
        else -> return picture
    }
    return Bitmap.createBitmap(picture, 0, 0, picture.width, picture.height, matrix, true)
}

/** [cut] of [photo] as a picture of 256 x 256 within 48 KB; null when none comes out. */
internal fun faceEncode(photo: Bitmap, cut: FaceCut): ByteArray? {
    val square = Bitmap.createBitmap(FACE_SIDE, FACE_SIDE, Bitmap.Config.ARGB_8888)
    Canvas(square).apply {
        drawColor(Color.WHITE) // JPEG has no transparency: what was clear would turn black
        drawBitmap(
            photo, Rect(cut.x, cut.y, cut.x + cut.side, cut.y + cut.side), Rect(0, 0, FACE_SIDE, FACE_SIDE),
            Paint(Paint.FILTER_BITMAP_FLAG)
        )
    }
    return QUALITIES.asSequence().map { quality ->
        faceStrip(ByteArrayOutputStream().also { square.compress(Bitmap.CompressFormat.JPEG, quality, it) }.toByteArray())
    }.firstOrNull(::faceJpegOk)
}
