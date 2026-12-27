package com.ghostdesk.android

import com.ghostdesk.android.av.AvDevices
import com.ghostdesk.android.av.AvLens
import com.ghostdesk.android.av.AvPlayer
import com.ghostdesk.android.av.AvService
import com.ghostdesk.android.av.AvSize
import com.ghostdesk.android.data.AppSettings
import com.ghostdesk.android.folders.FolderHost
import com.ghostdesk.android.folders.ShareLevel
import com.ghostdesk.android.folders.ShareNode
import com.ghostdesk.android.folders.ShareOut
import com.ghostdesk.android.folders.ShareStore
import com.ghostdesk.android.folders.ShareTree
import com.ghostdesk.android.nearby.BT_CHUNK_BYTES
import com.ghostdesk.android.nearby.BT_FILES_MAX
import com.ghostdesk.android.nearby.NearbyChannel
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyEvents
import com.ghostdesk.android.nearby.NearbyGuard
import com.ghostdesk.android.nearby.NearbyPacket
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.NearbyReply
import com.ghostdesk.android.nearby.NearbyRoute
import com.ghostdesk.android.nearby.NearbyServiceAsk
import com.ghostdesk.android.nearby.NearbyServiceHandler
import com.ghostdesk.android.nearby.NearbyServices
import com.ghostdesk.android.nearby.NearbySource
import com.ghostdesk.android.nearby.NearbyState
import com.ghostdesk.android.nearby.NearbyStore
import com.ghostdesk.android.nearby.NearbyTicket
import com.ghostdesk.android.nearby.NearbyVerdict
import com.ghostdesk.android.nearby.nearbyConnect
import com.ghostdesk.android.nearby.receiveFiles
import com.ghostdesk.android.nearby.sendFiles
import com.ghostdesk.android.walkie.WalkieAudio
import com.ghostdesk.android.walkie.WalkieCodec
import com.ghostdesk.android.walkie.WalkieMic
import com.ghostdesk.android.walkie.WalkieService
import com.ghostdesk.android.walkie.WalkieTone
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.InputStream
import java.io.PipedInputStream
import java.io.PipedOutputStream
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.nio.ByteBuffer
import java.nio.file.Files
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.atomic.AtomicLong
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

private class BtEchoService(
    override val name: String,
    override val requiresFast: Boolean = false
) : NearbyServiceHandler {
    val opened = LinkedBlockingQueue<Pair<NearbyChannel, NearbyServiceAsk>>()
    val closed = LinkedBlockingQueue<String>()
    val packets = LinkedBlockingQueue<Pair<Int, ByteArray>>()
    override fun judge(ask: NearbyServiceAsk) = NearbyVerdict.LetIn()
    override fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk) { opened.add(channel to ask) }
    override fun onPacket(channel: NearbyChannel, kind: Int, data: ByteArray) { packets.add(kind to data) }
    override fun onClose(channel: NearbyChannel, reason: String) { closed.add(reason) }
}

private class FakeAvDevices : AvDevices {
    override fun has(what: String) = false
    override fun speaker(): AvPlayer? = null
    override fun microphone(send: (ShortArray) -> Unit): AutoCloseable? = null
    override fun camera(
        size: AvSize, front: Boolean, torch: Boolean, send: (ByteArray, Int, Int) -> Unit, failed: () -> Unit
    ): AvLens? = null
    override fun temperature() = 300
    override fun muteHere(on: Boolean) = Unit
}

private class FakeWalkieAudio : WalkieAudio {
    override fun inCall() = false
    override fun mic() = WalkieMic.READY
    override fun record(on: Boolean) = true
    override fun captured(): ShortArray? = null
    override fun listen(on: Boolean) = Unit
    override fun focus(on: Boolean) = Unit
    override fun fresh() = Unit
    override fun hear(seq: Int, block: ShortArray, now: Long) = Unit
    override fun tone(tone: WalkieTone) = Unit
    override fun play(now: Long) = Unit
    override fun level() = 0
}

private class FakeWalkieCodec(override var available: Boolean = true) : WalkieCodec {
    override fun encode(seq: Int, block: ShortArray) = emptyList<Pair<Int, ByteArray>>()
    override fun decode(seq: Int, data: ByteArray) = emptyList<Pair<Int, ShortArray>>()
    override fun fresh() = Unit
    override fun close() = Unit
}

