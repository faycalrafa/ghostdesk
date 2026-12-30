package com.ghostdesk.android

import com.ghostdesk.android.nearby.NearbyException
import com.ghostdesk.android.nearby.NearbyLink
import com.ghostdesk.android.nearby.StreamSocket
import com.ghostdesk.android.nearby.nearbySecureStream
import java.io.DataInputStream
import java.io.PipedInputStream
import java.io.PipedOutputStream
import java.net.InetAddress
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.atomic.AtomicReference
import kotlin.random.Random
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test

class StreamSocketTest {
    private val phone = testIdentity()
    private val desktop = testIdentity()
    private val stranger = testIdentity()

    private class PipePair(
        val client: StreamSocket,
        val server: StreamSocket,
        val clientPeerOut: PipedOutputStream,
        val serverPeerOut: PipedOutputStream
    )

    private fun pipePair(
        pipeSize: Int = 65536,
        clientOnClose: () -> Unit = {},
        serverOnClose: () -> Unit = {}
    ): PipePair {
        val clientIn = PipedInputStream(pipeSize)
        val serverOut = PipedOutputStream(clientIn)
        val serverIn = PipedInputStream(pipeSize)
        val clientOut = PipedOutputStream(serverIn)
        return PipePair(
            client = StreamSocket(clientIn, clientOut) {
                runCatching { serverOut.close() }
                clientOnClose()
            },
            server = StreamSocket(serverIn, serverOut) {
                runCatching { clientOut.close() }
                serverOnClose()
            },
            clientPeerOut = serverOut,
            serverPeerOut = clientOut
        )
    }

    @Test
    fun mutualTlsVerifiesPeerIdsAndTransfersOneMiBBothWays() {
        val pair = pipePair()
        val size = 1024 * 1024
        val toServer = Random(1).nextBytes(size)
        val toClient = Random(2).nextBytes(size)
        val handshakesDone = CountDownLatch(2)
        val readsDone = CountDownLatch(2)
        val allDone = CountDownLatch(1)
        val clientPeer = AtomicReference<String>()
        val serverPeer = AtomicReference<String>()
        val fromServer = AtomicReference<ByteArray>()
        val fromClient = AtomicReference<ByteArray>()

        // Keep handshake/read threads and writer threads alive until transfer completes:
        // JDK PipedInputStream checks Thread.isAlive() for both readSide and writeSide.
        val clientFuture = background {
            val link = nearbySecureStream(pair.client, desktop.id, phone, client = true)
            clientPeer.set(link.peerId)
            handshakesDone.countDown()
            assertTrue(handshakesDone.await(10, TimeUnit.SECONDS))
            val writer = background {
                link.output.write(toServer)
                link.output.flush()
                allDone.await(10, TimeUnit.SECONDS)
            }
            try {
                fromServer.set(ByteArray(size).also { DataInputStream(link.input).readFully(it) })
                readsDone.countDown()
                allDone.await(10, TimeUnit.SECONDS)
            } finally {
                allDone.countDown()
                writer.soon()
                link.abort()
            }
        }
        val serverFuture = background {
            val link = nearbySecureStream(pair.server, phone.id, desktop, client = false)
            serverPeer.set(link.peerId)
            handshakesDone.countDown()
            assertTrue(handshakesDone.await(10, TimeUnit.SECONDS))
            val writer = background {
                link.output.write(toClient)
                link.output.flush()
                allDone.await(10, TimeUnit.SECONDS)
            }
            try {
                fromClient.set(ByteArray(size).also { DataInputStream(link.input).readFully(it) })
                readsDone.countDown()
                allDone.await(10, TimeUnit.SECONDS)
            } finally {
                allDone.countDown()
                writer.soon()
                link.abort()
            }
        }

        assertTrue(readsDone.await(15, TimeUnit.SECONDS))
        allDone.countDown()
        clientFuture.soon()
        serverFuture.soon()

        assertEquals(desktop.id, clientPeer.get())
        assertEquals(phone.id, serverPeer.get())
        assertArrayEquals(toServer, fromClient.get())
        assertArrayEquals(toClient, fromServer.get())
    }

