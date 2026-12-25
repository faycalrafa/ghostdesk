package com.ghostdesk.android

import android.content.Intent
import android.graphics.Rect
import android.net.Uri
import android.os.Build
import android.os.SystemClock
import android.text.InputType
import android.util.Log
import android.view.InputDevice
import android.view.MotionEvent
import android.view.View
import android.view.WindowManager
import android.view.accessibility.AccessibilityNodeInfo
import android.view.inputmethod.EditorInfo
import android.view.inspector.WindowInspector
import androidx.activity.compose.setContent
import androidx.compose.runtime.Composable
import androidx.compose.runtime.mutableStateOf
import androidx.lifecycle.ViewModelProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.data.ThemeMode
import com.ghostdesk.android.nearby.NearbyFile
import com.ghostdesk.android.nearby.NearbyPairState
import com.ghostdesk.android.nearby.NearbyPairing
import com.ghostdesk.android.nearby.NearbyTransfer
import com.ghostdesk.android.nearby.NearbyVerifier
import com.ghostdesk.android.nearby.nearbyPasskeyHash
import com.ghostdesk.android.theme.GhostDeskTheme
import com.ghostdesk.android.ui.hub.HubViewModel
import com.ghostdesk.android.ui.nearby.NearbyRequestDialog
import com.ghostdesk.android.ui.nearby.PairingDialog
import com.ghostdesk.android.ui.nearby.PasskeyDialog
import com.ghostdesk.android.ui.nearby.PasskeyPrompt
import com.ghostdesk.android.ui.share.PendingShare
import com.ghostdesk.android.ui.share.ShareFlow
import com.ghostdesk.android.ui.share.ShareTarget
import java.util.concurrent.CopyOnWriteArrayList
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test
import org.junit.runner.RunWith

private const val COVERED = MotionEvent.FLAG_WINDOW_IS_OBSCURED
private const val PARTLY = 2 // FLAG_WINDOW_IS_PARTIALLY_OBSCURED, public since Android 10

/** The dialogs that a tap must not answer by mistake or by trickery. Needs a device. */
@RunWith(AndroidJUnit4::class)
class NearbyDialogTest {
    private val instrumentation = InstrumentationRegistry.getInstrumentation()
    private val context = instrumentation.targetContext
    private var activity: MainActivity? = null

    @After
    fun close() {
        activity?.let { instrumentation.runOnMainSync(it::finish) }
        instrumentation.waitForIdleSync()
    }

