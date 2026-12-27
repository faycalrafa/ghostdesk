package com.ghostdesk.android.chat

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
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

    /** Size and small picture of a file that goes as it is; null when [uri] is no picture. */
    fun look(uri: Uri): PictureLook? = try {
        if (!isOthersContent(uri.scheme, uri.authority, context.packageName)) null else decoded(uri, THUMB_SIDE)?.let {
            PictureLook(it.w, it.h, thumb(it.picture))
        }
    } catch (e: Exception) {
        null
    } catch (e: OutOfMemoryError) {
        null
    }

    /** A picture the right way up, smaller than the one in the file, whose size is [w] and [h]. */
    private class Decoded(val picture: Bitmap, val w: Int, val h: Int)

    private fun thumb(picture: Bitmap): String = jpeg(scaled(picture, THUMB_SIDE), 50)
        .let { if (it.size <= THUMB_BYTES) Base64.encodeToString(it, Base64.NO_WRAP) else "" }

    private fun decoded(uri: Uri, side: Int): Decoded? {
        val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        stream(uri) { BitmapFactory.decodeStream(it, null, bounds) }
        val longest = maxOf(bounds.outWidth, bounds.outHeight)
        if (longest <= 0) return null
        var sample = 1
        while (longest / (sample * 2) >= side) sample *= 2
        val raw = stream(uri) { BitmapFactory.decodeStream(it, null, BitmapFactory.Options().apply { inSampleSize = sample }) }
            ?: return null
        val turn = stream(uri) {
            ExifInterface(it).getAttributeInt(ExifInterface.TAG_ORIENTATION, ExifInterface.ORIENTATION_NORMAL)
        } ?: ExifInterface.ORIENTATION_NORMAL
        val lies = turn in ExifInterface.ORIENTATION_TRANSPOSE..ExifInterface.ORIENTATION_ROTATE_270
        val (w, h) = if (lies) bounds.outHeight to bounds.outWidth else bounds.outWidth to bounds.outHeight
        return Decoded(turned(raw, turn), w, h)
    }

    private fun read(uri: Uri): PreparedPhoto? {
        val picture = scaled((decoded(uri, SIDE) ?: return null).picture, SIDE)
        val data = QUALITIES.asSequence().map { jpeg(picture, it) }.firstOrNull { it.size <= CHAT_SMALL } ?: return null
        return PreparedPhoto(named(uri), data, picture.width, picture.height, thumb(picture))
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
        ByteArrayOutputStream().also { opaque(picture).compress(Bitmap.CompressFormat.JPEG, quality, it) }.toByteArray()

    /** JPEG has no transparency: what was clear would turn black. */
    private fun opaque(picture: Bitmap): Bitmap = if (!picture.hasAlpha()) picture else
        Bitmap.createBitmap(picture.width, picture.height, Bitmap.Config.ARGB_8888).also {
            Canvas(it).apply { drawColor(Color.WHITE); drawBitmap(picture, 0f, 0f, null) }
        }
}
