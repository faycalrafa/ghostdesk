package com.ghostdesk.android

import com.ghostdesk.android.chat.ChatState
import com.ghostdesk.android.clip.ClipService
import com.ghostdesk.android.chat.PreparedPhoto
import com.ghostdesk.android.chat.sendPhoto
import com.ghostdesk.android.data.NearbyWho
import com.ghostdesk.android.nearby.Invite
import com.ghostdesk.android.nearby.NearbyAccess
import com.ghostdesk.android.nearby.NearbyAccessState
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyEvents
import com.ghostdesk.android.nearby.NearbyException
import com.ghostdesk.android.nearby.NearbyFriendService
import com.ghostdesk.android.nearby.NearbyFriends
import com.ghostdesk.android.nearby.NearbyRequests
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.Person
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyHello
import com.ghostdesk.android.nearby.NearbyIdentity
import com.ghostdesk.android.nearby.NearbyPairState
import com.ghostdesk.android.nearby.NearbyPairer
import com.ghostdesk.android.nearby.NearbyPairing
import com.ghostdesk.android.nearby.NearbyResult
import com.ghostdesk.android.nearby.NearbyState
import com.ghostdesk.android.nearby.NearbyTicket
import com.ghostdesk.android.nearby.NearbyTrust
import com.ghostdesk.android.nearby.NearbyWaits
import com.ghostdesk.android.nearby.askHello
import com.ghostdesk.android.nearby.nearbyClock
import com.ghostdesk.android.nearby.nearbyConnect
import com.ghostdesk.android.nearby.reach
import com.ghostdesk.android.nearby.receiveFiles
import com.ghostdesk.android.nearby.requestAccess
import com.ghostdesk.android.nearby.sendUnpair
import com.ghostdesk.android.nearby.sendFiles
import java.io.File
import com.ghostdesk.android.nearby.NearbyRouteKind
import com.ghostdesk.android.nearby.nearbyReachDial
import com.ghostdesk.android.reach.NetFound
import com.ghostdesk.android.reach.NetHost
import com.ghostdesk.android.reach.NetHub
import com.ghostdesk.android.reach.NetKind
import com.ghostdesk.android.reach.NetKnown
import com.ghostdesk.android.reach.NetNetworks
import com.ghostdesk.android.reach.RelayClient
import com.ghostdesk.android.reach.createReach
import java.net.DatagramSocket
import java.security.Signature
import java.util.concurrent.ScheduledThreadPoolExecutor
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.atomic.AtomicReference
import kotlinx.serialization.json.JsonObject
import java.net.HttpURLConnection
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import java.net.URL
import java.util.concurrent.CopyOnWriteArrayList
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test

/**
 * Talks to a real Linux host. Skipped unless `.blocks/nearby-e2e.py --android` starts it: that script
 * answers on the Linux side, in the same order as here; for the chat it only shows the peers to the host.
 */
class NearbyInteropTest {
    private val here = InetAddress.getByName("127.0.0.1")

    /** The script gives this address to its loopback interface, as if it were this phone's on Tailscale. */
    private val tailnet = InetAddress.getByName("100.64.0.1")
    private val done = NearbyResult(NearbyState.DONE)
    private val declined = NearbyResult(NearbyState.REFUSED, "declined")
    private val cancelled = NearbyResult(NearbyState.CANCELLED)