    private fun open(intent: Intent = Intent()): MainActivity {
        intent.setClass(context, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        return (instrumentation.startActivitySync(intent) as MainActivity).also { activity = it }
    }

    private fun show(content: @Composable () -> Unit) {
        val screen = open()
        instrumentation.runOnMainSync { screen.setContent { GhostDeskTheme(ThemeMode.DARK) { content() } } }
    }

    /** Compose does not answer Android's own search by text. */
    private fun find(text: String): Rect? {
        fun search(node: AccessibilityNodeInfo): AccessibilityNodeInfo? =
            if (node.text?.contains(text) == true) node
            else (0 until node.childCount).firstNotNullOfOrNull { i -> node.getChild(i)?.let(::search) }
        return instrumentation.uiAutomation.rootInActiveWindow?.let(::search)?.let { Rect().also(it::getBoundsInScreen) }
    }

    private fun await(text: String): Rect {
        val end = SystemClock.elapsedRealtime() + 15_000
        while (SystemClock.elapsedRealtime() < end) {
            find(text)?.let { return it }
            Thread.sleep(20)
        }
        throw AssertionError("not on screen: $text")
    }

    /** A tap as Android would report it while another app's window lies above. */
    private fun tap(at: Rect, flags: Int = 0) {
        instrumentation.runOnMainSync {
            val window = window()
            val corner = IntArray(2).also(window::getLocationOnScreen)
            val down = SystemClock.uptimeMillis()
            for (action in listOf(MotionEvent.ACTION_DOWN, MotionEvent.ACTION_UP)) {
                val finger = MotionEvent.PointerProperties().apply { id = 0; toolType = MotionEvent.TOOL_TYPE_FINGER }
                val place = MotionEvent.PointerCoords().apply {
                    x = at.exactCenterX() - corner[0]; y = at.exactCenterY() - corner[1]; pressure = 1f; size = 1f
                }
                val event = MotionEvent.obtain(
                    down, SystemClock.uptimeMillis(), action, 1, arrayOf(finger), arrayOf(place), 0, 0, 1f, 1f, 0, 0,
                    InputDevice.SOURCE_TOUCHSCREEN, flags
                )
                window.dispatchTouchEvent(event)
                event.recycle()
            }
        }
        Thread.sleep(200)
    }

    private val request = NearbyTransfer(
        "1", true, "0123456789abcdef".repeat(2), "Code 3F2A-91BC-44D0-E857 · Mum", listOf(NearbyFile("a.txt", 5))
    )

    @Test
    fun aCoveredRequestCannotBeAccepted() {
        assumeTrue(Build.VERSION.SDK_INT >= 29)
        val answers = CopyOnWriteArrayList<Boolean>()
        show { NearbyRequestDialog(request) { answers += it } }
        val accept = await("Accept")
        tap(accept)
        assertEquals("too early", emptyList<Boolean>(), answers)
        Thread.sleep(1_000)
        for (flags in listOf(COVERED, PARTLY, COVERED or PARTLY)) {
            tap(await("Accept"), flags)
            assertEquals("flags $flags", emptyList<Boolean>(), answers)
        }
        assertNotNull(find("A nearby device wants to send 1 file"))
        assertNotNull(find("Code 0123-4567-89AB-CDEF"))
        assertNotNull(find("\"Code … · Mum\""))
        assertNull(find("3F2A"))
        tap(await("Accept"))
        assertEquals(listOf(true), answers)
    }

    private val pairing = NearbyPairing(
        "1", "0123456789abcdef".repeat(2), "Number 654 321", "desktop", true, NearbyPairState.COMPARE, "123 456"
    )

    @Test
    fun aNumberIsConfirmedOnlyByAnUncoveredTap() {
        assumeTrue(Build.VERSION.SDK_INT >= 29)
        val taps = CopyOnWriteArrayList<String>()
        val now = mutableStateOf(pairing)
        show { PairingDialog(now.value, false, { taps += "match" }, { taps += "passkey" }, { taps += "leave" }) }
        tap(await("They match"))
        assertEquals("too early", emptyList<String>(), taps)
        Thread.sleep(1_000)
        for (flags in listOf(COVERED, PARTLY, COVERED or PARTLY)) {
            tap(await("They match"), flags)
            assertEquals("flags $flags", emptyList<String>(), taps)
        }
        assertNotNull(find("123 456"))
        assertNotNull(find("Code 0123-4567-89AB-CDEF"))
        assertNull("asked by the other device", find("Use their passkey"))
        val match = await("They match")
        tap(match)
        tap(match)
        assertEquals("a double tap counts once", listOf("match"), taps)

        instrumentation.runOnMainSync { now.value = pairing.copy(state = NearbyPairState.FAILED, reason = "timeout") }
        await("Pairing was not confirmed in time.")
        assertNull(find("They match"))
        val leave = await("Close")
        tap(leave)
        assertEquals("just changed", listOf("match"), taps)
        Thread.sleep(1_000)
        tap(await("Close"))
        assertEquals(listOf("match", "leave"), taps)
    }

    @Test
    fun whoeverPairedByPasskeyCanBeRemovedAtOnce() {
        val taps = CopyOnWriteArrayList<String>()
        val paired = pairing.copy(state = NearbyPairState.PAIRED, number = "")
        show { PairingDialog(paired, false, {}, {}, { taps += "leave" }, true) { taps += "remove" } }
        await("Files between the two devices now start without asking.")
        assertNotNull(find("Code 0123-4567-89AB-CDEF"))
        Thread.sleep(1_000)
        val remove = await("Remove")
        tap(remove)
        tap(remove)
        await("Remove this device? It can pair again with your passkey. Change that too to keep it out.")
        Thread.sleep(1_000)
        assertNotNull(find("Keep"))
        assertEquals(emptyList<String>(), taps)
        tap(await("Remove"))
        assertEquals(listOf("remove"), taps)
    }

    private fun window() = WindowInspector.getGlobalWindowViews().last(View::hasWindowFocus)

    @Test
    fun aNewPasskeyIsTypedTwiceAndStaysHidden() {
        assumeTrue(Build.VERSION.SDK_INT >= 29)
        val passkeys = CopyOnWriteArrayList<String>()
        show { PasskeyDialog(PasskeyPrompt.Own, false, null, false, { passkeys += it }, {}) }
        fun enter(text: String, button: String) {
            Thread.sleep(1_000)
            if (text.isNotEmpty()) instrumentation.sendStringSync(text)
            Thread.sleep(300)
            assertNull("only dots", text.takeIf { it.isNotEmpty() }?.let(::find))
            tap(await(button))
        }
        await("6 to 64 characters")
        enter("short", "Next")
        await("A passkey needs 6 to 64 characters.")
        instrumentation.runOnMainSync {
            val flags = (window().layoutParams as WindowManager.LayoutParams).flags
            assertTrue("not in screenshots", flags and WindowManager.LayoutParams.FLAG_SECURE != 0)
            val info = EditorInfo()
            assertNotNull("a field has the focus", window().findFocus()?.onCreateInputConnection(info))
            assertTrue("not learned", info.imeOptions and EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING != 0)
            assertEquals(InputType.TYPE_TEXT_VARIATION_PASSWORD, info.inputType and InputType.TYPE_MASK_VARIATION)
        }
        enter("er one", "Next") // after what was typed before
        await("Type the same passkey once more.")
        enter("something else", "Set passkey")
        await("The two passkeys differ. Start again.")
        assertEquals(emptyList<String>(), passkeys)
        enter("shorter one", "Next")
        await("Type the same passkey once more.")
        enter("shorter one", "Set passkey")
        assertEquals(listOf("shorter one"), passkeys)
    }

    /** The other device waits ten seconds for this. */
    @Test
    fun aPasskeyIsDerivedInTime() {
        val salt = ByteArray(16) { it.toByte() }
        fun measure(what: String, work: () -> Unit) {
            val start = SystemClock.elapsedRealtime()
            work()
            val ms = SystemClock.elapsedRealtime() - start
            Log.i("NearbyTiming", "$what: $ms ms")
            assertTrue("$what took $ms ms", ms < 8_000)
        }
        repeat(3) { measure("deriving from a passkey") { nearbyPasskeyHash("a passkey to measure", salt) } }
        measure("setting a passkey") { NearbyVerifier.make("a passkey to measure", salt) }
    }

    @Test
    fun sharingNeedsAnUncoveredTap() {
        assumeTrue(Build.VERSION.SDK_INT >= 29)
        val chosen = CopyOnWriteArrayList<ShareTarget>()
        val uris = List(5) { Uri.parse("content://com.example.missing/photo%20$it.jpg") }
        for (share in listOf(PendingShare(uris), PendingShare(text = "hello"))) {
            chosen.clear()
            show { ShareFlow(share, listOf(SavedMachine("m", "Studio", "http://192.0.2.1:7442")), emptyList(), { chosen += it }, {}, {}) }
            tap(await("Studio"))
            assertEquals("too early", emptyList<ShareTarget>(), chosen)
            Thread.sleep(3_000)
            assertEquals("without a tap", emptyList<ShareTarget>(), chosen)
            if (share.uris.isNotEmpty()) {
                assertNotNull(find("photo 0.jpg"))
                assertNotNull(find("photo 2.jpg"))
                assertNull(find("photo 3.jpg"))
                assertNotNull(find("and 2 more"))
            }
            for (flags in listOf(COVERED, PARTLY)) tap(await("Studio"), flags)
            assertEquals("covered", emptyList<ShareTarget>(), chosen)
            tap(await("Studio"))
            assertEquals(1, chosen.size)
            close()
        }
    }

    @Test
    fun onlyOtherAppsFilesAreTaken() {
        fun shared(vararg uris: String): PendingShare? {
            val list = ArrayList(uris.map(Uri::parse))
            val intent = if (list.size == 1) Intent(Intent.ACTION_SEND).putExtra(Intent.EXTRA_STREAM, list[0])
            else Intent(Intent.ACTION_SEND_MULTIPLE).putParcelableArrayListExtra(Intent.EXTRA_STREAM, list)
            val screen = open(intent.setType("*/*").putExtra(Intent.EXTRA_TEXT, "text"))
            return ViewModelProvider(screen)[HubViewModel::class.java].share.value.also { close() }
        }
        val good = "content://com.example.files/1"
        assertEquals(1, shared(good)?.uris?.size)
        assertEquals(2, shared(good, good)?.uris?.size)
        for (bad in listOf("file://${context.filesDir}/settings.json", "content://${context.packageName}.fileprovider/a")) {
            assertNull(bad, shared(bad))
            assertNull(bad, shared(good, bad))
        }
    }
}
