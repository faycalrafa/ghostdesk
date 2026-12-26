package com.ghostdesk.android

import android.Manifest
import android.app.ActivityManager
import android.app.Notification
import android.app.NotificationManager
import android.content.ContentValues
import android.net.Uri
import android.net.nsd.NsdManager
import android.net.nsd.NsdServiceInfo
import android.os.Build
import android.provider.MediaStore
import android.util.Log
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.data.NearbyWho
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.NearbyIdentity
import com.ghostdesk.android.nearby.NearbyReply
import com.ghostdesk.android.nearby.NearbyState
import com.ghostdesk.android.nearby.nearbyConnect
import com.ghostdesk.android.nearby.readFrame
import com.ghostdesk.android.nearby.writeFrame
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.net.SocketException
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test
import org.junit.runner.RunWith

/** The hub, its service, notifications and storage together: this phone sends a file to itself. Needs a device. */
@RunWith(AndroidJUnit4::class)
class NearbyHubDeviceTest {
    private val instrumentation = InstrumentationRegistry.getInstrumentation()
    private val context = instrumentation.targetContext
    private val notices = context.getSystemService(NotificationManager::class.java)
    private val downloads get() = MediaStore.Downloads.EXTERNAL_CONTENT_URI

    private fun soon(what: String, seconds: Int = 15, condition: () -> Boolean) {
        val end = System.nanoTime() + seconds * 1_000_000_000L
        while (!condition()) {
            assertTrue("waited too long: $what; ${NearbyHub.transfers.value}\n${AppLog.exportText()}", System.nanoTime() < end)
            Thread.sleep(50)
        }
    }

    private fun notice(title: String) =
        notices.activeNotifications.map { it.notification }.find { it.extras.getString(Notification.EXTRA_TITLE).orEmpty().contains(title) }

    private fun press(title: String, button: String) =
        notice(title)!!.actions.first { it.title == button }.actionIntent.send()

    @Suppress("DEPRECATION")
    private fun serviceRuns() = context.getSystemService(ActivityManager::class.java).getRunningServices(50)
        .any { it.service.className.endsWith("NearbyService") && it.foreground }

    private fun connects() = runCatching { Socket("127.0.0.1", 7445).close() }.isSuccess

    private fun saved(name: String): List<Uri> = context.contentResolver.query(
        downloads, arrayOf("_id"), "_display_name LIKE ?", arrayOf("$name%"), "_id"
    )!!.use { rows -> generateSequence { if (rows.moveToNext()) Uri.withAppendedPath(downloads, rows.getString(0)) else null }.toList() }

    private fun bytes(uri: Uri) = context.contentResolver.openInputStream(uri)!!.use { it.readBytes() }

    /** The installed app and the app under test announce the same port; only one of them can have it. */
    private fun assumeFreePort() = assumeTrue(
        "port 7445 is taken by the installed app", runCatching { ServerSocket(7445).close() }.isSuccess
    )

    @Test
    fun receivesInTheBackgroundAndStops() {
        assumeFreePort()
        assumeTrue(Build.VERSION.SDK_INT >= 29)
        if (Build.VERSION.SDK_INT >= 33) {
            instrumentation.uiAutomation.grantRuntimePermission(context.packageName, Manifest.permission.POST_NOTIFICATIONS)
        }
        val settings = NearbyHub.settings(context)
        settings.update { it.copy(receiveInBackground = false, who = NearbyWho.EVERYONE) }
        val id = NearbyIdentity.load().id
        val name = "nearby-test-${System.nanoTime()}"
        val content = ByteArray(3_000_000) { (it * 31).toByte() }
        try {
            NearbyHub.appStarted(context)
            soon("visible") { NearbyHub.visible.value }
            announcedAs("GhostDesk $id")

            val file = context.contentResolver.insert(downloads, ContentValues().apply { put("_display_name", "$name.bin") })!!
            context.contentResolver.openOutputStream(file)!!.use { it.write(content) }
            val self = NearbyDevice(id, "This phone", "phone", InetAddress.getByName("127.0.0.1"), 7445)
            assertNull(NearbyHub.send(context, self, listOf(file)))
            soon("the request") { notice("wants to send 1 file") != null }
            assertEquals("nothing is saved before the answer", 1, saved(name).size)
            soon("the service while sending") { serviceRuns() }
            press("wants to send", "Accept")
            soon("both ends") { NearbyHub.transfers.value.count { it.state == NearbyState.DONE } == 2 }
            soon("the results") { notice("Received 1 file") != null && notice("Sent 1 file") != null }
            assertNull(notice("wants to send"))
            assertEquals(2, saved(name).size)
            assertArrayEquals(content, bytes(saved(name).last()))
            soon("no service") { !serviceRuns() }

            assertNull(NearbyHub.send(context, self, listOf(file)))
            soon("the second request") { notice("wants to send 1 file") != null }
            press("wants to send", "Refuse")
            soon("refused") { NearbyHub.transfers.value.count { it.state == NearbyState.REFUSED } == 2 }
            assertEquals(2, saved(name).size)

            settings.update { it.copy(who = NearbyWho.NOBODY) }
            soon("hidden, with a closed port") { !NearbyHub.visible.value && !connects() }
            settings.update { it.copy(who = NearbyWho.EVERYONE) }
            soon("visible again") { NearbyHub.visible.value && connects() }

            settings.update { it.copy(receiveInBackground = true) }
            soon("ready") { serviceRuns() && notice("Ready to receive files") != null }
            NearbyHub.appStopped()
            Thread.sleep(3_000)
            assertTrue(NearbyHub.visible.value && connects())
            aHostileRequestChangesNothing(id)
            val silent = Socket("127.0.0.1", 7445).apply { soTimeout = 3_000 }
            press("Ready to receive files", "Turn off")
            soon("everything stopped") { !serviceRuns() && !NearbyHub.visible.value && !connects() }
            try {
                assertEquals("a silent connection is closed too", -1, silent.getInputStream().read())
            } catch (_: SocketException) {
                // Reset: closed as well.
            }
            assertFalse(settings.settings.value.receiveInBackground)
        } finally {
            settings.update { it.copy(receiveInBackground = false) }
            saved(name).forEach { context.contentResolver.delete(it, null, null) }
            notices.cancelAll()
        }
    }