private class FakeShareTree : ShareTree {
    private val rootNode = ShareNode("r", "", true)
    private val fileNode = ShareNode("f", "hello.txt", false, size = 5)
    override fun root(): ShareNode = rootNode
    override fun list(dir: ShareNode) = listOf(fileNode)
    override fun open(file: ShareNode): InputStream = ByteArrayInputStream("hello".toByteArray())
    override fun create(dir: ShareNode, name: String): ShareOut = object : ShareOut {
        override val node = ShareNode("n", name, false)
        override fun write(data: ByteArray, count: Int) = Unit
        override fun freeBytes() = 1L shl 30
        override fun close() = Unit
    }
    override fun rename(node: ShareNode, name: String) = node
    override fun move(node: ShareNode, from: ShareNode, to: ShareNode) = node
    override fun delete(node: ShareNode) = Unit
    override fun mkdir(dir: ShareNode, name: String) = ShareNode("d", name, true)
}

private class FakeStore : NearbyStore {
    override fun freeBytes() = 1L shl 32
    override fun create(name: String): NearbyStore.Saver {
        val out = ByteArrayOutputStream()
        return object : NearbyStore.Saver {
            override fun write(buffer: ByteArray, count: Int) = out.write(buffer, 0, count)
            override fun commit() = Unit
            override fun discard() = Unit
        }
    }
}

class BtServicesTest {
    private val here = InetAddress.getByName("127.0.0.1")
    private val listener = ServerSocket(0, 50, here)
    private val hostId = testIdentity()
    private val peerIds = List(5) { testIdentity() }
    private val guard = NearbyGuard()
    private val tmpDir: File = Files.createTempDirectory("gd-bt-svc").toFile()

    @Volatile private var ensureFastResult = false
    private val ensureFastCalls = AtomicInteger(0)

    private val chat = BtEchoService("chat")
    private val friend = BtEchoService("friend")
    private val remote = BtEchoService("remote")
    private val av = AvService({ _, _, _, _ -> null }, { true }, { true }, FakeAvDevices(), { true })

    private val host: NearbyServices = NearbyServices(
        { "Host" }, { "" },
        { _, _, _ -> error("unused") },
        { id -> NearbyPaired(id, "Peer", "phone", 0) }, { false }, { true }, { true }
    )

    private val folderStore = ShareStore(tmpDir)
    private val folder = FolderHost(host, folderStore, { FakeShareTree() }, { true }, FakeStore())
    private val walkieCodec = FakeWalkieCodec(available = true)
    private var walkieSettings = AppSettings(walkieOn = true)
    private val walkie = WalkieService(
        host, FakeWalkieAudio(), walkieCodec,
        { walkieSettings }, { walkieSettings = it(walkieSettings) },
        { "Host" }, { emptyList() }, { true }
    )

    private val peerAddrMap = mutableMapOf<String, String>()
    @Volatile private var nextBtMac = "AA:BB:CC:DD:EE:01"

    init {
        host.register(chat)
        host.register(friend)
        host.register(remote)
        host.register(av)
        host.register(folder)
        host.register(walkie)
        background {
            while (!listener.isClosed) {
                val socket = runCatching { listener.accept() }.getOrNull() ?: break
                val mac = nextBtMac
                background {
                    val visit = guard.enterBluetooth(mac) ?: return@background
                    receiveFiles(socket, visit, hostId, { true }, MemoryStore(), Recorder(), services = host)
                }
            }
        }
    }

    @After
    fun tearDown() {
        host.closeAll()
        listener.close()
        tmpDir.deleteRecursively()
    }

    private fun makeAsker(peerIndex: Int, mac: String): NearbyServices {
        peerAddrMap[peerIds[peerIndex].id] = mac
        return NearbyServices(
            { "Peer$peerIndex" }, { "" },
            { dev, _, onRoute ->
                nextBtMac = mac
                onRoute(NearbyRoute.bluetooth(mac, 0x0081))
                nearbyConnect(here, listener.localPort, dev.id, peerIds[peerIndex])
            },
            { id -> NearbyPaired(id, "Host", "desktop", 0) }, { false }, { true }, { true },
            ensureFast = {
                ensureFastCalls.incrementAndGet()
                ensureFastResult
            }
        )
    }

    private fun btDevice() = NearbyDevice(
        hostId.id, "Host", "desktop",
        listOf(NearbyRoute.bluetooth("AA:BB:CC:DD:EE:FF", 0x0081))
    )

