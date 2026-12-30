package com.ghostdesk.android

import com.ghostdesk.android.nearby.NEARBY_OWN_USER_WARNING
import com.ghostdesk.android.ui.hub.hubStatus
import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyFriend
import com.ghostdesk.android.nearby.NearbyFriendAsk
import com.ghostdesk.android.nearby.PersonCard
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.NearbyRoute
import com.ghostdesk.android.nearby.NearbyRouteKind
import com.ghostdesk.android.ui.hub.Ask
import com.ghostdesk.android.ui.hub.HubActions
import com.ghostdesk.android.ui.hub.deviceTiles
import com.ghostdesk.android.ui.hub.HubItem
import com.ghostdesk.android.ui.hub.HubPerson
import com.ghostdesk.android.ui.hub.hubDevices
import com.ghostdesk.android.ui.hub.hubBadge
import com.ghostdesk.android.ui.hub.hubGroups
import com.ghostdesk.android.ui.hub.hubTailnetUrl
import com.ghostdesk.android.ui.hub.ownWays
import com.ghostdesk.android.ui.hub.personStatus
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
    fun theLiveTilesOfAPhoneAndAComputer() {
        val actions = HubActions({}, onLive = {}, onLiveControl = {})
        assertEquals(listOf("Control", "See live"), deviceTiles(actions, false).map { it.title })
        assertEquals(listOf("Control", "See live"), deviceTiles(actions, true).map { it.title })
        assertEquals(listOf("See live"), deviceTiles(HubActions({}, onLive = {}), false).map { it.title })
    }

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
                "My devices" to listOf("Laptop", "Borrowed", "Away"),
                "Nearby" to listOf("Stranger", "Zed's", "Ann's", "Also Ann's"), "Saved computers" to listOf("M9")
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

    private fun card(vararg devices: Int) = PersonCard("ab".repeat(33), "Nouh", 1, devices.map(::id), emptyList(), "")

    private fun people(groups: List<com.ghostdesk.android.ui.hub.HubGroup>) =
        groups.flatMap { group -> group.entries.filterIsInstance<HubPerson>().map { group.title to it } }

    @Test
    fun aFriendWithTwoDevicesIsOneRow() {
        val card = card(1, 2)
        val friend = NearbyFriend(id(1), "D1", "Nouh", "desktop", 0, remote = true, person = card.id, card = card)
        val groups = hubGroups(emptyList(), listOf(device(1), device(2)), emptyList(), "karim", listOf(friend))
        val (title, person) = people(groups).single()
        assertEquals("Friends", title)
        assertEquals("Nouh" to 2, person.name to person.items.size)
        assertEquals(card.id, person.key)
        assertTrue(person.friend && person.remote && person.online && !person.old)
        assertEquals(listOf("D1 · Nouh", "D2 · Nouh"), hubDevices(groups).single().second.map(HubItem::name))
        val away = people(hubGroups(emptyList(), emptyList(), emptyList(), "karim", listOf(friend.copy(card = null, person = "")))).single()
        assertTrue("an older app", away.second.old && !away.second.online && away.second.items.size == 1)
    }

    @Test
    fun requestsBothWays() {
        val long = "N".repeat(60)
        val got = NearbyFriendAsk(id(1), "D1", long, "desktop", 0)
        val sent = NearbyFriendAsk(id(2), "D2", "", "desktop", 0)
        val groups = hubGroups(
            emptyList(), listOf(device(2), device(3, user = "Lina")), emptyList(), "karim",
            asked = listOf(got), asks = listOf(sent)
        )
        assertEquals("whom this phone asked stands with the friends", listOf("Requests", "Friends", "Nearby"), groups.map { it.title })
        assertEquals("in the share dialog still nearby", listOf("Requests" to 1, "Nearby" to 2), hubDevices(groups).map { it.first to it.second.size })
        val (request, asked, other) = people(groups).map { it.second }
        assertEquals(Triple(long, Ask.GOT, false), Triple(request.name, request.asked, request.online))
        assertEquals("", request.code)
        assertEquals(Triple("D2", Ask.SENT, ""), Triple(asked.name, asked.asked, asked.code))
        assertEquals("Lina" to Ask.NONE, other.name to other.asked)
        assertTrue("a claimed username stands with the code", other.code.isNotEmpty())
    }

    @Test
    fun whomThisPhoneAskedStaysWhileOutOfReach() {
        val sent = NearbyFriendAsk(id(2), "D2", "Lina", "desktop", 0)
        val (title, person) = people(hubGroups(emptyList(), emptyList(), emptyList(), "karim", asks = listOf(sent))).single()
        assertEquals("Friends" to "Lina", title to person.name)
        assertEquals(Triple(Ask.SENT, false, 0), Triple(person.asked, person.online, person.items.size))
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
    fun aCardNamesItsWay() {
        val bluetooth = NearbyRoute.bluetooth("AA:BB:CC:DD:EE:FF", 129)
        val direct = NearbyRoute(InetAddress.getByName("192.168.49.1"), 7445, NearbyRouteKind.DIRECT)
        fun badge(vararg routes: NearbyRoute) = hubBadge(device(1, routes = routes))
        assertEquals("Bluetooth", badge(bluetooth))
        assertEquals("Direct Wi-Fi", badge(direct, bluetooth))
        assertEquals("Local network", badge(lan(1), bluetooth))
        assertEquals("Behind the router", badge(lan(1).copy(outer = true)))
        assertEquals("Local network", badge(lan(1).copy(outer = true), lan(2)))
        assertEquals("Tailscale", badge(far(1), bluetooth))
        assertEquals("Through Bee", badge(NearbyRoute.reach(id(2), "Bee")))
        assertEquals("Through a relay", badge(NearbyRoute.reach(wan = true, relay = "relay")))
        assertEquals("Through a relay (port 443)", badge(NearbyRoute.reach(wan = true, relay = "relay443")))
        assertEquals("Internet", badge(NearbyRoute.reach(wan = true)))
        assertEquals("Behind the router", badge(NearbyRoute.reach()))
        assertEquals(null, hubBadge(null))
    }

    @Test
    fun aFriendSaysTheBestWayOfTheirDevices() {
        val card = card(1, 2)
        val friend = NearbyFriend(id(1), "D1", "Nouh", "desktop", 0, remote = false, person = card.id, card = card)
        fun person(vararg devices: NearbyDevice) =
            people(hubGroups(emptyList(), devices.toList(), emptyList(), "karim", listOf(friend))).single().second
        val bluetooth = device(1, routes = arrayOf(NearbyRoute.bluetooth("AA:BB:CC:DD:EE:FF", 129)))
        val tailscale = person(bluetooth, device(2, routes = arrayOf(far(2))))
        assertEquals("Tailscale", tailscale.way)
        assertEquals("Online · Tailscale", personStatus(tailscale, false))
        val through = person(device(2, routes = arrayOf(NearbyRoute.reach(id(3), "Bee"))))
        assertEquals("Bee" to "Through Bee", through.through to through.way)
        assertEquals("Through a relay", person(
            device(1, routes = arrayOf(NearbyRoute.reach(id(3), "Bee"))),
            device(2, routes = arrayOf(NearbyRoute.reach(wan = true, relay = "relay")))
        ).way)
        assertEquals("Internet", person(
            device(1, routes = arrayOf(NearbyRoute.reach(wan = true, relay = "relay443"))),
            device(2, routes = arrayOf(NearbyRoute.reach(wan = true)))
        ).way)
        assertEquals("Through a relay", person(
            device(1, routes = arrayOf(NearbyRoute.reach(wan = true, relay = "relay443"))),
            device(2, routes = arrayOf(NearbyRoute.reach(wan = true, relay = "relay")))
        ).way)
        assertEquals("", person().way)
        assertEquals("Offline", personStatus(person(), false))
    }

    @Test
    fun ownWaysNameWhatIsOn() {
        assertEquals("Local network · Tailscale · Internet", ownWays(listOf("192.168.1.5", "100.64.0.1"), "100.64.0.1", true))
        assertEquals("Tailscale", ownWays(listOf("100.64.0.1"), "100.64.0.1", false))
        assertEquals("", ownWays(emptyList(), null, false))
    }
}
