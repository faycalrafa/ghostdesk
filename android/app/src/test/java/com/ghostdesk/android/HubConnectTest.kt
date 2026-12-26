package com.ghostdesk.android

import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.nearby.NearbyAccess
import com.ghostdesk.android.nearby.NearbyAccessState
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.ui.hub.HubConnect
import com.ghostdesk.android.ui.hub.HubItem
import com.ghostdesk.android.ui.hub.HubPurpose
import com.ghostdesk.android.ui.hub.formatRemoteDesktopUrl
import com.ghostdesk.android.ui.hub.hubOwner
import java.net.InetAddress
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.MutableStateFlow
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class HubConnectTest {
    private val device = NearbyDevice("1".repeat(32), "PC", "desktop", InetAddress.getByName("192.168.1.2"), 7445)
    private val stranger = HubItem("d:1", "PC", device = device, user = "Karim")
    private val access = MutableStateFlow(emptyList<NearbyAccess>())
    private val aborted = mutableListOf<String>()
    private val messages = mutableListOf<String>()
    private var asked = 0
    private val fallbacks = mutableListOf<String>()
    private val scope = CoroutineScope(Dispatchers.Unconfined)
    private val connect = HubConnect(scope, access, { "a${++asked}" }, { aborted += it }, { messages += it }) { machine, ready ->
        fallbacks += machine.id
        ready(machine)
    }

    private fun end(id: String, state: NearbyAccessState, reason: String = "") {
        access.value = listOf(NearbyAccess(id, device, state, reason, "http://192.168.1.2:7442", "t0"))
    }

    @Test
    fun waitingThenLetInAsAStranger() {
        connect.start(stranger, HubPurpose.View)
        connect.start(stranger, HubPurpose.View)
        assertEquals("one request per card", 1, asked)
        assertEquals("d:1", connect.pending.value.single().key)
        assertEquals("Karim", hubOwner(stranger))
        end("a1", NearbyAccessState.GRANTED)
        val grant = connect.grant.value!!
        assertEquals(false, grant.trusted)
        assertEquals("never a saved computer", "", grant.machine.id)
        assertEquals("t0", grant.machine.token)
        assertEquals(emptyList<Any>(), connect.pending.value)
        connect.taken()
        assertNull(connect.grant.value)
        scope.cancel()
    }

    @Test
    fun cancelAndRefusal() {
        connect.start(stranger, HubPurpose.View)
        connect.cancel(stranger.key)
        assertEquals(listOf("a1"), aborted)
        assertEquals(emptyList<Any>(), connect.pending.value)
        end("a1", NearbyAccessState.GRANTED)
        assertNull("too late", connect.grant.value)
        connect.start(stranger.copy(own = true), HubPurpose.Paste)
        end("a2", NearbyAccessState.REFUSED, "declined")
        assertEquals(listOf("PC: The other computer refused."), messages)
        assertNull(connect.grant.value)
        scope.cancel()
    }

    @Test
    fun savedAddressAfterAComputerWasNotReached() {
        val machine = SavedMachine("m1", "PC", "http://192.168.1.2:7442", "saved")
        val own = stranger.copy(own = true, machine = machine)
        listOf("unreachable", "connection", "timeout", "unavailable").forEachIndexed { i, reason ->
            connect.start(own, HubPurpose.View)
            end("a${i + 1}", NearbyAccessState.REFUSED, reason)
            assertEquals("saved", connect.grant.value!!.machine.token)
            connect.taken()
        }
        assertEquals(List(4) { "m1" }, fallbacks)
        assertEquals(emptyList<String>(), messages)
        connect.start(own, HubPurpose.View)
        end("a5", NearbyAccessState.REFUSED, "declined")
        connect.start(own, HubPurpose.Paste)
        end("a6", NearbyAccessState.REFUSED, "timeout")
        assertEquals("no other fallback", 4, fallbacks.size)
        assertEquals(2, messages.size)
        assertNull(connect.grant.value)
        scope.cancel()
    }

    @Test
    fun copyUrlFormatGrantAndFallback() {
        assertEquals("http://192.168.1.2:7442/t/abc", formatRemoteDesktopUrl("http://192.168.1.2:7442", "abc"))
        assertEquals("http://192.168.1.2:7442/t/abc", formatRemoteDesktopUrl("http://192.168.1.2:7442/", " abc "))
        assertEquals("https://pc.tail.ts.net", formatRemoteDesktopUrl("https://pc.tail.ts.net/", ""))
        assertEquals("https://pc.tail.ts.net", formatRemoteDesktopUrl("https://pc.tail.ts.net", "   "))
        val machine = SavedMachine("m1", "PC", "http://192.168.1.2:7442", "saved")
        val own = stranger.copy(own = true, machine = machine)
        connect.start(own, HubPurpose.CopyUrl)
        end("a1", NearbyAccessState.GRANTED)
        val direct = connect.grant.value!!
        assertEquals(HubPurpose.CopyUrl, direct.purpose)
        assertEquals("t0", direct.machine.token)
        connect.taken()
        connect.start(own, HubPurpose.CopyUrl)
        end("a2", NearbyAccessState.REFUSED, "unreachable")
        val fb = connect.grant.value!!
        assertEquals(HubPurpose.CopyUrl, fb.purpose)
        assertEquals("saved", fb.machine.token)
        assertEquals(listOf("m1"), fallbacks)
        scope.cancel()
    }
}
