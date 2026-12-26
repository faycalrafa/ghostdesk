package com.ghostdesk.android

import android.content.pm.ServiceInfo
import com.ghostdesk.android.av.AV_GRANT_MS
import com.ghostdesk.android.av.AvCapture
import com.ghostdesk.android.av.AvDevices
import com.ghostdesk.android.av.AvLens
import com.ghostdesk.android.av.AvLine
import com.ghostdesk.android.av.AvMode
import com.ghostdesk.android.av.AvPlayer
import com.ghostdesk.android.av.AvService
import com.ghostdesk.android.av.AvShown
import com.ghostdesk.android.av.AvSize
import com.ghostdesk.android.av.avCanPlayThere
import com.ghostdesk.android.av.avNeedsConsent
import com.ghostdesk.android.av.avNv21
import com.ghostdesk.android.av.avSentence
import com.ghostdesk.android.av.avSize
import com.ghostdesk.android.av.avTypes
import com.ghostdesk.android.av.avUpright
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyPrompt
import com.ghostdesk.android.nearby.NearbyRelation
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyVerdict
import java.nio.ByteBuffer
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** As test_av.c: who is let in, what the owner must allow, and what a session holds. */
class AvTest {
    private class Line(override val id: String, override val incoming: Boolean = true) : AvLine {
        val packets = mutableListOf<Pair<Int, ByteArray>>()
        val messages = mutableListOf<String>()
        var why: String? = null
        override fun send(kind: Int, data: ByteArray) {
            packets.add(kind to data)
        }
        override fun send(message: JsonObject) {
            messages.add(message.toString())
        }
        override fun close(why: String) {
            this.why = this.why ?: why
        }
    }

    private class Devices : AvDevices {
        val missing = mutableSetOf<String>()
        var temperature = 300
        var muted = false
        var open = 0
        val heard = mutableListOf<Int>()
        var volume = 100
        var talk: ((ShortArray) -> Unit)? = null
        var picture: ((ByteArray, Int, Int) -> Unit)? = null
        var size: AvSize? = null
        var front = false
        var torch = false

        override fun has(what: String) = what !in missing
        override fun speaker(): AvPlayer {
            open++
            return object : AvPlayer {
                override fun hear(seq: Int, block: ShortArray) {
                    heard.add(seq)
                }
                override fun volume(level: Int) {
                    volume = level
                }
                override fun close() {
                    open--
                }
            }
        }
        override fun microphone(send: (ShortArray) -> Unit): AutoCloseable {
            open++
            talk = send
            return AutoCloseable { open-- }
        }
        override fun camera(
            size: AvSize, front: Boolean, torch: Boolean, send: (ByteArray, Int, Int) -> Unit, failed: () -> Unit
        ): AvLens {
            open++
            this.size = size
            picture = send
            return object : AvLens {
                override fun look(front: Boolean, torch: Boolean) {
                    this@Devices.front = front
                    this@Devices.torch = torch
                }
                override fun resize(size: AvSize) {
                    this@Devices.size = size
                }
                override fun close() {
                    open--
                }
            }
        }
        override fun temperature() = temperature
        override fun muteHere(on: Boolean) {
            muted = on
        }
    }

    private class Capture : AvCapture {
        var send: ((ShortArray) -> Unit)? = null
        var stopped = false
        override fun start(send: (ShortArray) -> Unit): Boolean {
            this.send = send
            return true
        }
        override fun stop() {
            stopped = true
        }
    }

    private val devices = Devices()
    private var now = 0L
    private var allowForeground = true
    private var tag: Any? = null
    private var paired = true
    private val av = AvService(
        { _, _, sent, _ -> tag = sent; null }, { paired }, { true }, devices, { allowForeground }, { now }
    )

    private val id = "a".repeat(32)

    private fun ask(mode: String, relation: NearbyRelation = NearbyRelation.OWN) = NearbyServiceAsk(
        id, "Desk", "", "desktop", "", relation, false, buildJsonObject { put("mode", mode) }
    )

    private fun message(text: String) = text.replace('\'', '"').toByteArray()

    @Test
    fun whoIsLetIn() {
        assertEquals(NearbyVerdict.TurnAway("unpaired"), av.judge(ask("speaker", NearbyRelation.STRANGER)))
        assertEquals(NearbyVerdict.TurnAway("invalid"), av.judge(ask("screen")))
        assertEquals(NearbyVerdict.LetIn(), av.judge(ask("speaker")))
        assertEquals(NearbyVerdict.AskOwner, av.judge(ask("speaker", NearbyRelation.FRIEND)))
        for (relation in listOf(NearbyRelation.OWN, NearbyRelation.FRIEND)) {
            assertEquals(NearbyVerdict.AskOwner, av.judge(ask("mic", relation)))
            assertEquals(NearbyVerdict.AskOwner, av.judge(ask("camera", relation)))
        }
        devices.missing.addAll(listOf("mic", "camera"))
        assertEquals(NearbyVerdict.TurnAway("unavailable"), av.judge(ask("mic")))
        assertEquals(NearbyVerdict.TurnAway("unavailable"), av.judge(ask("camera")))
    }