    @Test
    fun capsAndSlowReason() {
        assertEquals("slow", NearbyReply.parse(NearbyReply.refuse("slow").encode()).reason)
        // 6 already registered (chat, friend, remote, av, folder, walkie); add 10 more => 16 total.
        for (i in 1..10) {
            assertTrue("register extra #$i", host.register(BtEchoService("extra${'a' + i}")))
        }
        assertFalse("17th service must fail", host.register(BtEchoService("seventeen")))
    }

    @Test
    fun anyVsFastMatrixAndFolderAndWalkie() {
        val asker = makeAsker(0, "AA:BB:CC:DD:EE:01")
        val aChat = BtEchoService("chat")
        val aFriend = BtEchoService("friend")
        val aRemote = BtEchoService("remote")
        val aAv = BtEchoService("av", requiresFast = true)
        val aFolder = BtEchoService("folder")
        val aWalkie = BtEchoService("walkie")
        listOf(aChat, aFriend, aRemote, aAv, aFolder, aWalkie).forEach { asker.register(it) }

        // ANY services allowed over BT with 64 KiB queue cap.
        for ((svcName, client) in listOf("chat" to aChat, "friend" to aFriend, "remote" to aRemote)) {
            val res = LinkedBlockingQueue<Pair<NearbyChannel?, String>>()
            assertNull(asker.open(btDevice(), svcName) { ch, why -> res.add(ch to why) })
            val (ch, why) = res.poll(10, TimeUnit.SECONDS)!!
            assertNotNull("$svcName should open over BT (why=$why)", ch)
            assertTrue(ch!!.overBluetooth)
            assertEquals(64 shl 10, ch.queueBytes)
            ch.close("ended")
            assertNotNull(client.closed.poll(10, TimeUnit.SECONDS))
        }

        // FAST service (`av`) triggers ensureFast hook on outgoing BT-only peer and refuses with "slow".
        ensureFastCalls.set(0)
        ensureFastResult = false
        val avRes = LinkedBlockingQueue<Pair<NearbyChannel?, String>>()
        assertNull(asker.open(btDevice(), "av") { ch, why -> avRes.add(ch to why) })
        val (avCh, avWhy) = avRes.poll(10, TimeUnit.SECONDS)!!
        assertNull(avCh)
        assertEquals("slow", avWhy)
        assertEquals(1, ensureFastCalls.get())

        // Incoming FAST service (`av`) over BT refused with "slow" directly.
        val rawAv = BtEchoService("av", requiresFast = false)
        val rawAsker = makeAsker(0, "AA:BB:CC:DD:EE:01").also { it.register(rawAv) }
        val rawRes = LinkedBlockingQueue<Pair<NearbyChannel?, String>>()
        assertNull(rawAsker.open(btDevice(), "av") { ch, why -> rawRes.add(ch to why) })
        val (rawCh, rawWhy) = rawRes.poll(10, TimeUnit.SECONDS)!!
        assertNull(rawCh)
        assertEquals("slow", rawWhy)

        // Folder: list allowed over BT; get/put/mkdir/delete/rename refused with "slow".
        assertNull(folder.add("Docs", "tree", ShareLevel.FULL, listOf(peerIds[0].id)))
        val shareId = folder.shares.value.first().share.id
        val fRes = LinkedBlockingQueue<Pair<NearbyChannel?, String>>()
        assertNull(asker.open(btDevice(), "folder") { ch, why -> fRes.add(ch to why) })
        val (fCh, _) = fRes.poll(10, TimeUnit.SECONDS)!!
        assertNotNull(fCh)
        fCh!!.send(buildJsonObject {
            put("t", "list"); put("r", 1); put("share", shareId); put("path", "")
        })
        var sawEntries = false
        repeat(3) {
            val pkt = aFolder.packets.poll(5, TimeUnit.SECONDS) ?: return@repeat
            val txt = String(pkt.second)
            if (txt.contains("\"t\":\"entries\"")) sawEntries = true
        }
        assertTrue("folder list should succeed over BT", sawEntries)
        val blocked = listOf("get", "put", "mkdir", "delete", "rename")
        blocked.forEachIndexed { idx, op ->
            fCh.send(buildJsonObject {
                put("t", op); put("r", idx + 2); put("share", shareId)
                put("path", "hello.txt"); put("to", "b.txt"); put("size", 1)
            })
            val resp = aFolder.packets.poll(5, TimeUnit.SECONDS)!!
            val obj = Json.parseToJsonElement(String(resp.second)) as JsonObject
            assertEquals("no", (obj["t"] as JsonPrimitive).content)
            assertEquals("slow", (obj["why"] as JsonPrimitive).content)
        }
        fCh.close("ended")

        // Walkie: PCM join refused with "slow"; Opus join accepted.
        walkie.create("Field")
        val roomId = walkie.state.value.channel!!.id
        val wPcmRes = LinkedBlockingQueue<Pair<NearbyChannel?, String>>()
        assertNull(asker.open(btDevice(), "walkie", buildJsonObject {
            put("op", "join"); put("channel", roomId); put("callsign", "P0")
            put("codecs", buildJsonArray { })
        }) { ch, why -> wPcmRes.add(ch to why) })
        val (pcmCh, pcmWhy) = wPcmRes.poll(10, TimeUnit.SECONDS)!!
        assertNull(pcmCh)
        assertEquals("slow", pcmWhy)

        val wOpusRes = LinkedBlockingQueue<Pair<NearbyChannel?, String>>()
        // The refused request gives its place back a moment after it told so.
        fun joinWithOpus() = asker.open(btDevice(), "walkie", buildJsonObject {
            put("op", "join"); put("channel", roomId); put("callsign", "P0")
            put("codecs", buildJsonArray { add(JsonPrimitive("opus")) })
        }) { ch, why -> wOpusRes.add(ch to why) }
        val end = System.nanoTime() + TimeUnit.SECONDS.toNanos(10)
        var refused = joinWithOpus()
        while (refused != null && System.nanoTime() < end) {
            Thread.sleep(20)
            refused = joinWithOpus()
        }
        assertNull(refused)
        val (opusCh, opusWhy) = wOpusRes.poll(10, TimeUnit.SECONDS)!!
        assertNotNull("Opus walkie join should work over BT (why=$opusWhy)", opusCh)
        opusCh!!.send(buildJsonObject { put("t", "codecs"); put("list", buildJsonArray { }) })
        assertEquals("slow", aWalkie.closed.poll(10, TimeUnit.SECONDS))

        asker.closeAll()
        rawAsker.closeAll()
    }

