package com.ghostdesk.android

import com.ghostdesk.android.nearby.LinkHotspot
import com.ghostdesk.android.nearby.LinkRadio
import com.ghostdesk.android.nearby.LinkService
import com.ghostdesk.android.nearby.LinkState
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.NearbyRelation
import com.ghostdesk.android.nearby.NearbyRoute
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NearbyVerdict
import com.ghostdesk.android.nearby.linkValid
import com.ghostdesk.android.nearby.nearbyConnect
import com.ghostdesk.android.nearby.receiveFiles
import java.net.InetAddress
import java.net.ServerSocket
import kotlin.concurrent.thread
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.add
import kotlinx.serialization.json.put
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

private class FakeRadio(
    override var canHost: Boolean = true, override var canJoin: Boolean = true,
    var hotspot: LinkHotspot? = LinkHotspot("AndroidShare_1", "password123"),
    var gateway: InetAddress? = InetAddress.getByName("127.0.0.1")
) : LinkRadio {
    @Volatile var joined = ""
    @Volatile var closed = 0
    override fun host() = hotspot
    override fun join(ssid: String, pass: String): InetAddress? {
        joined = ssid
        return gateway
    }
    override fun cancel() = Unit
    override fun close() {
        closed++
    }
}

private fun args(vararg can: String): JsonObject = buildJsonObject {
    put("op", "wifi")
    put("can", buildJsonArray { can.forEach { add(it) } })
}

private fun ask(type: String = "desktop", relation: NearbyRelation = NearbyRelation.OWN, args: JsonObject = args("host", "join")) =
    NearbyServiceAsk("a".repeat(32), "Peer", "", type, "", relation, false, args)

private fun await(what: () -> Boolean) {
    var waited = 0
    while (!what()) {
        assertTrue("timed out", waited++ < 1_000)
        Thread.sleep(10)
    }
}

class LinkTest {
    private val here = InetAddress.getByName("127.0.0.1")
    private val listener = ServerSocket(0, 50, here)
    private val hostId = testIdentity()
    private val askerId = testIdentity()
    private val guard = NearbyGuard()

    @After
    fun close() = listener.close()

    private fun service(radio: LinkRadio, setupMs: Long = 30_000, idleMs: Long = 60_000, busy: () -> Boolean = { false }) =
        LinkService(radio, { _, _, _, _ -> "no" }, { listener.localPort }, { _, _, _ -> here }, { busy() }, {},
            setupMs = setupMs, idleMs = idleMs)

    private fun role(radio: FakeRadio, asked: NearbyServiceAsk): String {
        val verdict = service(radio).judge(asked)
        return when (verdict) {
            is NearbyVerdict.LetIn -> (verdict.args["role"] as JsonPrimitive).content
            is NearbyVerdict.TurnAway -> verdict.reason
            NearbyVerdict.AskOwner -> "ask"
        }
    }

    @Test
    fun aComputerHostsBeforeAPhone() {
        assertEquals("join", role(FakeRadio(), ask("desktop")))
        assertEquals("host", role(FakeRadio(), ask("phone")))
        assertEquals("host", role(FakeRadio(), ask("desktop", args = args("join"))))
        assertEquals("radio", role(FakeRadio(canHost = false, canJoin = false), ask()))
        assertEquals("unpaired", role(FakeRadio(), ask(relation = NearbyRelation.STRANGER)))
        assertEquals("invalid", role(FakeRadio(), ask(args = buildJsonObject { put("op", "other") })))
    }

    @Test
    fun onlyPrintableNamesAndPasswords() {
        assertTrue(linkValid("GhostDesk-ab12", "0123456789abcdef"))
        assertFalse(linkValid("", "0123456789abcdef"))
        assertFalse(linkValid("x", "short"))
        assertFalse(linkValid("x\n", "0123456789abcdef"))
    }

    @Test
    fun withoutARadioOrAnAnswerNothingComesUp() {
        assertFalse(service(FakeRadio(canHost = false, canJoin = false)).ensureFast("b".repeat(32)))
        val refused = service(FakeRadio())
        assertFalse(refused.ensureFast("b".repeat(32)))
        assertEquals(LinkState.OFF, refused.status.value.state)
        assertEquals("radio", refused.status.value.why)
    }

    /** Two services over a loopback "Bluetooth" connection: this phone asks, the other joins what it opens. */
    private fun pair(asking: FakeRadio, asked: FakeRadio, askedSetup: Long = 30_000): Pair<LinkService, LinkService> {
        lateinit var mine: LinkService
        val theirs = service(asked, setupMs = askedSetup)
        val host = NearbyServices(
            { "Host" }, { "" }, { _, _, _ -> error("unused") },
            { id -> NearbyPaired(id, "Asker", "phone", 0) }, { false }, { true }, { true }
        )
        host.register(theirs)
        thread(isDaemon = true) {
            while (!listener.isClosed) {
                val socket = runCatching { listener.accept() }.getOrNull() ?: break
                thread(isDaemon = true) {
                    val visit = guard.enterBluetooth("AA:BB:CC:DD:EE:01") ?: return@thread
                    receiveFiles(socket, visit, hostId, { true }, MemoryStore(), Recorder(), services = host)
                }
            }
        }
        val asker = NearbyServices(
            { "Asker" }, { "" },
            { device, _, onRoute ->
                onRoute(NearbyRoute.bluetooth("AA:BB:CC:DD:EE:02", 0x0081))
                nearbyConnect(here, listener.localPort, device.id, askerId)
            },
            { id -> NearbyPaired(id, "Host", "phone", 0) }, { false }, { true }, { true }
        )
        val device = NearbyDevice(hostId.id, "Host", "phone", listOf(NearbyRoute.bluetooth("AA:BB:CC:DD:EE:02", 0x0081)))
        mine = LinkService(asking, { _, sent, ticket, failed ->
            asker.open(device, "link", sent, ticket = ticket) { channel, why -> if (channel == null) failed(why) }
        }, { listener.localPort }, { _, _, _ -> here }, { false }, {})
        asker.register(mine)
        return mine to theirs
    }

    @Test
    fun bothSidesComeUpAndGoDown() {
        val asking = FakeRadio()
        val asked = FakeRadio()
        val (mine, theirs) = pair(asking, asked)
        assertTrue(mine.ensureFast(hostId.id))
        await { theirs.status.value.state == LinkState.UP }
        assertTrue(mine.direct?.routes?.single()?.direct == true)
        // Between two phones the asked one hosts.
        assertEquals("AndroidShare_1", asking.joined)
        assertTrue(theirs.status.value.hosting)
        mine.cancel()
        await { theirs.status.value.state == LinkState.OFF && asked.closed > 0 && asking.closed > 0 }
    }

    @Test
    fun aNetworkThatCannotBeJoinedIsARadioFailure() {
        val (mine, theirs) = pair(FakeRadio(gateway = null), FakeRadio())
        assertFalse(mine.ensureFast(hostId.id))
        assertEquals("radio", mine.status.value.why)
        await { theirs.status.value.state == LinkState.OFF }
    }
}
