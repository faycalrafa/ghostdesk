package com.ghostdesk.android

import android.accessibilityservice.AccessibilityService
import android.app.UiAutomation
import android.content.ContentUris
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.os.Build
import android.os.ParcelFileDescriptor
import android.os.SystemClock
import android.provider.MediaStore
import androidx.compose.material3.SnackbarHostState
import androidx.compose.runtime.remember
import androidx.test.platform.app.InstrumentationRegistry
import com.ghostdesk.android.nearby.NearbyPrompt
import com.ghostdesk.android.nearby.NearbyRelation
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.remote.RemoteAccessibilityService
import com.ghostdesk.android.screen.AccessibilityScreen
import com.ghostdesk.android.screen.ScreenPhase
import com.ghostdesk.android.screen.ScreenPicture
import com.ghostdesk.android.screen.pngSize
import com.ghostdesk.android.screen.savePicture
import com.ghostdesk.android.screen.sharedPicture
import com.ghostdesk.android.ui.nearby.PromptDialog
import com.ghostdesk.android.ui.screen.PicturePage
import com.ghostdesk.android.ui.screen.PictureShown
import com.ghostdesk.android.ui.screen.pictureTiles
import java.io.ByteArrayOutputStream
import java.io.File
import java.time.LocalDateTime
import java.util.concurrent.CopyOnWriteArrayList
import kotlinx.serialization.json.JsonObject
import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test

/** Pictures of the screen with Android's own accessibility service, and the question about them. Only for an emulator. */
class ScreenPictureTest {
    private val instrumentation = InstrumentationRegistry.getInstrumentation()
    private val context = instrumentation.targetContext

    // Before anybody asks for the usual one, which switches other accessibility services off.
    private val device: UiAutomation = instrumentation.getUiAutomation(UiAutomation.FLAG_DONT_SUPPRESS_ACCESSIBILITY_SERVICES)
    private val screens = Screens(instrumentation)

    private fun shell(command: String) =
        ParcelFileDescriptor.AutoCloseInputStream(device.executeShellCommand(command)).use { it.readBytes() }

    private fun soon(what: String, look: () -> Boolean) {
        val end = SystemClock.elapsedRealtime() + 15_000
        while (!look()) {
            assertTrue("not in time: $what", SystemClock.elapsedRealtime() < end)
            Thread.sleep(100)
        }
    }

    private fun switch(on: Boolean) {
        val service = "${context.packageName}/${RemoteAccessibilityService::class.java.name}"
        shell(if (on) "settings put secure enabled_accessibility_services $service" else "settings delete secure enabled_accessibility_services")
        soon("the service, $on") { (RemoteAccessibilityService.screen() != null) == on }
    }

    @After
    fun off() {
        shell("input keyevent KEYCODE_WAKEUP")
        switch(false)
        screens.close()
    }

    @Test
    fun takesThisScreen() {
        assumeTrue(Build.FINGERPRINT.contains("generic") || Build.HARDWARE.contains("ranchu"))
        val screen = AccessibilityScreen(context)
        assertEquals("permission", screen.problem())
        assertNull(screen.take(5_000))
        switch(true)
        assertNull(screen.problem())
        screens.open()
        soon("GhostDesk in front counts") { screen.guarded() }
        device.performGlobalAction(AccessibilityService.GLOBAL_ACTION_HOME)
        soon("and not after it left") { !screen.guarded() }
        val size = context.resources.displayMetrics
        // The second at once: Android wants a pause in between.
        for (round in 1..2) {
            val picture = screen.take(5_000)
            assertNotNull("round $round", picture)
            assertEquals(picture!!.width to picture.height, pngSize(picture.png))
            assertEquals(size.widthPixels, picture.width)
            val seen = BitmapFactory.decodeByteArray(picture.png, 0, picture.png.size)
            assertFalse("something is on it", (0 until seen.height step 40).map { seen.getPixel(seen.width / 2, it) }.distinct().size < 2)
        }
        shell("input keyevent KEYCODE_SLEEP")
        soon("dark") { screen.problem() == "unavailable" }
    }

    @Test
    fun theQuestion() {
        val friend = NearbyServiceAsk(
            "0123456789abcdef".repeat(2), "Karim's laptop", "karim", "laptop", "", NearbyRelation.FRIEND, false, JsonObject(emptyMap())
        )
        screens.show { PromptDialog(NearbyPrompt("1", "screen", friend), "faycal") {} }
        screens.await("Karim's laptop wants a picture of this screen")
        screens.assertUsable("Allow", "Refuse")
        screens.picture("question")
    }