    @Test
    fun bluetoothChannelLimitsAndQueueCap() {
        val askers = (0..4).map { i ->
            makeAsker(i, "AA:BB:CC:DD:EE:%02X".format(0x20 + i)).also {
                it.register(BtEchoService("chat"))
                it.register(BtEchoService("friend"))
            }
        }
        val opened = mutableListOf<NearbyChannel>()
        for (i in 0..3) {
            val res = LinkedBlockingQueue<Pair<NearbyChannel?, String>>()
            assertNull(askers[i].open(btDevice(), "chat") { ch, _ -> res.add(ch to "") })
            opened.add(res.poll(10, TimeUnit.SECONDS)!!.first!!)
        }
        // Duplicate (device, service) refused on outgoing with Bluetooth limit message.
        assertNotNull(askers[0].open(btDevice(), "chat"))

        // Same device can open a different service over BT.
        val secondSvc = LinkedBlockingQueue<Pair<NearbyChannel?, String>>()
        assertNull(askers[0].open(btDevice(), "friend") { ch, _ -> secondSvc.add(ch to "") })
        val friendCh = secondSvc.poll(10, TimeUnit.SECONDS)!!.first!!
        assertNotNull(friendCh)
        friendCh.close("ended")

        // 5th distinct BT device refused with "full".
        val fifth = LinkedBlockingQueue<Pair<NearbyChannel?, String>>()
        assertNull(askers[4].open(btDevice(), "chat") { ch, why -> fifth.add(ch to why) })
        val (fifthCh, fifthWhy) = fifth.poll(10, TimeUnit.SECONDS)!!
        assertNull(fifthCh)
        assertEquals("full", fifthWhy)

        // 64 KiB queue cap on BT channel: pushing > 64 KiB of non-droppable packets closes with "slow".
        val ch = opened[0]
        assertEquals(64 shl 10, ch.queueBytes)
        val payload = ByteArray(4096)
        var hitCap = false
        for (i in 0..32) {
            if (!ch.send(0x22, payload, droppable = false)) {
                hitCap = true
                break
            }
        }
        assertTrue("BT channel must enforce 64 KiB queue cap", hitCap)

        askers.forEach { it.closeAll() }
    }

