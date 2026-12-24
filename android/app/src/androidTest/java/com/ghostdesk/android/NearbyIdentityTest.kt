package com.ghostdesk.android

import androidx.test.ext.junit.runners.AndroidJUnit4
import com.ghostdesk.android.nearby.NearbyIdentity
import com.ghostdesk.android.nearby.nearbyAccept
import com.ghostdesk.android.nearby.nearbyCode
import com.ghostdesk.android.nearby.nearbyConnect
import com.ghostdesk.android.nearby.readFrame
import com.ghostdesk.android.nearby.writeFrame
import java.net.InetAddress
import java.net.ServerSocket
import java.util.concurrent.Callable
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Test
import org.junit.runner.RunWith

/** TLS with a key held in the Android Keystore, on both sides. Needs a device. */
@RunWith(AndroidJUnit4::class)
class NearbyIdentityTest {
    @Test
    fun keystoreKeyServesTlsAndStaysTheSame() {
        val identity = NearbyIdentity.load()
        assertEquals("the key is made once", identity.id, NearbyIdentity.load().id)
        assertNotNull(nearbyCode(identity.id))
        assertNull("the key cannot be exported", identity.key.encoded)

        val worker = Executors.newSingleThreadExecutor()
        val loopback = InetAddress.getByName("127.0.0.1")
        ServerSocket(0, 1, loopback).use { listener ->
            val server = worker.submit(Callable {
                val link = nearbyAccept(listener.accept(), identity)
                val text = readFrame(link.input)
                writeFrame(link.output, "$text back")
                link.finish(2_000)
                link.peerId
            })
            val link = nearbyConnect(loopback, listener.localPort, identity.id, identity)
            writeFrame(link.output, "hello")
            assertEquals("hello back", readFrame(link.input))
            assertEquals(identity.id, link.peerId)
            link.finish(0)
            assertEquals(identity.id, server.get(20, TimeUnit.SECONDS))
        }
        worker.shutdown()
    }
}
