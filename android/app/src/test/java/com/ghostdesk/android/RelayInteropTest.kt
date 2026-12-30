package com.ghostdesk.android

import com.ghostdesk.android.data.NearbyWho
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyFriends
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyResult
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NearbyState
import com.ghostdesk.android.nearby.NearbyTicket
import com.ghostdesk.android.nearby.NearbyWaits
import com.ghostdesk.android.nearby.Person
import com.ghostdesk.android.nearby.nearbyClock
import com.ghostdesk.android.nearby.nearbyReachDial
import com.ghostdesk.android.nearby.reach
import com.ghostdesk.android.nearby.receiveFiles
import com.ghostdesk.android.nearby.sendFiles
import com.ghostdesk.android.reach.NetHost
import com.ghostdesk.android.reach.NetHub
import com.ghostdesk.android.reach.NetKind
import com.ghostdesk.android.reach.NetKnown
import com.ghostdesk.android.reach.NetNetworks
import com.ghostdesk.android.reach.RelayClient
import com.ghostdesk.android.reach.createReach
import com.ghostdesk.android.nearby.Invite
import com.ghostdesk.android.reach.NetFound
import java.io.File
import java.net.DatagramSocket
import java.net.Socket
import java.security.MessageDigest
import java.security.Signature
import java.util.concurrent.CopyOnWriteArrayList
import java.util.concurrent.ScheduledThreadPoolExecutor
import java.util.concurrent.atomic.AtomicReference
import javax.net.ssl.HttpsURLConnection
import kotlinx.serialization.json.JsonObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test

/**
 * End-to-end phone <-> Linux host test driven by `.blocks/link-e2e.py --android`:
 * knock through the master server only (Nostr & DHT blocked), file both ways,
 * mailbox job handoff through the server cache, and Wi-Fi -> another network switch.
 */
