package com.ghostdesk.android

import com.ghostdesk.android.data.AppSettings
import com.ghostdesk.android.data.NearbyWho
import com.ghostdesk.android.data.parseSettings
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyFile
import com.ghostdesk.android.nearby.NearbyNeeds
import com.ghostdesk.android.nearby.NearbyPairState
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.NearbyPairing
import com.ghostdesk.android.nearby.NearbyState
import com.ghostdesk.android.nearby.NearbySubnet
import com.ghostdesk.android.nearby.NearbyTransfer
import com.ghostdesk.android.nearby.announcedDevice
import com.ghostdesk.android.nearby.mergedDevices
import com.ghostdesk.android.nearby.nearbyFileLines
import com.ghostdesk.android.nearby.nearbyOutcome
import com.ghostdesk.android.nearby.nearbyPerson
import com.ghostdesk.android.nearby.nearbyRequestBody
import com.ghostdesk.android.nearby.nearbyRequestSummary
import com.ghostdesk.android.nearby.nearbySavedName
import com.ghostdesk.android.nearby.nearbySize
import com.ghostdesk.android.nearby.sentName
import java.net.InetAddress
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class NearbyHubTest {
    private val id = "0123456789abcdef".repeat(2)
    private val home = InetAddress.getByName("192.168.1.20")
    private val subnets = listOf(NearbySubnet(InetAddress.getByName("192.168.1.2"), 24))

    @Test
    fun savedNames() {
        for ((name, saved) in mapOf(
            "photo 1.jpg" to "photo 1.jpg", "../../etc/passwd" to "passwd", "C:\\x\\a.txt" to "a.txt",
            "a:b*c?d\"e<f>g|h" to "a_b_c_d_e_f_g_h", "a\nb\u0000\u0085" to "a_b__", "evil\u202Egpj.exe" to "evilgpj.exe",
            "" to "file", "." to "file", ".." to "file", "...." to "file", "folder/" to "file", "  " to "file", ".env" to ".env"
        )) assertEquals(name, saved, nearbySavedName(name))
    }

    @Test
    fun sentNamesFitAndKeepTheirEnding() {
        assertEquals("a.jpg", sentName("a.jpg"))
        assertEquals("file", sentName(""))
        val long = sentName("é".repeat(200) + ".jpeg")
        assertEquals("é".repeat(125) + ".jpeg", long)
        assertEquals(255, sentName("x." + "y".repeat(400)).length)
    }

    private fun txt(vararg changes: Pair<String, String?>): Map<String, ByteArray?> =
        (mapOf("v" to "1", "id" to id, "name" to "Zoé", "type" to "desktop") + changes).mapValues { it.value?.toByteArray() }

    private fun device(txt: Map<String, ByteArray?>, address: InetAddress = home, port: Int = 7445) =
        announcedDevice(txt, listOf(address), port, "f".repeat(32), subnets)

    @Test
    fun announcements() {
        assertEquals(NearbyDevice(id, "Zoé", "desktop", home, 7445), device(txt()))
        assertEquals("0123-4567-89AB-CDEF", device(txt())!!.code)
        assertEquals("phone", device(txt("type" to "phone"))!!.type)
        assertEquals("desktop", device(txt("type" to "tv"))!!.type)
        assertEquals("a_b", device(txt("name" to "a\nb"))!!.name)
        assertEquals(id, device(txt("id" to id.uppercase()))!!.id)
        for (bad in listOf(
            txt("v" to "2"), txt("v" to null), txt("id" to null), txt("id" to "f".repeat(32)), txt("id" to id.take(16)),
            txt("id" to "z".repeat(32)), txt("name" to null), txt("name" to ""), txt("name" to "n".repeat(64)), emptyMap(),
            txt() + ("name" to byteArrayOf(0xC3.toByte()))
        )) assertNull(device(bad))
        assertNull(device(txt(), port = 0))
        assertNull("public", device(txt(), InetAddress.getByName("8.8.8.8")))
        assertNull("this phone", device(txt(), InetAddress.getByName("127.0.0.1")))
        assertNull(announcedDevice(txt(), emptyList(), 7445, "", subnets))
        val both = listOf(InetAddress.getByName("fe80::1"), home)
        assertEquals("the first usable address", home, announcedDevice(txt(), both, 7445, "", subnets)!!.address)
    }

    @Test
    fun startAndStopConditions() {
        val background = AppSettings(receiveInBackground = true)
        val foregroundOnly = AppSettings(receiveInBackground = false)
        fun check(needs: NearbyNeeds, run: Boolean, visible: Boolean, browse: Boolean, startService: Boolean) {
            assertEquals("$needs run", run, needs.run)
            assertEquals("$needs visible", visible, needs.visible)
            assertEquals("$needs browse", browse, needs.browse)
            assertEquals("$needs startService", startService, needs.startService)
        }
        check(NearbyNeeds(settings = foregroundOnly), run = false, visible = false, browse = false, startService = false)
        check(NearbyNeeds(settings = background), run = false, visible = false, browse = false, startService = false)
        check(NearbyNeeds(activities = 1, settings = foregroundOnly), run = true, visible = true, browse = true, startService = false)
        check(NearbyNeeds(activities = 2, settings = background), run = true, visible = true, browse = true, startService = true)
        check(NearbyNeeds(activities = 1, settings = foregroundOnly, busy = true), run = true, visible = true, browse = true, startService = true)
        check(NearbyNeeds(1, service = true, settings = foregroundOnly, busy = true), run = true, visible = true, browse = true, startService = false)
        check(NearbyNeeds(service = true, settings = background), run = true, visible = true, browse = true, startService = false)
        // Only finishing a transfer after the app was left.
        check(NearbyNeeds(service = true, settings = foregroundOnly, busy = true), run = true, visible = false, browse = false, startService = false)
        val hidden = background.copy(who = NearbyWho.NOBODY)
        check(NearbyNeeds(1, true, settings = hidden), run = true, visible = false, browse = true, startService = false)
    }

    @Test
    fun aPairingEndsWithTheScreenUnlessTheHubStillRuns() {
        val background = AppSettings(receiveInBackground = true)
        val foregroundOnly = AppSettings(receiveInBackground = false)
        val own = NearbyPairing("1", id, "Zoé", "desktop", false, NearbyPairState.CONNECTING)
        val theirs = own.copy(incoming = true)
        fun allowed(needs: NearbyNeeds) = needs.allows(own) to needs.allows(theirs)
        assertEquals(true to true, allowed(NearbyNeeds(1)))
        assertEquals(true to false, allowed(NearbyNeeds(service = true, settings = foregroundOnly, busy = true)))
        assertEquals(true to true, allowed(NearbyNeeds(service = true, settings = background)))
        assertEquals("hidden", true to false, allowed(NearbyNeeds(1, settings = AppSettings(who = NearbyWho.NOBODY))))
        assertTrue("stays online without account", NearbyNeeds(service = true, settings = background).browse)
        assertTrue("to pair by itself", NearbyNeeds(service = true, settings = background, account = true).browse)
        assertFalse(NearbyNeeds(service = true, settings = foregroundOnly, busy = true, account = true).browse)
    }

    @Test
    fun oldSettingsKeepTheirMeaning() {
        assertEquals(NearbyWho.EVERYONE, parseSettings("{}").who)
        assertEquals(NearbyWho.EVERYONE, parseSettings("""{"nearbyVisible":true}""").who)
        assertEquals(AppSettings(who = NearbyWho.NOBODY, receiveInBackground = true), parseSettings("""{"nearbyVisible":false,"receiveInBackground":true}"""))
        assertEquals("the new one wins", NearbyWho.PAIRED, parseSettings("""{"nearbyVisible":false,"who":"paired"}""").who)
        for (damaged in listOf("", "damaged", "[]", """{"who":"other"}""")) assertEquals(NearbyWho.NOBODY, parseSettings(damaged).who)
    }

    @Test
    fun pairedDevicesComeFirstUnderTheirStoredName() {
        val near = listOf(NearbyDevice("a", "Alma", "phone", home, 1), NearbyDevice("z", "GhostDesk", "phone", home, 2))
        val merged = mergedDevices(near, emptyList(), listOf(NearbyPaired("z", "Zoé", "phone", 1), NearbyPaired("absent", "X", "phone", 1)))
        assertEquals(listOf("Zoé" to true, "Alma" to false), merged.map { it.name to it.paired })
    }

    @Test
    fun requestTextsNameThePerson() {
        assertEquals("Karim · Pixel 8", nearbyPerson("Karim", "Pixel 8"))
        assertEquals("Pixel 8", nearbyPerson("", "Pixel 8"))
        assertEquals("Ka rim · a   b", nearbyPerson("Ka·rim", "a · b"))
        val files = listOf(NearbyFile("holiday.zip", 24_000_000), NearbyFile("b", 100_000), NearbyFile("c", 0))
        val asked = NearbyTransfer("1", true, id, "Pixel 8", files, peerUser = "Karim")
        assertEquals("Karim · Pixel 8 wants to send 3 files", nearbyRequestSummary(asked))
        assertEquals(listOf("holiday.zip and 2 more · 24.1 MB", "Device code 0123-4567-89AB-CDEF"), nearbyRequestBody(asked))
        assertEquals(
            "Uses your username, but is not one of your devices.", nearbyRequestBody(asked.copy(claimsOwnUser = true)).last()
        )
        assertEquals("Pixel 8 wants to send 1 file", nearbyRequestSummary(asked.copy(peerUser = "", files = files.take(1))))
    }

    @Test
    fun onlyAcceptedOrOwnTransfersKeepTheAppAlive() {
        val asked = NearbyTransfer("1", true, id, "Zoé", listOf(NearbyFile("a", 2), NearbyFile("b", 3)))
        assertEquals(5, asked.total)
        assertFalse(asked.running)
        assertTrue(asked.copy(state = NearbyState.ACTIVE).running)
        assertTrue(asked.copy(incoming = false).running)
        assertFalse(asked.copy(incoming = false, state = NearbyState.FAILED).running)
    }

    @Test
    fun texts() {
        assertEquals(
            listOf("0 bytes", "1 byte", "999 bytes", "1.0 KB", "1.5 MB", "1.0 MB"),
            listOf(0L, 1, 999, 1000, 1_500_000, 999_950).map(::nearbySize)
        )
        assertEquals(listOf("a", "a", "a", "a", "a", "and 2 more"), nearbyFileLines(List(7) { NearbyFile("a", 1) }))
        assertEquals(5, nearbyFileLines(List(5) { NearbyFile("a", 1) }).size)
        assertEquals("Refused.", nearbyOutcome(false, NearbyState.REFUSED, ""))
        assertEquals("The transfer failed.", nearbyOutcome(true, NearbyState.FAILED, "new"))
        assertEquals("Saved in Downloads.", nearbyOutcome(true, NearbyState.DONE, ""))
    }
}