    @Test
    fun exchangesFilesWithTheLinuxHost() {
        val folder = System.getenv("GHOSTDESK_NEARBY_INTEROP")
        assumeTrue("started by nearby-e2e.py only", folder != null)
        val (peer, port) = File(folder, "host").readText().trim().split(" ")
        val phone = testIdentity()
        val big = File(folder, "big.bin").readBytes()

        for (hello in listOf(NearbyHello("Zoé's phone", "phone", 7445), NearbyHello())) {
            val answer = askHello("127.0.0.1", port.toInt(), phone, hello) { _, _ -> true }
            assertEquals(peer to "desktop", answer.id to answer.type)
        }

        fun send(ticket: NearbyTicket = NearbyTicket()) = sendFiles(
            here, port.toInt(), peer, phone, "Zoé's phone",
            listOf(source("from phone.bin", big), source("empty", ByteArray(0))), ticket, Recorder()
        )
        assertEquals(done, send())
        assertEquals(declined, send())
        assertEquals("cancelled there", cancelled, send())
        goesOn(NearbyDevice(peer, "", "", here, port.toInt()), phone, big)

        val listener = ServerSocket(0, 5)
        val guard = NearbyGuard({ tailnet })
        fun receive(events: Recorder, store: MemoryStore) = listener.accept().let {
            receiveFiles(it, guard.enter(it.inetAddress)!!, phone, { true }, store, events)
        }
        File(folder, "phone.tmp").apply { writeText("${phone.id} ${listener.localPort}") }.renameTo(File(folder, "phone"))
        val store = MemoryStore()
        val events = Recorder { it.answer(true) }
        assertEquals(done, receive(events, store))
        assertEquals(peer, events.request.soon().first)
        assertEquals(listOf("big.bin", "empty"), store.saved.keys.toList())
        assertArrayEquals(big, store.saved["big.bin"])
        assertEquals(declined, receive(Recorder { it.answer(false) }, store))
        lateinit var ticket: NearbyTicket
        val stopped = MemoryStore().apply { onWrite = { ticket.cancel() } }
        assertEquals(cancelled, receive(Recorder { ticket = it; it.answer(true) }, stopped))
        assertEquals(listOf("big.bin"), stopped.discarded)

        // A hello with the host's key, sent by the script, as the host itself asks only where Tailscale runs.
        File(folder, "ask").createNewFile()
        val heard = CopyOnWriteArrayList<Any>()
        val hellos = object : NearbyEvents {
            override fun onHello(peerId: String, hello: NearbyHello) { heard += peerId to hello }
        }
        listener.accept().let {
            assertEquals(tailnet, it.localAddress)
            receiveFiles(it, guard.enter(it.inetAddress, it.localAddress)!!, phone, { true }, store, hellos, name = { "Zoé's phone" })
        }
        assertEquals(listOf<Any>(peer to NearbyHello("Zoé's phone", "phone", 7445)), heard.toList())
        pairing(File(folder), peer, port.toInt(), phone, listener, guard)
        listener.close()
    }

    /** The way to a test peer: while it is off, nobody gets through. [file] tells the script to announce the peer. */
    private inner class Door(private val folder: File, private val who: String, private val peer: ChatPeer) {
        private val open = CopyOnWriteArrayList<Socket>()
        private var server: ServerSocket? = null
        private var port = 0
        val device get() = NearbyDevice(peer.id, peer.name, "phone", here, port)

        fun on() {
            File(folder, "$who.gone").delete()
            val next = ServerSocket().apply { reuseAddress = true; bind(InetSocketAddress(here, port)) }
            server = next
            port = next.localPort
            background {
                while (true) {
                    val from = next.accept()
                    val to = Socket(here, peer.device.port)
                    open += listOf(from, to)
                    for ((a, b) in listOf(from to to, to to from)) background {
                        runCatching { a.getInputStream().copyTo(b.getOutputStream()) }
                        a.close()
                        b.close()
                    }
                }
            }
            File(folder, "$who.tmp").apply { writeText("${peer.id} $port") }.renameTo(File(folder, who))
        }

        /** As if the device were gone: its announcement ends, its channels too. */
        fun off() {
            server?.close()
            peer.chat.devicesChanged(emptyList())
            peer.services.closeAll()
            open.forEach { it.close() }
            open.clear()
            check(File(folder, who).renameTo(File(folder, "$who.off")))
            // The script says when the goodbye is out; a second later the computer has dropped the device.
            val end = System.nanoTime() + 10_000_000_000
            while (!File(folder, "$who.gone").exists()) {
                check(System.nanoTime() < end) { "no goodbye for $who" }
                Thread.sleep(50)
            }
            Thread.sleep(2000)
        }

        fun again(vararg list: NearbyDevice) {
            peer.restart()
            on()
            peer.chat.devicesChanged(list.toList())
        }
    }