class RelayInteropTest {
    @Test
    fun relay() {
        val folder = System.getenv("GHOSTDESK_RELAY_INTEROP")?.let(::File)
        assumeTrue("started by link-e2e.py --android only", folder != null)
        // The plain JVM's own verifier refuses every name; Android's does its work.
        HttpsURLConnection.setDefaultHostnameVerifier { _, _ -> true }
        val (hostCode, hostUser, hostId) = File(folder, "host").readText().trim().split(" ")
        val mastersJson = File(folder, "masters").readText()
        val servers = File(folder, "servers").readLines().firstOrNull().orEmpty()
        val phone = testIdentity()
        val shown = AtomicReference(emptyList<NearbyDevice>())
        val keptJobs = CopyOnWriteArrayList<String>()
        val store = MemoryStore()
        val events = Recorder { it.answer(true) }
        val friends = NearbyFriends(File(folder, "friends"), { phone.id })
        val worker = ScheduledThreadPoolExecutor(1)
        var services: NearbyServices? = null
        val netChangedRef = AtomicReference<((Boolean, Boolean, (DatagramSocket) -> Unit) -> Unit)?>(null)

        val serve = { socket: Socket, id: String ->
            val visit = NearbyGuard().enterReach(id) { socket.close() }!!
            background {
                receiveFiles(socket, visit, phone, { true }, store, events, services = services!!)
                socket.close()
            }
        }
        val reach = createReach(
            worker, { services!! }, { phone }, { "Relay phone" }, { true }, { false },
            { friends.find(it) != null }, { true }, { shown.get() }, { emptyList() },
            { socket, id -> serve(socket, id) }
        ) { shown.set(it) }
        val all = NearbyServices(
            { "Relay phone" }, { "zoe" },
            { device, ticket, used -> reach(device, { null }, phone, ticket, ::nearbyClock, NearbyWaits(), used = used) },
            { null }, { false }, { true }, { true }, friend = { friends.find(it) != null }
        )
        services = all
        nearbyReachDial = reach
        all.register(reach)
        val person = Person(File(folder, "person"), phone.id).apply { refresh("Relay phone", emptyList()) }
        val friendService = com.ghostdesk.android.nearby.NearbyFriendService(
            friends, all, { false }, { false }, { person.card.value }, { id -> shown.get().find { it.id == id } }, { phone.id }
        )
        all.register(friendService)

        val host = object : NetHost {
            override val dir = File(folder, "state")
            override val testServers = servers
            override fun id() = phone.id
            override fun publicKey(): ByteArray = phone.certificate.publicKey.encoded
            override fun sign(message: ByteArray): ByteArray = Signature.getInstance("SHA256withECDSA").run {
                initSign(phone.key); update(message); sign()
            }
            override fun name() = "Relay phone"
            override fun user() = "zoe"
            override fun who() = NearbyWho.EVERYONE
            override fun enabled() = true
            override fun relayList() = emptyList<String>() // Nostr blocked
            override fun known() = friends.list.value.map { NetKnown(NetKind.FRIEND, it.id, it.person, it.user, it.name) }
            override fun friendly(id: String) = friends.find(id) != null
            override fun blocked(id: String) = false
            override fun listed() = shown.get()
            override fun nodes() = reach.nodes()
            override fun link(id: String, name: String, user: String, socket: Socket) = reach.link(id, name, user, socket)
            override fun incoming(socket: Socket, id: String) { serve(socket, id) }
            override fun met(id: String) = reach.met(id)
            override fun received(job: String, data: ByteArray): Pair<List<String>, String>? = null
            override fun done(json: JsonObject) = Unit
            override fun kept(job: String) { keptJobs += job }
            override fun builtinMasters() = mastersJson
        }
        val networks = object : NetNetworks {
            override fun watch(changed: (Boolean, Boolean, (DatagramSocket) -> Unit) -> Unit): () -> Unit {
                netChangedRef.set(changed)
                changed(true, false) {} // Wi-Fi
                return {}
            }
        }
        val net = NetHub(host, networks) { url, ping, opened, message, changed ->
            RelayClient(url, ping, opened, message, changed, verifier = { _, _ -> true })
        }

        fun until(what: String, timeoutMs: Long = 45_000L, check: () -> Boolean) {
            val end = System.nanoTime() + timeoutMs * 1_000_000L
            while (!check()) {
                assertTrue("$what: net=${net.state.value} master=${net.masterState.value} shown=${shown.get()}", System.nanoTime() < end)
                Thread.sleep(50)
            }
        }

        fun tell(name: String, text: String = "") {
            File(folder, "$name.tmp").apply { writeText(text) }.renameTo(File(folder, name))
        }

        try {
            net.update(foreground = true, running = true)
            until("master connected") { net.masters.connected() }
            tell("phone", "${phone.id} ${phone.id.take(16)} zoe")

            // The knock goes through the server only (Nostr empty, DHT unreachable), to a host found by its code.
            until("its code") { File(folder, "code").exists() }
            val code = Invite.parse(File(folder, "code").readText())!!
            var coded: NetFound? = null
            net.find(code.user, code.id.take(16), code.record(), 30_000) { who, _ -> coded = who }
            until("found by its code") { coded?.id == code.id }
            until("host listed") { shown.get().any { it.id == hostId } }
            assertNull(friendService.ask(shown.get().first { it.id == hostId }) {})
            until("friends") { friends.find(hostId) != null }
            tell("friends")

            // File from phone to host.
            val upBytes = ByteArray(512 * 1024) { (it * 31 + 7).toByte() }
            val dev = shown.get().first { it.id == hostId }
            val upRes = sendFiles(
                dev, { null }, phone, "Relay phone",
                listOf(source("from-phone.bin", upBytes)), NearbyTicket(), Recorder()
            )
            assertEquals(NearbyResult(NearbyState.DONE), upRes)
            tell("sent", sha256Hex(upBytes))

            // Switch network from Wi-Fi to another interface mid-session and confirm link survives.
            netChangedRef.get()?.invoke(false, false) {}
            tell("switched")
            until("file from host arrived") { store.saved.containsKey("from-host.bin") }
            val expectedHostSha = File(folder, "host-file-sha").readText().trim()
            assertEquals(expectedHostSha, sha256Hex(store.saved["from-host.bin"]!!))
            tell("got-host")

            // Mailbox job given through the master cache.
            val jobBytes = ByteArray(64 * 1024) { (it * 13 + 3).toByte() }
            val jobId = "a1b2c3d4e5f60718".repeat(4)
            val till = System.currentTimeMillis() / 1000L + 3600L
            assertTrue("master give accepted", net.masters.give(jobId, listOf(hostId), till, jobBytes))
            until("mailbox job kept") { jobId in keptJobs }
            tell("mailed", jobId)
            until("all done") { File(folder, "done").exists() }
        } finally {
            net.update(foreground = false, running = false)
            all.closeAll()
            worker.shutdownNow()
        }
    }

    private fun sha256Hex(data: ByteArray): String =
        MessageDigest.getInstance("SHA-256").digest(data).joinToString("") { "%02x".format(it.toInt() and 0xFF) }
}
