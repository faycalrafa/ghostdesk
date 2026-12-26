package com.ghostdesk.android

import com.ghostdesk.android.nearby.NEARBY_OWN_USER_WARNING
import com.ghostdesk.android.ui.hub.hubStatus
import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.NearbyRoute
import com.ghostdesk.android.nearby.NearbyRouteKind
import com.ghostdesk.android.ui.hub.HubItem
import com.ghostdesk.android.ui.hub.hubBadge
import com.ghostdesk.android.ui.hub.hubGroups
import com.ghostdesk.android.ui.hub.hubTailnetUrl
import com.ghostdesk.android.ui.share.ShareTarget
import com.ghostdesk.android.ui.share.shareTarget
import java.net.InetAddress
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class HubDevicesTest {
    private fun id(n: Int) = "$n".repeat(32)
    private fun lan(n: Int) = NearbyRoute(InetAddress.getByName("192.168.1.$n"), 7445)
    private fun far(n: Int, host: String = "") = NearbyRoute(InetAddress.getByName("100.64.0.$n"), 7445, tailnet = true, host = host)
    private fun device(n: Int, name: String = "D$n", type: String = "desktop", user: String = "", vararg routes: NearbyRoute) =
        NearbyDevice(id(n), name, type, routes.toList().ifEmpty { listOf(lan(n)) }, user = user)
    private fun paired(n: Int, name: String = "D$n", type: String = "desktop") = NearbyPaired(id(n), name, type, 0, "karim")
    private fun machine(n: Int, url: String = "http://192.168.1.$n:7442", deviceId: String = "") =
        SavedMachine("m$n", "M$n", url, deviceId = deviceId)

    private fun items(groups: List<com.ghostdesk.android.ui.hub.HubGroup>) = groups.flatMap { it.items }
    private fun shape(machines: List<SavedMachine>, devices: List<NearbyDevice>, paired: List<NearbyPaired> = emptyList()) =
        hubGroups(machines, devices, paired, "Karim").map { group -> group.title to group.items.map(HubItem::name) }

    @Test
    fun everyCombinationGivesEachThingOnce() {
        for (mask in 0 until 64) {
            fun has(bit: Int) = mask and (1 shl bit) != 0
            val isSaved = has(0)
            val isNearby = has(1)
            val isPaired = has(2)
            val tailscale = has(3)
            val linked = has(4)
            val twice = has(5)
            val url = if (tailscale) "http://100.64.0.1:7442" else "http://192.168.1.1:7442"
            val first = if (isSaved) listOf(machine(1, url, if (linked) id(1) else "")) else emptyList()
            val machines = first + if (twice) listOf(machine(2, url, if (linked) id(1) else "")) else emptyList()
            val devices = if (isNearby) listOf(device(1, routes = arrayOf(if (tailscale) far(1) else lan(1)))) else emptyList()
            val all = items(hubGroups(machines, devices, if (isPaired) listOf(paired(1)) else emptyList(), "karim"))
            val note = "mask $mask"
            assertEquals(note, machines.map { it.id }.sorted(), all.mapNotNull { it.machine?.id }.sorted())
            assertEquals(note, if (isNearby || isPaired) 1 else 0, all.count { it.key == "d:${id(1)}" })
            assertEquals(note, all.size, all.map { it.key }.toSet().size)
            assertEquals(note, isPaired, all.any { it.own })
            // Joined by the stored link, or else by the address while it is nearby.
            val joined = machines.isNotEmpty() && (linked && (isNearby || isPaired) || !linked && isNearby)
            assertEquals(note, joined, all.any { it.device != null && it.machine != null || it.own && it.machine != null })
        }
    }

    @Test
    fun aStoredLinkWinsOverAnAddress() {
        val machines = listOf(machine(1, deviceId = id(2)))
        val all = items(hubGroups(machines, listOf(device(1), device(2)), emptyList(), null))
        assertEquals("m1", all.single { it.key == "d:${id(2)}" }.machine?.id)
        assertEquals(null, all.single { it.key == "d:${id(1)}" }.machine)
    }

    @Test
    fun aPhoneIsNeverASavedComputer() {
        val all = items(hubGroups(listOf(machine(1)), listOf(device(1, type = "phone")), emptyList(), null))
        assertEquals(listOf(null, "m1"), all.map { it.machine?.id })
    }

    @Test
    fun orderAndNames() {
        val groups = shape(
            listOf(machine(9, "https://pc.example.ts.net")),
            listOf(
                device(1, "Stranger"), device(2, "Zed's", user = "zoe"), device(3, "Ann's", user = "Ann"),
                device(4, "Renamed", user = "karim"), device(5, "Borrowed", user = "KARIM"), device(6, "Also Ann's", user = "ann")
            ),
            listOf(paired(4, "Laptop"), paired(7, "Away"))
        )
        assertEquals(
            listOf(
                "My devices" to listOf("Laptop", "Borrowed", "Away"), "Ann" to listOf("Ann's", "Also Ann's"),
                "zoe" to listOf("Zed's"), "Other devices" to listOf("Stranger"), "Saved computers" to listOf("M9")
            ), groups
        )
        val borrowed = items(hubGroups(emptyList(), listOf(device(5, user = "KARIM")), emptyList(), "karim")).single()
        assertEquals("a username is no trust", false, borrowed.own)
        assertTrue("and is marked", borrowed.lookalike)
        assertEquals(NEARBY_OWN_USER_WARNING, hubStatus(borrowed, null, false))
        val mine = items(hubGroups(emptyList(), listOf(device(5, user = "karim")), listOf(paired(5)), "karim")).single()
        assertEquals("an own device is not", false, mine.lookalike)
        assertEquals(emptyList<Any>(), shape(emptyList(), emptyList()))
    }

    @Test
    fun theTailscaleAddressOfADevice() {
        assertEquals("", hubTailnetUrl(device(1)))
        assertEquals("http://100.64.0.1", hubTailnetUrl(device(1, routes = arrayOf(lan(1), far(1)))))
        assertEquals("http://pc.tail1.ts.net", hubTailnetUrl(device(1, routes = arrayOf(far(1, "pc.tail1.ts.net")))))
    }

    @Test
    fun whereASharedThingGoes() {
        val joined = items(hubGroups(listOf(machine(1)), listOf(device(1)), emptyList(), null)).single()
        assertTrue("files by nearby sharing", shareTarget(joined, true) is ShareTarget.Nearby)
        assertTrue("text to a saved computer", shareTarget(joined, false) is ShareTarget.Computer)
        val away = items(hubGroups(listOf(machine(1, deviceId = id(1))), emptyList(), listOf(paired(1)), "karim")).single()
        assertTrue("files by upload", shareTarget(away, true) is ShareTarget.Computer)
        val own = items(hubGroups(emptyList(), listOf(device(1)), listOf(paired(1)), "karim")).single()
        assertTrue(shareTarget(own, false) is ShareTarget.Nearby)
        val stranger = items(hubGroups(emptyList(), listOf(device(1)), emptyList(), null)).single()
        assertEquals(null, shareTarget(stranger, false))
        val gone = items(hubGroups(emptyList(), emptyList(), listOf(paired(1)), "karim")).single()
        assertEquals(null, shareTarget(gone, true))
    }

    @Test
    fun aCardNamesOnlyTheWaysThatAreNotTheNetwork() {
        val bluetooth = NearbyRoute.bluetooth("AA:BB:CC:DD:EE:FF", 129)
        val direct = NearbyRoute(InetAddress.getByName("192.168.49.1"), 7445, NearbyRouteKind.DIRECT)
        assertEquals("Bluetooth", hubBadge(device(1, routes = arrayOf(bluetooth))))
        assertEquals("Direct Wi-Fi", hubBadge(device(1, routes = arrayOf(direct, bluetooth))))
        assertEquals(null, hubBadge(device(1, routes = arrayOf(lan(1), bluetooth))))
        assertEquals(null, hubBadge(null))
    }
}
