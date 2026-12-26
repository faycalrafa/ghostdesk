package com.ghostdesk.android.chat

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Matrix
import android.media.ExifInterface
import android.net.Uri
import android.provider.OpenableColumns
import android.util.Base64
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.data.isOthersContent
import java.io.ByteArrayOutputStream

private const val SIDE = 1600
private const val THUMB_SIDE = 160
private const val THUMB_BYTES = 12_288
private val QUALITIES = intArrayOf(82, 70, 55, 40)

/** Makes a picture small enough to go with its message. Reads and writes: not on the main thread. */
class ChatPhotos(private val context: Context) {
    /** Null when [uri] is no picture; it is then sent as a file. */
    fun prepare(uri: Uri): PreparedPhoto? = try {
        if (!isOthersContent(uri.scheme, uri.authority, context.packageName) && !own(uri)) null else read(uri)
    } catch (e: Exception) {
        AppLog.w("Chat", "A picture could not be read: ${e.javaClass.simpleName}")
        null
    } catch (e: OutOfMemoryError) {
        null
    }

    /** The camera writes into this app's cache. */
    private fun own(uri: Uri) = uri.scheme == "content" && uri.authority.orEmpty().startsWith("${context.packageName}.") &&
        uri.pathSegments.firstOrNull() == "pictures"

    private fun <T> stream(uri: Uri, block: (java.io.InputStream) -> T): T? =
        context.contentResolver.openInputStream(uri)?.use(block)

    private fun read(uri: Uri): PreparedPhoto? {
        val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        stream(uri) { BitmapFactory.decodeStream(it, null, bounds) }
        val longest = maxOf(bounds.outWidth, bounds.outHeight)
        if (longest <= 0) return null
        var sample = 1
        while (longest / (sample * 2) >= SIDE) sample *= 2
        val decoded = stream(uri) { BitmapFactory.decodeStream(it, null, BitmapFactory.Options().apply { inSampleSize = sample }) }
            ?: return null
        val turn = stream(uri) {
            ExifInterface(it).getAttributeInt(ExifInterface.TAG_ORIENTATION, ExifInterface.ORIENTATION_NORMAL)
        } ?: ExifInterface.ORIENTATION_NORMAL
        val picture = scaled(turned(decoded, turn), SIDE)
        val data = QUALITIES.asSequence().map { jpeg(picture, it) }.firstOrNull { it.size <= CHAT_SMALL } ?: return null
        val thumb = jpeg(scaled(picture, THUMB_SIDE), 50)
        val encoded = if (thumb.size <= THUMB_BYTES) Base64.encodeToString(thumb, Base64.NO_WRAP) else ""
        return PreparedPhoto(named(uri), data, picture.width, picture.height, encoded)
    }

    private fun named(uri: Uri): String {
        val given = context.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)
            ?.use { if (it.moveToFirst()) it.getString(0) else null }
        return (given?.substringBeforeLast('.')?.ifEmpty { null } ?: "Photo") + ".jpg"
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

    private fun scaled(picture: Bitmap, side: Int): Bitmap {
        val longest = maxOf(picture.width, picture.height)
        if (longest <= side) return picture
        return Bitmap.createScaledBitmap(
            picture, maxOf(1, picture.width * side / longest), maxOf(1, picture.height * side / longest), true
        )
    }

    private fun jpeg(picture: Bitmap, quality: Int): ByteArray =
        ByteArrayOutputStream().also { picture.compress(Bitmap.CompressFormat.JPEG, quality, it) }.toByteArray()
}
