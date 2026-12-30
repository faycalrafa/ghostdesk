package com.ghostdesk.android.ui.hub

import java.net.InetAddress
import com.ghostdesk.android.nearby.CanAnswer
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyRoute
import com.ghostdesk.android.nearby.NearbyRouteKind
import com.ghostdesk.android.call.relayOf
import com.ghostdesk.android.master.RelayLimit
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class BlockedTest {
    private val lan = NearbyDevice("a".repeat(32), "Pixel", "phone", listOf(NearbyRoute(InetAddress.getByName("192.168.1.2"), 7445, NearbyRouteKind.LAN)))
    private val bt = NearbyDevice("b".repeat(32), "Pixel", "phone", listOf(NearbyRoute.bluetooth("AA:BB:CC:DD:EE:FF", 128)))

    @Test
    fun awayAndRelayReasons() {
        assertNull(blockedWhy(Feature.CHAT, "Pixel", false, null, null))
        assertTrue(blockedWhy(Feature.CONTROL, "Pixel", false, null, null)!!.contains("away"))
        assertTrue(blockedWhy(Feature.CONTROL, "Pixel", false, null, null, reach = Reach.NO_RELAY)!!.contains("no direct way"))
        assertTrue(blockedWhy(Feature.CONTROL, "Pixel", false, null, null, reach = Reach.MONTH, date = "Jan 1")!!.contains("Jan 1"))
    }

    @Test
    fun bluetoothOnlyBlocksHeavyFeatures() {
        assertTrue(blockedWhy(Feature.CALL, "Pixel", false, bt, null)!!.contains("Bluetooth"))
        assertTrue(blockedWhy(Feature.LIVE, "Pixel", false, bt, null)!!.contains("Bluetooth"))
        assertNull(blockedWhy(Feature.CHAT, "Pixel", false, bt, null))
        assertNull(blockedWhy(Feature.SEND, "Pixel", false, bt, null))
    }

    @Test
    fun accessibilityAndBusyReasons() {
        val noHands = CanAnswer(app = "3.6.0", control = false, picture = false, live = true, busy = false, atMs = 1L)
        assertTrue(blockedWhy(Feature.CONTROL, "Pixel", false, lan, noHands)!!.contains("Accessibility"))
        assertTrue(blockedWhy(Feature.REMOTE, "Pixel", false, lan, noHands)!!.contains("Accessibility"))
        assertTrue(blockedWhy(Feature.PICTURE, "Pixel", false, lan, noHands)!!.contains("Accessibility"))
        assertNull(blockedWhy(Feature.LIVE, "Pixel", false, lan, noHands))

        val busy = CanAnswer(app = "3.6.0", control = true, picture = true, live = true, busy = true, atMs = 1L)
        assertEquals("A screen of Pixel is shared already.", blockedWhy(Feature.LIVE, "Pixel", false, lan, busy))
    }

    @Test
    fun oldAnswerBlocksNothing() {
        val old = CanAnswer(control = false, picture = false, live = false, busy = true, atMs = 1L, old = true)
        assertNull(blockedWhy(Feature.CONTROL, "Pixel", false, lan, old))
        assertNull(blockedWhy(Feature.PICTURE, "Pixel", false, lan, old))
        assertNull(blockedWhy(Feature.LIVE, "Pixel", false, lan, old))
    }

    @Test
    fun howADeviceThatIsAwayStands() {
        assertEquals(Reach.NORMAL, standOf(false, RelayLimit("month", 1)).reach)
        assertEquals(Reach.NO_RELAY, standOf(true, RelayLimit()).reach)
        val month = standOf(true, RelayLimit("month", 1_800_000_000))
        assertEquals(Reach.MONTH, month.reach)
        assertTrue(month.date.contains("2027"))
    }

    @Test
    fun aSavedComputerThatIsNotNearbyCanStillBeOpened() {
        val actions = HubActions(onOpen = {}, onSendFiles = {}, onFolders = {})
        fun blocked(saved: Boolean) = deviceTiles(actions, true, "PC", null, null, saved = saved).filter { it.blocked != null }.map { it.title }
        assertEquals(listOf("Folders"), blocked(true))
        assertEquals(listOf("Control", "Send files", "Folders"), blocked(false))
    }

    @Test
    fun theRelayOfSoundAndPictures() {
        fun report(type: String) = mapOf(
            "t" to ("transport" to mapOf("selectedCandidatePairId" to "p")), "p" to ("candidate-pair" to mapOf("localCandidateId" to "l", "remoteCandidateId" to "r")),
            "l" to ("local-candidate" to mapOf("candidateType" to "host")), "r" to ("remote-candidate" to mapOf("candidateType" to type, "address" to "203.0.113.5", "port" to 3478))
        )
        assertEquals("", relayOf(report("srflx")))
        assertEquals("203.0.113.5:3478", relayOf(report("relay")))
        assertNull(relayOf(emptyMap()))
    }
}
