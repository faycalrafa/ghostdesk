package com.ghostdesk.android

import com.ghostdesk.android.nearby.NearbyAccess
import com.ghostdesk.android.nearby.NearbyAccessState
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyException
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyRoute
import com.ghostdesk.android.nearby.NearbyRouteKind
import com.ghostdesk.android.nearby.NearbyTicket
import com.ghostdesk.android.nearby.NearbyWaits
import com.ghostdesk.android.nearby.mergedDevices
import com.ghostdesk.android.nearby.reach
import com.ghostdesk.android.nearby.requestAccess
import java.net.InetAddress
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test

class NearbyRoutesTest {
    private fun ip(text: String) = InetAddress.getByName(text)
    private val minMs = 60_000L

    @Test
    fun routeKindsFollowB6PriorityOrder() {
        assertEquals(
            listOf(
                NearbyRouteKind.LAN, NearbyRouteKind.DIRECT, NearbyRouteKind.TAILNET, NearbyRouteKind.REACH,
                NearbyRouteKind.BLUETOOTH
            ),
            NearbyRouteKind.entries
        )

        val lan = NearbyRoute(ip("192.168.1.10"), 7445)
        val direct = NearbyRoute(ip("192.168.49.2"), 7445, kind = NearbyRouteKind.DIRECT)
        val tailnet = NearbyRoute(ip("100.64.0.9"), 7445, tailnet = true)
        val bt = NearbyRoute.bluetooth("AA:BB:CC:DD:EE:FF", 0x0081)

        assertTrue(direct.direct && !direct.tailnet && !direct.bluetooth)
        assertTrue(tailnet.tailnet && !tailnet.direct && !tailnet.bluetooth)
        assertTrue(bt.bluetooth && !bt.tailnet && !bt.direct)

        val merged = mergedDevices(
            network = listOf(NearbyDevice("p1", "announced", "desktop", listOf(lan))),
            tailnet = listOf(NearbyDevice("p1", "verified", "desktop", listOf(tailnet))),
            direct = listOf(NearbyDevice("p1", "direct-name", "desktop", listOf(direct))),
            bluetooth = listOf(NearbyDevice("p1", "bt-name", "desktop", listOf(bt)))
        )
        assertEquals(1, merged.size)
        assertEquals(listOf(lan, direct, tailnet, bt), merged[0].routes)
        assertEquals("verified", merged[0].name)
    }

    @Test
    fun btGuardKeyIsolationAndGlobalStrikeBucket() {
        val guard = NearbyGuard()
        val ipAddr = ip("127.0.0.1")

        guard.enter(ipAddr).use { ipVisit ->
            guard.enterBluetooth("aa:bb:cc:dd:ee:01").use { btVisit ->
                assertNotNull(ipVisit)
                assertNotNull(btVisit)
                assertNull(btVisit!!.address)
                assertTrue(btVisit.bluetooth)
                assertEquals(ipAddr, ipVisit!!.address)
                assertFalse(ipVisit.bluetooth)
            }
        }

        // Global bucket: 9 strikes across rotated BLE addresses do not block.
        for (i in 0 until 9) {
            val addr = "02:00:00:00:00:%02X".format(i)
            guard.strikeBluetooth(addr, i * 1_000L)
            assertFalse(guard.bluetoothBlocked(i * 1_000L))
            assertFalse(guard.blockedBluetooth(addr, i * 1_000L))
        }
        // 10th strike within 10 min blocks all unpaired BT peers for 10 min.
        guard.strikeBluetooth("02:00:00:00:00:09", 9_000L)
        assertTrue(guard.bluetoothBlocked(9_000L))
        assertTrue(guard.blockedBluetooth("02:99:88:77:66:55", 9_000L + 10 * minMs - 1))
        // IP peer is unaffected by BT global block.
        assertFalse(guard.blocked(ipAddr, 9_000L))
        // Block expires after 10 min.
        assertFalse(guard.bluetoothBlocked(9_000L + 10 * minMs))
        assertFalse(guard.blockedBluetooth("02:99:88:77:66:55", 9_000L + 10 * minMs))
    }

    @Test
    fun btScreenAccessRefusedWithUnavailable() {
        val btOnly = NearbyDevice("0123456789abcdef".repeat(2), "BT-PC", "desktop", listOf(NearbyRoute.bluetooth("AA:BB:CC:DD:EE:FF", 0x0081)))
        val access = NearbyAccess("req-1", btOnly)
        val result = requestAccess(access, { null }, testIdentity(), "Phone", "", NearbyTicket(), waits = NearbyWaits())
        assertEquals(NearbyAccessState.REFUSED, result.state)
        assertEquals("unavailable", result.reason)
    }

    @Test
    fun reachOnBluetoothOnlyThrowsUnreachableWithoutTcp() {
        val btOnly = NearbyDevice("0123456789abcdef".repeat(2), "BT-PC", "desktop", listOf(NearbyRoute.bluetooth("AA:BB:CC:DD:EE:FF", 0x0081)))
        val err = assertThrows(NearbyException::class.java) {
            reach(btOnly, { null }, testIdentity(), NearbyTicket(), { 0L }, NearbyWaits())
        }
        assertEquals("unreachable", err.reason)
    }
}
