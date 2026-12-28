package com.ghostdesk.android.ui.qr

import android.content.ClipboardManager
import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.ImageDecoder
import android.net.Uri
import android.os.Build
import com.ghostdesk.android.data.AppLog
import com.google.zxing.BinaryBitmap
import com.google.zxing.DecodeHintType
import com.google.zxing.LuminanceSource
import com.google.zxing.RGBLuminanceSource
import com.google.zxing.ReaderException
import com.google.zxing.common.HybridBinarizer
import com.google.zxing.qrcode.QRCodeReader
import java.io.ByteArrayOutputStream
import java.nio.ByteBuffer

/* A code out of a picture or out of the clipboard (R13), without the camera. */

private const val FILE_MAX = 20 * 1024 * 1024
private const val SIDE_MAX = 1600
private const val SIDE_SMALL = 800

/** The clipboard's text when it holds a Lightsout code. Android gives it only while the app is in front. */
internal fun pastedCode(context: Context): String? = runCatching {
    context.getSystemService(ClipboardManager::class.java)?.primaryClip?.getItemAt(0)?.coerceToText(context)?.toString()
}.getOrNull()?.takeIf { "lightsout://" in it }

/** The text of the QR code in the picture behind [uri]; null when there is none. Not on the main thread. */
internal fun readQrPicture(context: Context, uri: Uri): String? = try {
    val bytes = context.contentResolver.openInputStream(uri)?.use { from ->
        val out = ByteArrayOutputStream()
        val part = ByteArray(64 * 1024)
        while (out.size() <= FILE_MAX) {
            val got = from.read(part)
            if (got < 0) break
            out.write(part, 0, got)
        }
        out.toByteArray().takeIf { it.size <= FILE_MAX }
    }
    bytes?.let { decodePicture(it) }?.let { picture ->
        qrIn(picture) ?: scaled(picture, SIDE_SMALL).takeIf { it !== picture }?.let(::qrIn)
    }
} catch (e: Exception) {
    AppLog.w("Qr", "The picture cannot be read: ${e.javaClass.simpleName}")
    null
} catch (_: OutOfMemoryError) {
    AppLog.w("Qr", "The picture is too large to read")
    null
}

/** At most [SIDE_MAX] on its longest side. */
private fun decodePicture(bytes: ByteArray): Bitmap? {
    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
        return ImageDecoder.decodeBitmap(ImageDecoder.createSource(ByteBuffer.wrap(bytes))) { decoder, info, _ ->
            decoder.allocator = ImageDecoder.ALLOCATOR_SOFTWARE // its pixels are read
            val longest = maxOf(info.size.width, info.size.height)
            if (longest > SIDE_MAX) {
                decoder.setTargetSize(
                    maxOf(1, info.size.width * SIDE_MAX / longest), maxOf(1, info.size.height * SIDE_MAX / longest)
                )
            }
        }
    }
    val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
    BitmapFactory.decodeByteArray(bytes, 0, bytes.size, bounds)
    var sample = 1
    while (maxOf(bounds.outWidth, bounds.outHeight) / (sample * 2) >= SIDE_MAX) sample *= 2
    val options = BitmapFactory.Options().apply { inSampleSize = sample }
    return BitmapFactory.decodeByteArray(bytes, 0, bytes.size, options)?.let { scaled(it, SIDE_MAX) }
}

private fun scaled(picture: Bitmap, side: Int): Bitmap {
    val longest = maxOf(picture.width, picture.height)
    if (longest <= side) return picture
    return Bitmap.createScaledBitmap(
        picture, maxOf(1, picture.width * side / longest), maxOf(1, picture.height * side / longest), true
    )
}

private fun qrIn(picture: Bitmap): String? {
    val pixels = IntArray(picture.width * picture.height)
    picture.getPixels(pixels, 0, picture.width, 0, 0, picture.width, picture.height)
    return qrInPixels(picture.width, picture.height, pixels)
}

/** As it is, then inverted: a code may be light on dark. */
internal fun qrInPixels(width: Int, height: Int, pixels: IntArray): String? {
    val source: LuminanceSource = RGBLuminanceSource(width, height, pixels)
    val reader = QRCodeReader()
    for (from in listOf(source, source.invert())) {
        try {
            return reader.decode(BinaryBitmap(HybridBinarizer(from)), mapOf(DecodeHintType.TRY_HARDER to true)).text
        } catch (_: ReaderException) {
            reader.reset()
        }
    }
    return null
}