    /** The Android code as Alice's phone, a real host as her computer, a second Android peer as Bob. */
    @Test
    fun chatThroughTheComputer() {
        val folder = System.getenv("GHOSTDESK_CHAT_INTEROP")
        assumeTrue("started by nearby-e2e.py only", folder != null)
        val (id, port) = File(folder, "host").readText().trim().split(" ")
        val pc = NearbyDevice(id, "alice-pc", "desktop", here, port.toInt()).copy(user = "alice")
        val net = ChatNet(File(folder, "net"))
        val phone = net.peer("phone")
        val bob = net.peer("bob")
        val phoneDoor = Door(File(folder!!), "phone", phone).apply { on() }
        val bobDoor = Door(File(folder), "bob", bob).apply { on() }
        bob.friendIds.add(id)

        val pairer = NearbyPairer(
            { phone.identity }, phone.trust, { NearbyWho.EVERYONE }, { phone.name },
            { device, ticket -> reach(device, { null }, phone.identity, ticket, ::nearbyClock, NearbyWaits()) }
        ) {}
        assertTrue(pairer.setAccount(testAccount("alice", "correct horse \u0065\u0301")))
        assertEquals(null, pairer.start(pc))
        net.until("paired with the computer") { pairer.trusts(id) }
        phone.owner.refresh()
        phone.chat.devicesChanged(listOf(pc, bobDoor.device))
        bob.chat.devicesChanged(listOf(phoneDoor.device))

        fun toBob() = phone.said(bob).filter { it.out }
        fun atBob(text: String) = bob.said(phone).filter { !it.out && it.text == text }
        assertEquals(null, phone.chat.send(bob.id, "hello from the phone"))
        net.until("Bob hears") { atBob("hello from the phone").size == 1 }
        net.until("told") { toBob().single().state != ChatState.WAITING }

        bobDoor.off()
        phone.chat.devicesChanged(listOf(pc))
        val picture = byteArrayOf(-1, -40, -1) + ByteArray(5000) { it.toByte() }
        assertEquals(null, phone.chat.sendPhoto(bob.id, PreparedPhoto("photo.jpg", picture, 40, 30, ""), "while you were away"))
        net.until("the computer has it") { toBob().last().run { held && state == ChatState.WAITING } }
        phoneDoor.off()
        bobDoor.again(phoneDoor.device)
        net.until("Bob gets it from the computer") {
            atBob("while you were away").singleOrNull()?.file?.let { bob.chat.files.media.has(it.sha) } == true
        }
        val photo = atBob("while you were away").single().file!!
        assertArrayEquals(picture, bob.chat.files.media.file(photo.sha)!!.readBytes())
        phoneDoor.again(pc, bobDoor.device)
        net.until("delivered") { toBob().last().state.let { it == ChatState.DELIVERED || it == ChatState.SEEN } }
        assertEquals(1, atBob("while you were away").size)

        phoneDoor.off()
        bob.chat.devicesChanged(listOf(pc))
        assertEquals(null, bob.chat.send(phone.id, "answer from Bob"))
        net.until("the computer has the answer") { bob.said(phone).last().state != ChatState.WAITING }
        bobDoor.off()
        phoneDoor.again(pc)
        net.until("the answer is there") { phone.said(bob).count { it.text == "answer from Bob" } == 1 }
        phoneDoor.off()
        net.close()
    }