    @Test
    fun onlyTheConsentScreenAnswersMicrophoneAndCamera() {
        for (mode in listOf("mic", "camera", "speaker")) {
            val prompt = NearbyPrompt("p", "av", ask(mode))
            assertEquals(mode != "speaker", avNeedsConsent(prompt))
            assertFalse(avNeedsConsent(prompt.copy(service = "cast")))
        }
        // Allowed any other way, the channel gets nothing.
        val line = Line("1")
        av.opened(line, ask("mic"), null)
        assertEquals("permission", line.why)
        assertEquals(0, devices.open)
    }

    @Test
    fun aGrantIsGoodOnceAndNotForLong() {
        av.grant(id, "Desk", AvMode.MIC)
        assertEquals("Desk uses this microphone", avSentence(av.shown.value.single()))
        val camera = Line("1")
        av.opened(camera, ask("camera"), null)
        assertEquals("permission", camera.why) // allowed the microphone only
        val first = Line("2")
        av.opened(first, ask("mic"), null)
        assertNull(first.why)
        assertEquals(NearbyVerdict.TurnAway("full"), av.judge(ask("mic")))
        av.closed("2")
        assertEquals(0, devices.open)
        assertTrue(av.shown.value.isEmpty())
        val again = Line("3")
        av.opened(again, ask("mic"), null)
        assertEquals("permission", again.why) // asked each time

        av.grant(id, "Desk", AvMode.MIC)
        now += AV_GRANT_MS + 1
        val late = Line("4")
        av.opened(late, ask("mic"), null)
        assertEquals("permission", late.why)

        allowForeground = false // no notice, no microphone
        av.grant(id, "Desk", AvMode.MIC)
        assertTrue(av.shown.value.isEmpty())
    }

    @Test
    fun stopEndsEverythingAndGrantsToo() {
        av.grant(id, "Desk", AvMode.MIC)
        val line = Line("1")
        av.opened(line, ask("mic"), null)
        av.grant(id, "Desk", AvMode.CAMERA)
        av.stopAll()
        assertEquals("ended", line.why)
        assertEquals(0, devices.open)
        val camera = Line("2")
        av.opened(camera, ask("camera"), null)
        assertEquals("permission", camera.why)
    }

    @Test
    fun aDeviceNoLongerPairedGetsNothing() {
        paired = false
        val line = Line("1")
        av.opened(line, ask("speaker"), null)
        assertEquals("permission", line.why)
        assertEquals(0, devices.open)
    }

    @Test
    fun speakerAndMicrophone() {
        val line = Line("1")
        av.opened(line, ask("speaker"), null)
        val block = ByteArray(2 + 3840).also { it[1] = 7 }
        av.packet("1", 0x50, block)
        av.packet("1", 0x50, ByteArray(10))
        av.packet("1", 1, message("{'t':'volume','level':40}"))
        av.packet("1", 1, message("{'t':'volume','level':400}"))
        assertEquals(40, devices.volume)
        av.packet("1", 1, message("{'t':'mute','on':true}"))
        av.packet("1", 0x50, block)
        assertEquals(listOf(7), devices.heard)

        av.grant(id, "Desk", AvMode.MIC)
        val mic = Line("2")
        av.opened(mic, ask("mic"), null)
        val samples = ShortArray(960) { 258 }
        devices.talk!!(samples)
        devices.talk!!(samples)
        av.packet("2", 1, message("{'t':'mute','on':true}"))
        devices.talk!!(samples)
        assertEquals(2, mic.packets.size)
        assertArrayEquals(byteArrayOf(0, 1, 2, 1), mic.packets[1].second.copyOf(4))
        assertEquals(1922, mic.packets[1].second.size)
    }