    /** Something like a desk, with a grid that shows blur, seams and crooked edges. */
    private fun desk(width: Int, height: Int): ScreenPicture {
        val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap)
        canvas.drawColor(Color.rgb(24, 60, 92))
        val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply { textSize = 48f }
        paint.color = Color.rgb(40, 84, 120)
        for (x in 0..width step 120) canvas.drawLine(x.toFloat(), 0f, x.toFloat(), height.toFloat(), paint)
        for (y in 0..height step 120) canvas.drawLine(0f, y.toFloat(), width.toFloat(), y.toFloat(), paint)
        paint.color = Color.rgb(245, 245, 245)
        canvas.drawRoundRect(width * 0.1f, height * 0.15f, width * 0.9f, height * 0.7f, 24f, 24f, paint)
        paint.color = Color.rgb(30, 30, 30)
        for (line in 0 until 12) canvas.drawText("Line $line of a letter on this screen", width * 0.14f, height * 0.15f + 90 + line * 70, paint)
        paint.color = Color.rgb(12, 12, 14)
        canvas.drawRect(0f, height - 96f, width.toFloat(), height.toFloat(), paint)
        paint.color = Color.WHITE
        canvas.drawText("14:05", width - 180f, height - 32f, paint)
        val out = ByteArrayOutputStream()
        bitmap.compress(Bitmap.CompressFormat.PNG, 100, out)
        return ScreenPicture(out.toByteArray(), width, height)
    }

    private val log = CopyOnWriteArrayList<String>()

    private fun page(phase: ScreenPhase, shown: PictureShown?, name: String = "Living room PC", asked: Boolean = false) {
        screens.close()
        screens.show {
            PicturePage(
                name, true, asked, phase, shown, remember { SnackbarHostState() }, { log += "back" }, { log += "refresh" }, { log += "save" }, { log += "share" }
            )
        }
        screens.await(name)
    }

    @Test
    fun thePage() {
        page(ScreenPhase.Asking, null, "Karim's laptop", asked = true)
        screens.picture("picture-asking")
        page(ScreenPhase.Loading(3_400_000, 8_100_000), null)
        screens.picture("picture-loading")
        page(ScreenPhase.Failed("unavailable"), null)
        screens.assertUsable("Try again")
        screens.picture("picture-failed")
        val at = LocalDateTime.of(2026, 12, 26, 14, 5, 9)
        for ((name, size) in listOf("wide" to (3840 to 2160), "tall" to (1440 to 3120), "huge" to (7680 to 4320))) {
            val picture = desk(size.first, size.second)
            val tiles = pictureTiles(picture)!!
            assertEquals(name, size, tiles.width to tiles.height)
            page(ScreenPhase.Ready(picture), PictureShown(picture, tiles, at))
            screens.assertUsable("Back", "Refresh", "Save", "Share")
            screens.picture("picture-$name")
            if (name == "tall") continue
            val middle = screens.await("The screen of Living room PC")
            screens.doubleTap(middle)
            Thread.sleep(500)
            screens.picture("picture-$name-near")
        }
        for (what in listOf("Refresh", "Save", "Share")) screens.tap(screens.control(what))
        assertEquals(listOf("refresh", "save", "share"), log.toList())
        val picture = desk(3840, 2160)
        val shown = PictureShown(picture, pictureTiles(picture)!!, at)
        page(ScreenPhase.Failed("timeout"), shown)
        screens.picture("picture-again-failed")
        page(ScreenPhase.Loading(3_400_000, 8_100_000), shown)
        screens.picture("picture-again")
        screens.sideways {
            screens.assertUsable("Back", "Save", "Share")
            screens.picture("picture-sideways")
        }
    }

    @Test
    fun filesOfAPicture() {
        val png = desk(300, 200).png
        val names = listOf("GhostDesk Test 1.png", "GhostDesk Test 2.png")
        val uris = names.map { sharedPicture(context, png, it)!! }
        assertEquals("only the last one stays", listOf(names[1]), File(context.cacheDir, "pictures").list()!!.toList())
        assertArrayEquals(png, context.contentResolver.openInputStream(uris[1])!!.use { it.readBytes() })
        File(context.cacheDir, "pictures").deleteRecursively()
        if (Build.VERSION.SDK_INT < 29) return
        assertTrue(savePicture(context, png, "GhostDesk Test.png"))
        val images = MediaStore.Images.Media.EXTERNAL_CONTENT_URI
        val columns = arrayOf(MediaStore.MediaColumns._ID, MediaStore.MediaColumns.RELATIVE_PATH, MediaStore.MediaColumns.IS_PENDING)
        context.contentResolver.query(images, columns, "${MediaStore.MediaColumns.DISPLAY_NAME} LIKE 'GhostDesk Test%'", null, null)!!.use {
            assertTrue("it is in the gallery", it.moveToFirst())
            assertEquals("Pictures/GhostDesk/" to 0, it.getString(1) to it.getInt(2))
            context.contentResolver.delete(ContentUris.withAppendedId(images, it.getLong(0)), null, null)
        }
    }
}
