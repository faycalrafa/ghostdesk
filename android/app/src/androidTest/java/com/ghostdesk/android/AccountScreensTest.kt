package com.ghostdesk.android

import android.content.ClipData
import android.content.ClipboardManager
import android.graphics.Bitmap
import androidx.activity.compose.setContent
import androidx.compose.material3.Surface
import androidx.compose.runtime.Composable
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.data.ThemeMode
import com.ghostdesk.android.data.TransferUiState
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyFile
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.NearbyTransfer
import com.ghostdesk.android.theme.GhostDeskTheme
import com.ghostdesk.android.ui.account.AccountScreen
import com.ghostdesk.android.ui.hub.HubActions
import com.ghostdesk.android.ui.hub.HubScreen
import com.ghostdesk.android.ui.hub.StrangerContent
import com.ghostdesk.android.ui.hub.hubGroups
import com.ghostdesk.android.ui.nearby.NearbyRequestDialog
import com.ghostdesk.android.ui.viewer.ViewerClipboardBridge
import java.io.File
import java.net.InetAddress
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assume.assumeTrue
import org.junit.Test
import org.junit.runner.RunWith

/** Setup, a stranger's computer and a request with a username. Needs a device or an emulator. */
@RunWith(AndroidJUnit4::class)
class AccountScreensTest {
    private val instrumentation = InstrumentationRegistry.getInstrumentation()
    private val context = instrumentation.targetContext
    private val screens = Screens(instrumentation)

    @After
    fun close() = screens.close()

    private val request = NearbyTransfer(
        "1", true, "0123456789abcdef".repeat(2), "Pixel 8",
        listOf(NearbyFile("holiday.zip", 24_000_000), NearbyFile("a.jpg", 60_000), NearbyFile("b.jpg", 40_000)),
        peerUser = "Karim", claimsOwnUser = true
    )

    private fun device(n: Int, name: String, type: String = "desktop", user: String = "", paired: Boolean = false) =
        NearbyDevice("$n".repeat(32), name, type, InetAddress.getByName("192.168.1.$n"), 7445).copy(user = user, paired = paired)

    private val groups = hubGroups(
        listOf(SavedMachine("m", "Office", "https://office.example.ts.net")),
        listOf(
            device(1, "Living room PC", user = "faycal", paired = true), device(2, "Karim's laptop", user = "Karim"),
            device(3, "Lina's phone", "phone"), device(4, "A computer with a rather long name indeed", user = "Faycal").copy(mismatch = true)
        ),
        listOf(NearbyPaired("1".repeat(32), "Living room PC", "desktop", 0, "faycal"), NearbyPaired("5".repeat(32), "Old phone", "phone", 0, "faycal")),
        "faycal"
    )

    @Test
    fun setupIsShownOnceAndLaterEndsIt() {
        NearbyHub.settings(context).update { it.copy(setupDone = false) }
        screens.open()
        screens.await("Set up your devices")
        screens.tap(screens.await("Later"))
        screens.await("GhostDesk")
        assertNull(screens.find("Set up your devices"))
        screens.close()
        screens.open()
        screens.await("GhostDesk")
        Thread.sleep(500)
        assertNull("only once", screens.find("Set up your devices"))
    }

    @Test
    fun aRequestNamesThePersonAndWarnsAboutABorrowedUsername() {
        screens.show { NearbyRequestDialog(request) {} }
        screens.await("Karim · Pixel 8 wants to send 3 files")
        assertNotNull(screens.find("Uses your username, but is not one of your devices."))
        assertNotNull(screens.find("Code 0123-4567-89AB-CDEF"))
    }

    @Test
    fun waitingCanBeCancelled() {
        val item = groups.flatMap { it.items }.first { it.name == "Karim's laptop" }
        var cancelled = 0
        screens.show { Surface { StrangerContent(item, true, {}, {}) { cancelled++ } } }
        screens.await("Waiting for Karim to allow it…")
        screens.tap(screens.await("Cancel"))
        assertEquals(1, cancelled)
    }

    @Test
    fun aStrangersViewerGetsNoClipboard() {
        screens.open()
        screens.await("GhostDesk")
        var bridges: Pair<ViewerClipboardBridge, ViewerClipboardBridge>? = null
        instrumentation.runOnMainSync {
            (context.getSystemService(ClipboardManager::class.java)).setPrimaryClip(ClipData.newPlainText("t", "secret"))
            bridges = ViewerClipboardBridge(context, false) {} to ViewerClipboardBridge(context, true) {}
        }
        val (stranger, own) = bridges!!
        assertEquals("""{"kind":"empty"}""", stranger.readClipboard())
        assertEquals("""{"kind":"text","text":"secret"}""", own.readClipboard())
        instrumentation.runOnMainSync {
            context.getSystemService(ClipboardManager::class.java).setPrimaryClip(ClipData.newPlainText("t", ""))
        }
    }

    /** Only when asked with `-e pictures <name>`: saves what the screens look like, to be looked at. */
    @Test
    fun pictures() {
        val name = InstrumentationRegistry.getArguments().getString("pictures")
        assumeTrue(name != null)
        val folder = File(context.getExternalFilesDir(null), "pictures").apply { mkdirs() }
        fun picture(of: String, mode: ThemeMode, content: @Composable () -> Unit) {
            screens.show(mode, content)
            Thread.sleep(1_500)
            val file = File(folder, "$of-${mode.name.lowercase()}-$name.png")
            file.outputStream().use { instrumentation.uiAutomation.takeScreenshot().compress(Bitmap.CompressFormat.PNG, 100, it) }
            screens.close()
        }
        for (mode in ThemeMode.entries) {
            picture("hub", mode) {
                HubScreen(
                    groups, emptyMap(), TransferUiState(), false, null, {}, emptySet(), { HubActions({}, onSendFiles = {}) },
                    {}, {}, {}, {}, {}, emptyList(), "5C08-E2F1-6B7A-90D4", {}, {}, {}
                )
            }
            picture("setup", mode) { AccountScreen(null, false, false, null, { _, _ -> }, {}) }
            picture("request", mode) { NearbyRequestDialog(request) {} }
        }
    }
}