    @Test
    fun cameraMessagesAndHeat() {
        av.grant(id, "Desk", AvMode.CAMERA)
        val line = Line("1")
        av.opened(line, ask("camera"), null)
        assertEquals(AvSize(1280, 720, 30), devices.size)
        av.packet("1", 1, message("{'t':'camera','facing':'front','torch':true}"))
        assertTrue(devices.front && devices.torch)
        devices.missing.addAll(listOf("front", "torch"))
        av.packet("1", 1, message("{'t':'camera','facing':'back','torch':true}"))
        assertFalse(devices.front || devices.torch)
        av.packet("1", 1, message("{'t':'camera','facing':'front','torch':false}"))
        assertFalse(devices.front)

        devices.picture!!(ByteArray(10), 1280, 720)
        devices.picture!!(ByteArray(262_144), 1280, 720)
        assertEquals(1, line.packets.size)
        assertTrue(line.messages.isEmpty())

        devices.temperature = 449
        av.tick()
        assertEquals(AvSize(1280, 720, 30), devices.size)
        devices.temperature = 450
        av.tick()
        assertEquals(AvSize(640, 480, 15), devices.size)
        assertEquals(listOf("""{"t":"size","width":640,"height":480,"fps":15}"""), line.messages)
        assertEquals("Desk uses this camera (too warm: smaller picture)", avSentence(av.shown.value.single()))
        devices.picture!!(ByteArray(10), 640, 360) // what the camera really has is told
        assertEquals("""{"t":"size","width":640,"height":360,"fps":15}""", line.messages.last())
    }

    @Test
    fun soundOfThisPhone() {
        assertFalse(avCanPlayThere(28))
        assertTrue(avCanPlayThere(29))
        val device = NearbyDevice(id, "Desk", "desktop", emptyList())
        val capture = Capture()
        assertNull(av.playThere(device, capture))
        av.setOnlyThere(true)
        assertFalse(devices.muted) // not before the other device accepted
        val line = Line("1", incoming = false)
        av.opened(line, ask("speaker"), tag)
        assertTrue(devices.muted)
        capture.send!!(ShortArray(1920))
        assertEquals(3842, line.packets.single().second.size)
        val second = Capture()
        assertTrue(av.playThere(device, second) != null)
        assertTrue(second.stopped)
        av.setVolume("1", 30)
        assertEquals("""{"t":"volume","level":30}""", line.messages.single())
        av.stop("1")
        assertTrue(capture.stopped && !devices.muted)
        assertEquals("ended", line.why)
        assertTrue(av.shown.value.isEmpty())
    }

    @Test
    fun sizesAndPictures() {
        fun args(width: Int, height: Int, fps: Int) =
            buildJsonObject { put("width", width); put("height", height); put("fps", fps) }
        assertEquals(AvSize(1280, 720, 30), avSize(JsonObject(emptyMap())))
        assertEquals(AvSize(640, 480, 15), avSize(args(640, 480, 15)))
        assertEquals(AvSize(1280, 720, 30), avSize(args(4000, 3000, 120)))
        // 4×2 pixels, lines padded to 6 bytes, U and V interleaved.
        val y = ByteBuffer.wrap(byteArrayOf(1, 2, 3, 4, 0, 0, 5, 6, 7, 8))
        val u = ByteBuffer.wrap(byteArrayOf(20, 0, 21))
        val v = ByteBuffer.wrap(byteArrayOf(30, 0, 31))
        assertArrayEquals(byteArrayOf(1, 2, 3, 4, 5, 6, 7, 8, 30, 20, 31, 21), avNv21(y, 6, u, v, 4, 2, 4, 2))
    }

    @Test
    fun onlyTheTypesInUse() {
        val speaker = AvShown(id, "Desk", AvMode.SPEAKER)
        val sound = AvShown(id, "Desk", AvMode.SPEAKER, out = true)
        val playback = ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK
        val projection = ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION
        assertEquals(playback or projection, avTypes(listOf(speaker, sound), false))
        assertEquals(playback, avTypes(listOf(speaker), false)) // the projection ended, the speaker still plays
        assertEquals(playback or projection, avTypes(listOf(speaker), true))
        assertEquals(0, avTypes(emptyList(), false))
    }

    @Test
    fun picturesAreTurnedInTheSameSize() {
        // 4×2: Y 1 to 8, then the pairs V30 U20 and V31 U21.
        val picture = byteArrayOf(1, 2, 3, 4, 5, 6, 7, 8, 30, 20, 31, 21)
        fun turned(degrees: Int) = avUpright(picture, 4, 2, degrees, ByteArray(picture.size))
        assertArrayEquals(picture, turned(0))
        assertArrayEquals(byteArrayOf(8, 7, 6, 5, 4, 3, 2, 1, 31, 21, 30, 20), turned(180))
        assertArrayEquals(byteArrayOf(5, 1, 16, 16, 7, 3, 16, 16, 30, 20, -128, -128), turned(90))
        assertArrayEquals(byteArrayOf(4, 8, 16, 16, 2, 6, 16, 16, 31, 21, -128, -128), turned(270))
        for (degrees in listOf(0, 90, 180, 270)) assertEquals(picture.size, turned(degrees).size)
    }
}
