package com.ghostdesk.android

import com.ghostdesk.android.nearby.InterfaceEntry
import com.ghostdesk.android.nearby.isNearbyAddress
import com.ghostdesk.android.nearby.localInterfaceSubnets
import java.net.InetAddress
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class NearbyDiscoverySubnetsTest {
    private fun entry(
        name: String,
        ip: String,
        prefix: Int = 24,
        up: Boolean = true,
        loopback: Boolean = false,
        pointToPoint: Boolean = false
    ) = InterfaceEntry(name, up, loopback, pointToPoint, InetAddress.getByName(ip), prefix)

    @Test
    fun acceptsHotspotAndLanSubnets() {
        val subnets = localInterfaceSubnets(
            listOf(
                entry("ap0", "192.168.43.1", 24),
                entry("wlan1", "192.168.43.1", 24),
                entry("wlan0", "192.168.1.10", 24)
            )
        )
        assertEquals(3, subnets.size)
        assertTrue(isNearbyAddress(InetAddress.getByName("192.168.43.25"), subnets))
        assertTrue(isNearbyAddress(InetAddress.getByName("192.168.1.42"), subnets))
        assertFalse(isNearbyAddress(InetAddress.getByName("100.64.0.5"), subnets))
    }

    @Test
    fun rejectsVpnCellularLoopbackP2pDownAndHostPrefixes() {
        val subnets = localInterfaceSubnets(
            listOf(
                entry("tun1", "10.0.0.2", 24),
                entry("tailscale0", "100.64.0.1", 10),
                entry("rmnet_data2", "192.168.2.5", 24),
                entry("wg0", "10.8.0.2", 24),
                entry("tap0", "192.168.50.1", 24),
                entry("ccmni0", "192.168.60.1", 24),
                entry("pdp0", "192.168.70.1", 24),
                entry("clat0", "192.168.80.1", 24),
                entry("v4-rmnet0", "192.168.90.1", 24),
                entry("dummy0", "192.168.99.1", 24),
                entry("lo", "127.0.0.1", 8, loopback = true),
                entry("wlan0", "192.168.1.10", 24, pointToPoint = true),
                entry("wlan0", "192.168.1.10", 24, up = false),
                entry("wlan0", "192.168.1.10", 32),
                entry("wlan0", "192.168.1.10", 0)
            )
        )
        assertTrue("Expected all rejected interfaces to yield empty list", subnets.isEmpty())
    }
}