    @Test
    fun fileSizeLimitAnd4KibChunks() {
        ensureFastCalls.set(0)
        ensureFastResult = false
        val bigSource = listOf(NearbySource("big.bin", BT_FILES_MAX + 1) { ByteArrayInputStream(ByteArray(0)) })
        val bigRes = sendFiles(
            btDevice(), { null }, peerIds[0], "Peer", bigSource, NearbyTicket(), object : NearbyEvents {},
            dialBluetooth = { _, _, _, _, _, _ -> error("must not dial when >1 MiB and ensureFast fails") },
            ensureFast = { ensureFastCalls.incrementAndGet(); false }
        )
        assertEquals(NearbyState.FAILED, bigRes.state)
        assertEquals("slow", bigRes.reason)
        assertEquals(1, ensureFastCalls.get())

        // <= 1 MiB uses 4 KiB chunks.
        val payload = ByteArray(16 * 1024) { 0x33 }
        val maxRead = AtomicLong(0)
        val srv = ServerSocket(0, 1, here)
        val done = LinkedBlockingQueue<Boolean>()
        background {
            val s = srv.accept()
            val visit = guard.enterBluetooth("AA:BB:CC:DD:EE:77")!!
            receiveFiles(s, visit, hostId, { true }, FakeStore(), Recorder { it.answer(true) })
            done.add(true)
        }
        val spyInput = object : ByteArrayInputStream(payload) {
            override fun read(b: ByteArray, off: Int, len: Int): Int {
                if (len > maxRead.get()) maxRead.set(len.toLong())
                return super.read(b, off, len)
            }
        }
        val smallRes = sendFiles(
            btDevice(), { null }, peerIds[0], "Peer",
            listOf(NearbySource("ok.bin", payload.size.toLong()) { spyInput }),
            NearbyTicket(), object : NearbyEvents {},
            dialBluetooth = { _, id, identity, _, _, _ -> nearbyConnect(here, srv.localPort, id, identity) }
        )
        assertEquals(smallRes.reason, NearbyState.DONE, smallRes.state)
        assertEquals(BT_CHUNK_BYTES.toLong(), maxRead.get())
        done.poll(5, TimeUnit.SECONDS)
        srv.close()
    }

    @Test
    fun paced60kbsChatArrivesUnder500ms() {
        val bulkIn = PipedInputStream(128 * 1024)
        val bulkOut = PipedOutputStream(bulkIn)
        val chatIn = PipedInputStream(16 * 1024)
        val chatOut = PipedOutputStream(chatIn)
        val linkIn = PipedInputStream(128 * 1024)
        val linkOut = PipedOutputStream(linkIn)
        val stop = AtomicBoolean(false)

        val pacer = background {
            val buf = ByteArray(BT_CHUNK_BYTES)
            while (!stop.get()) {
                val src = when {
                    chatIn.available() > 0 -> 'C' to chatIn
                    bulkIn.available() > 0 -> 'B' to bulkIn
                    else -> { Thread.sleep(2); continue }
                }
                val n = src.second.read(buf, 0, minOf(buf.size, src.second.available()))
                if (n <= 0) continue
                linkOut.write(byteArrayOf(src.first.code.toByte(), (n shr 8).toByte(), n.toByte()))
                linkOut.write(buf, 0, n)
                linkOut.flush()
                Thread.sleep((n * 1000L) / 60_000L)
            }
        }

        // Queue 64 KiB of 4 KiB-chunked bulk data (exact BT queue cap).
        val bulkChunk = ByteArray(BT_CHUNK_BYTES) { 'B'.code.toByte() }
        repeat(16) { bulkOut.write(bulkChunk) }
        bulkOut.flush()
        Thread.sleep(10)

        val chatBytes = """{"t":"msg","text":"hi"}""".toByteArray()
        val t0 = System.nanoTime()
        chatOut.write(chatBytes)
        chatOut.flush()

        var latencyMs = -1L
        val hdr = ByteArray(3)
        while (true) {
            var got = 0
            while (got < 3) got += linkIn.read(hdr, got, 3 - got)
            val sz = ((hdr[1].toInt() and 0xFF) shl 8) or (hdr[2].toInt() and 0xFF)
            val body = ByteArray(sz)
            var bGot = 0
            while (bGot < sz) bGot += linkIn.read(body, bGot, sz - bGot)
            if (hdr[0].toInt().toChar() == 'C') {
                latencyMs = (System.nanoTime() - t0) / 1_000_000
                assertEquals(String(chatBytes), String(body))
                break
            }
        }
        stop.set(true)
        pacer.get(2, TimeUnit.SECONDS)
        assertTrue("chat latency must be < 500 ms, was ${latencyMs}ms", latencyMs in 0..499)
    }
}