    /**
     * The service `reach` of this phone over the Internet of `net-e2e.py --android`: a real host finds it, becomes
     * its friend, and after the switch went off and on the phone finds the host.
     */
    @Test
    fun internet() {
        val folder = System.getenv("GHOSTDESK_NET_INTEROP")
        assumeTrue("started by net-e2e.py only", folder != null)
        val (hostCode, hostUser) = File(folder, "host").readText().trim().split(" ")
        var hostId = ""
        val (servers, relayList) = File(folder, "servers").readText().trim().split("\n")
        val phone = testIdentity()
        val enabled = AtomicBoolean()
        val used = AtomicInteger()
        val shown = AtomicReference(emptyList<NearbyDevice>())
        var services: NearbyServices? = null
        val friends = NearbyFriends(File(folder, "friends"), { phone.id })
        val worker = ScheduledThreadPoolExecutor(1)
        // What NearbyHub does with a stream, over the Internet or inside a channel.
        val serve = { socket: Socket, id: String ->
            val visit = NearbyGuard().enterReach(id) { socket.close() }!!
            background {
                receiveFiles(socket, visit, phone, { true }, MemoryStore(), Recorder(), services = services!!)
                socket.close()
            }
        }
        val reach = createReach(worker, { services!! }, { phone }, { "Zoé's phone" }, { true }, { false },
            { friends.find(it) != null }, { true }, { shown.get() }, { emptyList() }, { socket, id -> serve(socket, id) }) { shown.set(it) }
        val all = NearbyServices(
            { "Zoé's phone" }, { "zoe" },
            { device, ticket, used -> reach(device, { null }, phone, ticket, ::nearbyClock, NearbyWaits(), used = used) },
            { null }, { false }, { true }, { true }, friend = { friends.find(it) != null }
        )
        services = all
        nearbyReachDial = reach
        all.register(reach)
        val person = Person(File(folder, "person"), phone.id).apply { refresh("Zoé's phone", emptyList()) }
        val friendService = NearbyFriendService(
            friends, all, { false }, { false }, { person.card.value }, { id -> shown.get().find { it.id == id } }, { phone.id }
        )
        all.register(friendService)
        val host = object : NetHost {
            override val dir = File(folder, "state")
            override val testServers = servers
            override fun id() = phone.id
            override fun publicKey(): ByteArray = phone.certificate.publicKey.encoded
            override fun sign(message: ByteArray): ByteArray = Signature.getInstance("SHA256withECDSA").run {
                initSign(phone.key)
                update(message)
                sign()
            }
            override fun name() = "Zoé's phone"
            override fun user() = "zoe"
            override fun who() = NearbyWho.EVERYONE
            override fun enabled() = enabled.get()
            override fun relayList() = relayList.split(",")
            override fun known() = friends.list.value.map { NetKnown(NetKind.FRIEND, it.id, it.person, it.user, it.name) }
            override fun friendly(id: String) = friends.find(id) != null
            override fun blocked(id: String) = false
            override fun listed() = shown.get()
            override fun nodes() = reach.nodes()
            override fun link(id: String, name: String, user: String, socket: Socket) = reach.link(id, name, user, socket)
            override fun incoming(socket: Socket, id: String) {
                serve(socket, id)
            }
            override fun met(id: String) = reach.met(id)
            override fun received(job: String, data: ByteArray): Pair<List<String>, String>? = null
            override fun done(json: JsonObject) = Unit
        }
        val networks = object : NetNetworks {
            override fun watch(changed: (Boolean, Boolean, (DatagramSocket) -> Unit) -> Unit): () -> Unit {
                used.incrementAndGet()
                return {}
            }
        }
        val net = NetHub(host, networks, { url, ping, opened, message, changed ->
            used.incrementAndGet()
            RelayClient(url, ping, opened, message, changed, verifier = { _, _ -> true })
        })
        fun until(what: String, check: () -> Boolean) {
            val end = System.nanoTime() + 40_000_000_000
            while (!check()) {
                assertTrue("$what: ${net.state.value} ${shown.get()}", System.nanoTime() < end)
                Thread.sleep(50)
            }
        }
        fun tell(what: String) = File(folder, what).run { createNewFile() }
        fun atHost() = shown.get().find { it.id == hostId }

        net.update(foreground = true, running = true)
        Thread.sleep(1500)
        assertEquals("off uses nothing", 0 to "off", used.get() to net.state.value.state)

        enabled.set(true)
        net.update(foreground = true, running = true)
        until("ready") { net.state.value.run { state == "ready" && relays > 0 && dht } }
        File(folder, "phone.tmp").apply { writeText("${phone.id} ${phone.id.take(16)} zoe") }.renameTo(File(folder, "phone"))
        until("its code") { File(folder, "code").exists() } // R13: found by the pasted code, whose addresses are wrong
        val code = Invite.parse(File(folder, "code").readText())!!
        var coded: NetFound? = null
        net.find(code.user, code.id.take(16), code.record(), 18_000) { who, _ -> coded = who }
        until("found by its code") { coded?.id == code.id }
        fun switch(on: Boolean) = enabled.set(on).also { net.update(foreground = true, running = true) }
        fun gone() = all.closeAll().also { Thread.sleep(1500) }.also { switch(false) } // the channel's end arrives first
            .also { until("off") { net.state.value.state == "off" && shown.get().isEmpty() } }
        gone().also { switch(true) } // the computer must not keep the channel that we opened
        until("ready again") { net.state.value.run { state == "ready" && relays > 0 && dht } }
        tell("coded")
        until("asked by the host") { friends.asked.value.isNotEmpty() }
        friendService.accept(friends.asked.value.first().key)
        until("friends") { friends.list.value.any { it.id.startsWith(hostCode) } }
        hostId = friends.list.value.first().id
        until("the host is listed") { atHost() != null }
        friendService.flush() // as NearbyHub does with each new list: the "yes" goes now
        tell("friends")
        until("seen there") { File(folder, "seen").exists() }

        gone().also { tell("off") }
        until("the host lost it") { File(folder, "gone").exists() }
        enabled.set(true)
        net.update(foreground = true, running = true)
        var found: Pair<NetFound?, String>? = null
        net.find(hostUser, hostCode) { who, why -> found = who to why }
        until("found") { found != null }
        assertEquals("", found!!.second)
        assertEquals(hostId to hostUser, found!!.first!!.id to found!!.first!!.user)
        until("listed again") { atHost()?.routes?.first()?.kind == NearbyRouteKind.REACH }
        tell("found")
        enabled.set(false)
        net.update(foreground = true, running = false)
        until("off again") { net.state.value.state == "off" }
        all.closeAll()
        worker.shutdownNow()
    }

