package com.ghostdesk.android

import com.ghostdesk.android.remote.ControllerSnapshot
import com.ghostdesk.android.remote.RemoteAction
import com.ghostdesk.android.remote.RemoteOutput
import com.ghostdesk.android.remote.RemoteState
import com.ghostdesk.android.ui.remote.PadBridge
import com.ghostdesk.android.ui.remote.PadEvents
import com.ghostdesk.android.ui.remote.PadHeld
import com.ghostdesk.android.ui.remote.padAsset
import com.ghostdesk.android.ui.remote.padSnapshot
import com.ghostdesk.android.ui.remote.virtualPad
import java.io.File
import kotlinx.coroutines.flow.MutableStateFlow
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** The gamepad page: which files it gets and what it may tell the app. */
class PadPageTest {
    private class Told : PadEvents {
        val log = mutableListOf<Any>()
        override fun pad(state: ControllerSnapshot) { log += state }
        override fun key(code: String, down: Boolean) { log += "$code $down" }
        override fun mouse(button: Int, down: Boolean) { log += "mouse $button $down" }
        override fun vibrate(ms: Int) { log += "vibrate $ms" }
        override fun preset(type: Int) { log += "preset $type" }
        override fun close() { log += "close" }
    }

    /** What reached the other device. */
    private class Output : RemoteOutput {
        val log = mutableListOf<String>()
        override val state = MutableStateFlow(RemoteState())
        override fun action(a: RemoteAction, down: Boolean) = Unit
        override fun move(dx: Int, dy: Int) = Unit
        override fun button(i: Int, down: Boolean) { log += "$i $down" }
        override fun scroll(dx: Int, dy: Int) = Unit
        override fun text(s: String) = Unit
        override fun key(domCode: String, mods: Int, down: Boolean) { log += "$domCode $down" }
        override fun gamepad(s: ControllerSnapshot?, type: Int) = Unit
        override fun close() = Unit
    }

    @Test
    fun onlyFilesOfThePageAreGiven() {
        assertEquals("padroot/pad/pad.js" to "text/javascript", padAsset("/pad/pad.js"))
        assertEquals("padroot/i18n/fr.json" to "application/json", padAsset("/i18n/fr.json"))
        assertEquals("padroot/i18n/hub/zh-Hans.json" to "application/json", padAsset("/i18n/hub/zh-Hans.json"))
        for (path in listOf("/../x", "/../x.js", "/pad/%2e%2e/x", "/pad/%2e%2e/x.js", "/pad/x.exe", "/pad/", "//x.js", "pad.js", "")) {
            assertNull(path, padAsset(path))
        }
    }

    /** What the page loads is really among the files that the build takes along. */
    @Test
    fun everyFileOfThePageIsKnown() {
        val web = generateSequence(File("").absoluteFile) { it.parentFile }.map { File(it, "web/pad/index.html") }.first { it.isFile }
        for (name in Regex("(?:href|src)=\"([^\"]+)\"").findAll(web.readText()).map { it.groupValues[1] }) {
            val file = File(web.parentFile, name).normalize()
            assertTrue(name, file.isFile)
            assertTrue(name, padAsset("/" + file.relativeTo(web.parentFile.parentFile).invariantSeparatorsPath) != null)
        }
    }

    @Test
    fun valuesArePutIntoTheirRange() {
        assertEquals(
            ControllerSnapshot(0x7FFF, -1f, 1f, 0.5f, 0f, 0f, 1f),
            padSnapshot("""{"buttons":-1,"lx":-7,"ly":9,"rx":0.5,"ry":0,"lt":-1,"rt":3}""")
        )
        for (bad in listOf("", "[]", "{", "{}", """{"buttons":"x"}""", """{"buttons":1,"lx":NaN,"ly":0,"rx":0,"ry":0,"lt":0,"rt":0}""")) {
            assertNull(bad, padSnapshot(bad))
        }
    }

    @Test
    fun badCallsAreDropped() {
        val told = Told()
        val bridge = PadBridge(told) { it() }
        bridge.pad("nonsense", 1)
        bridge.pad(null, 1)
        for (code in listOf(null, "", "Key A", "a".repeat(25), "é")) bridge.key(code, true)
        bridge.mouse(3, true)
        bridge.mouse(-1, true)
        bridge.preset("sega")
        assertEquals(emptyList<Any>(), told.log)
        bridge.key("ShiftLeft", true)
        bridge.mouse(2, false)
        bridge.preset("generic")
        bridge.close()
        assertEquals(listOf<Any>("ShiftLeft true", "mouse 2 false", "preset 3", "close"), told.log)
    }

    @Test
    fun leavingLetsGoOfWhatIsHeld() {
        val output = Output()
        val held = PadHeld(output)
        held.key("KeyW", true)
        held.key("KeyW", true)
        held.mouse(0, true)
        held.key("Space", true)
        held.key("Space", false)
        output.log.clear()
        held.releaseAll()
        held.releaseAll()
        assertEquals(listOf("KeyW false", "0 false"), output.log)
    }

    @Test
    fun genericMakesNoControllerExceptForARealOne() {
        assertEquals(1, virtualPad(1, false))
        assertEquals(2, virtualPad(2, true))
        assertNull(virtualPad(3, false))
        assertEquals(1, virtualPad(3, true))
    }
}
