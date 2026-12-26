package com.ghostdesk.android

import com.ghostdesk.android.data.MachineAddress
import com.ghostdesk.android.data.MachineStatus
import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.data.isLanAddress
import com.ghostdesk.android.data.pickAddress
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.delay
import kotlinx.coroutines.test.currentTime
import kotlinx.coroutines.test.runTest
import kotlinx.coroutines.withContext
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

@OptIn(ExperimentalCoroutinesApi::class)
class MachineRouteTest {
    private val lan = MachineAddress("http://192.168.1.2:7442", "lan")
    private val tail = MachineAddress("http://100.101.1.2:7442", "tail")
    private val id = "1".repeat(32)
    private val machine = SavedMachine("m", "PC", tail.url, tail.token, deviceId = id, addresses = listOf(lan))

    private fun online(deviceId: String = id) = MachineStatus.Online("PC", "linux", "desktop", 0, 1, deviceId)
    private val dead = MachineStatus.Offline("dead")

    /** Each address answers after its time, with its status. */
    private fun answers(lanMs: Long, lanSays: MachineStatus, tailMs: Long, tailSays: MachineStatus = online()):
        suspend (MachineAddress) -> MachineStatus = {
        assertEquals("each with its own token", if (it.url == lan.url) "lan" else "tail", it.token)
        delay(if (it.url == lan.url) lanMs else tailMs)
        if (it.url == lan.url) lanSays else tailSays
    }

    @Test
    fun localAddresses() {
        listOf("10.0.0.1", "172.16.0.1", "172.31.255.1", "192.168.1.2", "169.254.3.4").forEach {
            assertTrue(it, isLanAddress("http://$it:7442"))
        }
        listOf("100.64.0.1", "172.32.0.1", "8.8.8.8", "pc.local", "10.example.com", "[fe80::1]").forEach {
            assertFalse(it, isLanAddress("http://$it:7442"))
        }
    }

    @Test
    fun theLocalAnswerWinsOverAFasterOne() = runTest {
        assertEquals(lan, pickAddress(machine, answers(300, online(), 50)))
        assertEquals(300, currentTime)
    }

    @Test
    fun theOtherAnswerWinsOnceTheLocalOneFailed() = runTest {
        assertEquals(tail, pickAddress(machine, answers(700, dead, 50)))
        assertEquals(700, currentTime)
    }

    @Test
    fun theLocalAddressHasOnlyItsHeadStart() = runTest {
        // A blocked connection does not stop when cancelled, and must not be waited for.
        val probe: suspend (MachineAddress) -> MachineStatus = {
            if (it.url == lan.url) withContext(NonCancellable) { delay(3500) } else delay(50)
            if (it.url == lan.url) dead else online()
        }
        assertEquals(tail, pickAddress(machine, probe))
        assertEquals(1200, currentTime)
    }

    @Test
    fun anotherComputerDoesNotCount() = runTest {
        assertEquals(tail, pickAddress(machine, answers(10, online("2".repeat(32)), 50)))
        assertEquals(lan, pickAddress(machine, answers(10, online(""), 50)))
    }

    @Test
    fun nobodyOrOnlyOneAddress() = runTest {
        assertNull(pickAddress(machine, answers(10, dead, 20, MachineStatus.AuthRequired(1))))
        val single = machine.copy(addresses = emptyList())
        assertEquals(tail, pickAddress(single, { error("not asked") }))
    }
}