    /** What /api/status answers at [url] with the permission [token]. */
    private fun status(url: String, token: String): Int = (URL("$url/api/status").openConnection() as HttpURLConnection).run {
        setRequestProperty("Cookie", "tr_auth=$token")
        responseCode.also { disconnect() }
    }

    /** One account, asked from both sides, direct files, control and removal; another passkey; then a stranger. */
    private fun pairing(folder: File, peer: String, port: Int, phone: NearbyIdentity, listener: ServerSocket, guard: NearbyGuard) {
        val secret = "correct horse \u0065\u0301" // the script types the accent in one piece
        val trust = NearbyTrust(File(folder, "trust"))
        val seen = CopyOnWriteArrayList<NearbyPairing>()
        val host = NearbyDevice(peer, "PC", "desktop", here, port).copy(user = "karim")
        val pairer = NearbyPairer(
            { phone }, trust, { NearbyWho.EVERYONE }, { "Zoé's phone" },
            { device, ticket -> reach(device, { null }, phone, ticket, ::nearbyClock, NearbyWaits()) }
        ) { seen += it }
        val store = MemoryStore()
        val events = Recorder()
        val friends = NearbyFriends(File(folder, "friends"), { phone.id })
        val services = NearbyServices(
            { "Zoé's phone" }, { "" }, { device, _, _ -> nearbyConnect(here, device.port, device.id, phone) },
            trust::find, trust::removed, { true }, { true }, friend = { friends.find(it) != null }
        )
        val person = Person(File(folder, "person"), phone.id).apply { refresh("Zoé's phone", emptyList()) }
        val friendService = NearbyFriendService(
            friends, services, { trust.find(it) != null }, trust::removed, { person.card.value }, { host.takeIf { d -> d.id == it } }, { phone.id }
        )
        services.register(friendService)
        background {
            while (true) listener.accept().let {
                receiveFiles(it, guard.enter(it.inetAddress)!!, phone, { true }, store, events, pairing = pairer, services = services)
            }
        }
        fun until(what: String, check: () -> Boolean) {
            val end = System.nanoTime() + 45_000_000_000
            while (!check()) {
                assertTrue("$what: $seen", System.nanoTime() < end)
                Thread.sleep(20)
            }
        }
        fun tell(what: String) = File(folder, what).run { createNewFile() }
        fun told(what: String) = until(what) { File(folder, what).exists() }
        fun join(user: String, passkey: String) = assertTrue(pairer.setAccount(testAccount(user, passkey)))
        fun ask(): Pair<NearbyPairState, String> {
            seen.clear()
            assertEquals(null, pairer.start(host))
            until("the end") { seen.lastOrNull()?.finished == true }
            return seen.last().run { state to reason }
        }
        fun connect() = requestAccess(NearbyAccess("1", host), { null }, phone, "Zoé's phone", pairer.user(), NearbyTicket())
        fun unpair() {
            assertTrue(trust.block(peer))
            sendUnpair(host, { null }, phone)
        }

        join("karim", secret)
        told("account")
        assertEquals(NearbyPairState.PAIRED to "", ask())
        tell("paired 1")
        // The clipboard, both ways: the phone sends by `clip`, then the script has the host send.
        val pasted = CopyOnWriteArrayList<String>()
        val clip = ClipService(services, { _, data, _ -> pasted.add(String(data)) }, { trust.find(it) != null })
        services.register(clip)
        val sent = AtomicReference<String?>(null)
        clip.send(host, "text/plain", "from the phone".toByteArray()) { sent.set(it) }
        until("the clip") { sent.get() != null }
        assertEquals("", sent.get())
        tell("clip sent")
        until("a clip from the host") { pasted.isNotEmpty() }
        assertEquals(listOf("from the computer"), pasted.toList())
        tell("clip got")
        assertEquals("direct", done, sendFiles(
            here, port, peer, phone, "Other name", listOf(source("direct from phone.txt", ByteArray(9))), NearbyTicket(), Recorder()
        ))
        tell("sent 1")
        until("a direct file") { events.end.isDone }
        assertEquals(done to false, events.end.soon() to events.request.isDone)
        assertEquals(peer, events.direct.soon().first)
        assertEquals(listOf("direct.txt"), store.saved.keys.toList())
        val access = connect()
        assertEquals(NearbyAccessState.GRANTED, access.state)
        assertEquals(200, status(access.url, access.token))
        unpair()
        until("the permission ends") { status(access.url, access.token) == 401 }
        tell("removed 1")

        told("removed there")
        assertTrue(trust.allow(peer))
        tell("allowed")
        until("the host asks") { pairer.trusts(peer) }
        told("paired there")
        unpair()
        tell("removed 2")

        join("karim", "another horse")
        told("go 3")
        assertEquals(NearbyPairState.FAILED to "passkey", ask())
        assertFalse(pairer.trusts(peer))
        tell("wrong")

        join("mum", "$secret 2")
        told("go 4")
        val allowed = connect()
        assertEquals(NearbyAccessState.GRANTED to 200, allowed.state to status(allowed.url, allowed.token))
        val refused = connect()
        assertEquals(NearbyAccessState.REFUSED to "declined", refused.state to refused.reason)

        // Friends: asked, `waiting`, accepted on the host, and both are friends.
        assertTrue(trust.allow(peer))
        told("go 5")
        assertEquals(null, friendService.ask(host) { throw AssertionError(it) })
        until("waiting") { friends.request(NearbyRequests.ASKS, peer) != null }
        tell("asked")
        until("friends") { friends.find(peer)?.card != null && friends.asks.value.isEmpty() }
        tell("befriended")
        faceStory(folder, services, person, friends, host)
        services.closeAll()
    }
}
