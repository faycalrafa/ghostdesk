package com.ghostdesk.android

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.net.Uri
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import com.ghostdesk.android.ui.qr.readQrPicture
import com.google.zxing.qrcode.decoder.ErrorCorrectionLevel
import com.google.zxing.qrcode.encoder.Encoder
import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test
import org.junit.runner.RunWith

/** Codes read out of picture files: plain, small on a chat screenshot, inverted, and none. */
@RunWith(AndroidJUnit4::class)
class QrPictureTest {
    private val context = InstrumentationRegistry.getInstrumentation().targetContext
    private val text = "lightsout://me/" + "AbCd0123_-".repeat(20)

    private fun read(width: Int, height: Int, paint: (Canvas) -> Unit): String? {
        val picture = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        paint(Canvas(picture))
        val file = File(context.cacheDir, "qr-test.png")
        file.outputStream().use { picture.compress(Bitmap.CompressFormat.PNG, 100, it) }
        return readQrPicture(context, Uri.fromFile(file)).also { file.delete() }
    }

    private fun Canvas.code(left: Float, top: Float, side: Float, dark: Int, light: Int) {
        val matrix = Encoder.encode(text, ErrorCorrectionLevel.L).matrix
        val brush = Paint().apply { color = light }
        drawRect(left, top, left + side, top + side, brush)
        val step = side / (matrix.width + 8)
        brush.color = dark
        for (y in 0 until matrix.height) for (x in 0 until matrix.width) {
            if (matrix.get(x, y).toInt() == 1) {
                val atX = left + (x + 4) * step
                val atY = top + (y + 4) * step
                drawRect(atX, atY, atX + step, atY + step, brush)
            }
        }
    }

    @Test
    fun aPlainCodeIsRead() = assertEquals(text, read(600, 600) { it.code(0f, 0f, 600f, Color.BLACK, Color.WHITE) })

    @Test
    fun aSmallCodeOnAChatScreenshotIsRead() = assertEquals(text, read(1080, 2000) {
        it.drawColor(Color.rgb(30, 32, 36))
        val bubble = Paint().apply { color = Color.rgb(60, 64, 72) }
        for (row in 0 until 6) it.drawRect(40f, 80f + row * 120f, 700f, 160f + row * 120f, bubble)
        it.code(100f, 900f, 432f, Color.BLACK, Color.WHITE)
    })

    @Test
    fun anInvertedCodeIsRead() = assertEquals(text, read(600, 600) { it.code(0f, 0f, 600f, Color.WHITE, Color.BLACK) })

    @Test
    fun aPictureWithoutACodeGivesNothing() = assertNull(read(400, 400) { it.drawColor(Color.WHITE) })
}
