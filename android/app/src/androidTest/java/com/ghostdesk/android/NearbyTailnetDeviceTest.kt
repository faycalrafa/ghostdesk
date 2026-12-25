package com.ghostdesk.android

import android.util.Log
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import com.ghostdesk.android.nearby.NearbyEvents
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyHello
import com.ghostdesk.android.nearby.NearbyIdentity
import com.ghostdesk.android.nearby.isTailnetAddress
import com.ghostdesk.android.nearby.ownTailnetAddress
import com.ghostdesk.android.nearby.receiveFiles
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.util.concurrent.CopyOnWriteArrayList
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeNotNull
import org.junit.Test
import org.junit.runner.RunWith

/** Needs a device on Tailscale. */
@RunWith(AndroidJUnit4::class)
class NearbyTailnetDeviceTest {
    private val context = InstrumentationRegistry.getInstrumentation().targetContext

    @Test
    fun knowsItsOwnAddress() {
        val own = ownTailnetAddress(context)
        assumeNotNull(own)
        assertTrue("$own", isTailnetAddress(own))
    }

    /**
     * Answers a hello that arrives over Tailscale. Skipped unless started with `-e tailnetPort N`; then another device
     * must say a complete hello to that port within a minute.
     */
    @Test
    fun answersOverTailscale() {
        val port = InstrumentationRegistry.getArguments().getString("tailnetPort")?.toInt()
        assumeNotNull(port)
        val heard = CopyOnWriteArrayList<NearbyHello>()
        val events = object : NearbyEvents {
            override fun onHello(peerId: String, hello: NearbyHello) { heard += hello }
        }
        ServerSocket().use { listener ->
            listener.reuseAddress = true
            listener.soTimeout = 60_000
            listener.bind(InetSocketAddress(port!!))
            Log.i("NearbyTailnet", "listening on $port")
            val socket = listener.accept()
            Log.i("NearbyTailnet", "from ${socket.inetAddress} to ${socket.localAddress}")
            assertEquals(ownTailnetAddress(context), socket.localAddress)
            val visit = NearbyGuard({ ownTailnetAddress(context) }).enter(socket.inetAddress, socket.localAddress)
            assertNotNull("allowed", visit)
            receiveFiles(socket, visit!!, NearbyIdentity.load(), { true }, MemoryStore(), events, name = { "Test phone" })
        }
        assertEquals(1, heard.size)
    }
}