    @Test
    fun expectedIdMismatchClosesAndThrowsIdentity() {
        val pair = pipePair()
        val serverFuture = background {
            nearbySecureStream(pair.server, expectedId = null, identity = desktop, client = false)
        }
        val thrown = assertThrows(NearbyException::class.java) {
            nearbySecureStream(pair.client, expectedId = stranger.id, identity = phone, client = true)
        }
        assertEquals("identity", thrown.reason)
        assertTrue(pair.client.isClosed)
        runCatching { serverFuture.soon().abort() }
    }

    @Test
    fun abortUnblocksBlockedReadAndCloseIsIdempotent() {
        val closeCalls = AtomicInteger(0)
        val pair = pipePair(clientOnClose = { closeCalls.incrementAndGet() })
        val handshakesDone = CountDownLatch(2)
        val stop = CountDownLatch(1)
        val clientLinkRef = AtomicReference<NearbyLink>()

        val clientReader = background {
            val link = nearbySecureStream(pair.client, desktop.id, phone, client = true)
            clientLinkRef.set(link)
            handshakesDone.countDown()
            try {
                link.input.read(ByteArray(64))
            } catch (_: Exception) {
                -1
            }
        }
        val serverHolder = background {
            val link = nearbySecureStream(pair.server, phone.id, desktop, client = false)
            handshakesDone.countDown()
            try {
                stop.await(10, TimeUnit.SECONDS)
            } finally {
                link.abort()
            }
        }

        assertTrue(handshakesDone.await(10, TimeUnit.SECONDS))
        Thread.sleep(100)

        val clientLink = clientLinkRef.get()!!
        clientLink.abort()
        clientLink.abort()
        pair.client.close()
        stop.countDown()

        assertTrue(clientReader.get(5, TimeUnit.SECONDS) < 0)
        serverHolder.soon()
        assertEquals(1, closeCalls.get())
        assertTrue(pair.client.isClosed)
        assertFalse(pair.client.isConnected)
        assertTrue(pair.client.isInputShutdown)
        assertTrue(pair.client.isOutputShutdown)
    }

    @Test
    fun socketContractUsesLoopbackAndNoOpOptions() {
        val pair = pipePair()
        try {
            val loopback = InetAddress.getLoopbackAddress()
            assertEquals(loopback, pair.client.inetAddress)
            assertEquals(loopback, pair.client.localAddress)
            assertEquals(0, pair.client.port)
            assertEquals(0, pair.client.localPort)
            assertTrue(pair.client.isConnected)
            assertFalse(pair.client.isClosed)
            assertFalse(pair.client.isInputShutdown)
            assertFalse(pair.client.isOutputShutdown)

            pair.client.tcpNoDelay = false
            pair.client.soTimeout = 250
            pair.client.shutdownInput()
            pair.client.shutdownOutput()

            assertFalse(pair.client.tcpNoDelay)
            assertEquals(250, pair.client.soTimeout)
            assertTrue(pair.client.isInputShutdown)
            assertTrue(pair.client.isOutputShutdown)
            assertFalse(pair.client.isClosed)
        } finally {
            pair.client.close()
            pair.server.close()
        }
    }

    /** Or a request that came over the Internet never sees that the owner tapped `Accept`. */
    @Test
    fun aSilentTimedStreamLetsItsReaderLookUp() {
        val source = object : java.io.InputStream(), com.ghostdesk.android.nearby.TimedInput {
            var ready = false
            override fun await(ms: Long) = ready
            override fun read() = 7
        }
        val socket = StreamSocket(source, java.io.ByteArrayOutputStream())
        socket.soTimeout = 50
        org.junit.Assert.assertThrows(java.net.SocketTimeoutException::class.java) { socket.getInputStream().read() }
        source.ready = true
        org.junit.Assert.assertEquals(7, socket.getInputStream().read())
    }
}