    /** Nested so deep that following it would fill any stack, which used to end the app. */
    private fun aHostileRequestChangesNothing(id: String) {
        val link = nearbyConnect(InetAddress.getByName("127.0.0.1"), 7445, id, testIdentity())
        writeFrame(link.output, """{"v":1,"type":"offer","name":"a","device":"phone","files":[{"name":"a","size":${"[".repeat(65_000)}}]}""")
        assertEquals("invalid", NearbyReply.parse(readFrame(link.input)).reason)
        link.abort()
        assertTrue(NearbyHub.visible.value && connects())
    }

    /** A second announcement from this phone stands in for a device that goes away without a goodbye. */
    @Test
    fun hidesAPeerThatStopsAnswering() {
        assumeFreePort()
        val peer = "fedcba9876543210".repeat(2)
        var door = ServerSocket(0)
        val port = door.localPort
        val info = NsdServiceInfo().apply {
            serviceName = "GhostDesk $peer"
            serviceType = "_ghostdesk-share._tcp"
            setPort(port)
            mapOf("v" to "1", "id" to peer, "name" to "Peer", "type" to "desktop").forEach(::setAttribute)
        }
        val registration = object : NsdManager.RegistrationListener {
            override fun onServiceRegistered(info: NsdServiceInfo?) = Unit
            override fun onServiceUnregistered(info: NsdServiceInfo?) = Unit
            override fun onRegistrationFailed(info: NsdServiceInfo?, error: Int) = Unit
            override fun onUnregistrationFailed(info: NsdServiceInfo?, error: Int) = Unit
        }
        val nsd = context.getSystemService(NsdManager::class.java)
        fun wait(what: String, listed: Boolean) {
            val start = System.nanoTime()
            soon("peer $what", 90) { NearbyHub.devices.value.any { it.id == peer } == listed }
            Log.i("NearbyPeer", "$what after ${(System.nanoTime() - start) / 1_000_000} ms")
        }
        NearbyHub.appStarted(context)
        try {
            nsd.registerService(info, NsdManager.PROTOCOL_DNS_SD, registration)
            wait("seen", true)
            door.close()
            wait("gone", false)
            door = ServerSocket(port)
            wait("back", true)
            nsd.unregisterService(registration)
            wait("withdrawn", false)
        } finally {
            door.close()
            NearbyHub.appStopped()
        }
        soon("stopped") { NearbyHub.devices.value.isEmpty() && !NearbyHub.visible.value }
    }

    private fun announcedAs(expected: String) {
        val seen = CountDownLatch(1)
        val listener = object : NsdManager.DiscoveryListener {
            override fun onDiscoveryStarted(type: String?) = Unit
            override fun onDiscoveryStopped(type: String?) = Unit
            override fun onStartDiscoveryFailed(type: String?, error: Int) = Unit
            override fun onStopDiscoveryFailed(type: String?, error: Int) = Unit
            override fun onServiceLost(info: NsdServiceInfo?) = Unit
            override fun onServiceFound(info: NsdServiceInfo) {
                if (info.serviceName == expected) seen.countDown()
            }
        }
        val nsd = context.getSystemService(NsdManager::class.java)
        nsd.discoverServices("_ghostdesk-share._tcp", NsdManager.PROTOCOL_DNS_SD, listener)
        assertTrue("announced", seen.await(15, TimeUnit.SECONDS))
        nsd.stopServiceDiscovery(listener)
    }
}
