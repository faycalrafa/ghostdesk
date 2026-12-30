package com.ghostdesk.android

import com.ghostdesk.android.data.NearbyWho
import com.ghostdesk.android.master.MasterHub
import com.ghostdesk.android.master.MasterTransport
import com.ghostdesk.android.master.decodePostData
import com.ghostdesk.android.master.ServerCards
import com.ghostdesk.android.master.masterPlan
import com.ghostdesk.android.master.serverId
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.reach.NetHost
import com.ghostdesk.android.reach.NetKind
import com.ghostdesk.android.reach.NetKnown
import com.ghostdesk.android.reach.WS_BINARY
import com.ghostdesk.android.reach.WsReader
import java.io.ByteArrayInputStream
import java.net.Socket
import java.nio.file.Files
import java.security.KeyPairGenerator
import java.security.MessageDigest
import java.security.Signature
import java.security.spec.ECGenParameterSpec
import java.util.Base64
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class MasterHubTest {
    private class FakeTransport(
        override val url: String,
        val opened: () -> Unit,
        val message: (ByteArray) -> Unit,
        val changed: () -> Unit
    ) : MasterTransport {
        override var open = false
        var closed = false
        val sent = mutableListOf<String>()

        override fun start() {
            open = true
            opened()
        }

        override fun reconnect() = Unit
        override fun close() {
            open = false
            closed = true
        }

        override fun send(text: ByteArray): Boolean {
            if (!open) return false
            sent.add(String(text, Charsets.UTF_8))
            return true
        }

        override fun ping() = Unit

        fun feed(json: String) = message(json.toByteArray(Charsets.UTF_8))
        fun drop() {
            open = false
            changed()
        }
    }

    private fun makeIdentity(): Triple<String, ByteArray, (ByteArray) -> ByteArray> {
        val kp = KeyPairGenerator.getInstance("EC").apply { initialize(ECGenParameterSpec("secp256r1")) }.generateKeyPair()
        val spki = kp.public.encoded
        val id = MessageDigest.getInstance("SHA-256").digest(spki).copyOf(16)
            .joinToString("") { "%02x".format(it.toInt() and 0xFF) }
        val sign: (ByteArray) -> ByteArray = { msg ->
            Signature.getInstance("SHA256withECDSA").run {
                initSign(kp.private)
                update(msg)
                sign()
            }
        }
        return Triple(id, spki, sign)
    }

    private fun makeHost(dir: java.io.File, id: String, spki: ByteArray, sign: (ByteArray) -> ByteArray, known: List<NetKnown> = emptyList()) =
        object : NetHost {
            override val dir = dir
            override val testServers = "dht=;stun="
            override fun id() = id
            override fun publicKey() = spki
            override fun sign(message: ByteArray) = sign(message)
            override fun name() = "Phone"
            override fun user() = "zoe"
            override fun who() = NearbyWho.EVERYONE
            override fun enabled() = true
            override fun relayList() = emptyList<String>()
            override fun known() = known
            override fun friendly(id: String) = false
            override fun blocked(id: String) = false
            override fun listed() = emptyList<NearbyDevice>()
            override fun nodes() = emptyList<String>()
            override fun link(id: String, name: String, user: String, socket: Socket) = Unit
            override fun incoming(socket: Socket, id: String) = Unit
            override fun met(id: String) = Unit
            override fun received(job: String, data: ByteArray): Pair<List<String>, String>? = null
            override fun done(json: JsonObject) = Unit
        }

    private fun waitFor(drain: () -> Unit = {}, cond: () -> Boolean) {
        val end = System.currentTimeMillis() + 2_000
        while (System.currentTimeMillis() < end) {
            drain()
            if (cond()) return
            Thread.sleep(10)
        }
        drain()
        assertTrue("timed out waiting", cond())
    }

    @Test
    fun loginSignsListIdNotServerClaimedIdAndWipesCode() {
        val dir = Files.createTempDirectory("lo-hub-login").toFile()
        try {
            val (id, spki, sign) = makeIdentity()
            val kpVerify = java.security.KeyFactory.getInstance("EC")
                .generatePublic(java.security.spec.X509EncodedKeySpec(spki))
            val transports = mutableListOf<FakeTransport>()
            val queue = ArrayDeque<() -> Unit>()
            val posted = mutableListOf<ByteArray>()
            var now = 1_000L
            val ownKey = ByteArray(32) { (it + 1).toByte() }
            val ownKeyHex = ownKey.joinToString("") { "%02x".format(it.toInt() and 0xFF) }
            val friendId = "f".repeat(32)
            val hub = MasterHub(
                host = makeHost(dir, id, spki, sign, listOf(NetKnown(NetKind.FRIEND, friendId, "p", "bob", "Bob"))),
                postToOwner = { synchronized(queue) { queue.addLast(it) } },
                onPosted = { posted.add(it) },
                ownKeyHex = { ownKeyHex },
                transportMaker = { url, _, opened, msg, changed ->
                    FakeTransport(url, opened, msg, changed).also { synchronized(transports) { transports.add(it) } }
                },
                healthCheck = { true },
                listFetcher = { null },
                allowPrivate = true,
                clock = { now }
            )
            fun drain() {
                while (true) {
                    val fn = synchronized(queue) { queue.removeFirstOrNull() } ?: break
                    fn()
                }
            }

            assertTrue(hub.serverAdd("lightsout://server?v=1&u=wss%3A%2F%2F127.0.0.1%3A9443&c=SETUP12345678901").isSuccess)
            // A friend names a server: the id that we sign comes from its address, never from the friend.
            val cards = ServerCards(hub)
            cards.named("p", Json.parseToJsonElement(
                """[{"id":"127-0-0-1","signal_url":"wss://evil.example/ws","api_url":"https://evil.example","region":"eu"}]"""
            ).jsonArray)
            assertEquals(listOf(serverId("wss://evil.example/ws")), hub.state.value.servers.filter { it.by == "p" }.map { it.id })
            cards.prune(emptyList())
            assertTrue(hub.state.value.servers.none { it.by == "p" })
            assertEquals(null, cards.mine())
            hub.serverFriends("127-0-0-1-340d1a4d9e79044d", true)
            hub.start(now)
            hub.tick(masterPlan(foreground = true, wifi = true, metered = false, on = true), now)
            waitFor(::drain) { synchronized(transports) { transports.isNotEmpty() } }
            drain()

            val t = transports.first()
            assertEquals("hello", Json.parseToJsonElement(t.sent[0]).jsonObject["type"]!!.jsonPrimitive.content)

            // Server claims a spoofed master id in nonce; client must sign its OWN list id ("127-0-0-1-340d1a4d9e79044d").
            val nonce = "a".repeat(64)
            t.feed("""{"type":"nonce","master":"evil-master","nonce":"$nonce"}""")
            drain()
            val prove = Json.parseToJsonElement(t.sent[1]).jsonObject
            assertEquals("prove", prove["type"]!!.jsonPrimitive.content)
            val sigBytes = Base64.getDecoder().decode(prove["sig"]!!.jsonPrimitive.content)
            val okList = Signature.getInstance("SHA256withECDSA").run {
                initVerify(kpVerify)
                update("lightsout-master-v1\n127-0-0-1-340d1a4d9e79044d\n$nonce".toByteArray())
                verify(sigBytes)
            }
            val okSpoof = Signature.getInstance("SHA256withECDSA").run {
                initVerify(kpVerify)
                update("lightsout-master-v1\nevil-master\n$nonce".toByteArray())
                verify(sigBytes)
            }
            assertTrue(okList)
            assertFalse(okSpoof)

            // Setup code sent in `enter`
            val enter = Json.parseToJsonElement(t.sent[2]).jsonObject
            assertEquals("enter", enter["type"]!!.jsonPrimitive.content)
            assertEquals("SETUP12345678901", enter["code"]!!.jsonPrimitive.content)

            // Welcome wipes code, sends listen + directory + people_set
            t.feed("""{"type":"welcome","master":"127-0-0-1-340d1a4d9e79044d","region":"eu","role":"owner","features":["post","wss","limits"]}""")
            drain()
            hub.tick(masterPlan(foreground = true, wifi = true, metered = false, on = true), now)
            assertTrue(hub.connected())
            assertFalse(java.io.File(dir, "servers.json").readText().contains("SETUP12345678901"))
            assertTrue(t.sent.any { it.contains(""""type":"listen"""") && it.contains(ownKeyHex) })
            assertTrue(t.sent.any { it.contains(""""type":"directory"""") })
            val ps = t.sent.first { it.contains(""""type":"people_set"""") }
            val psObj = Json.parseToJsonElement(ps).jsonObject
            assertTrue(psObj["friends"]!!.jsonArray.any { it.jsonPrimitive.content == friendId })

            // Directory updates MasterState
            t.feed("""{"type":"directory","source":{"id":"127-0-0-1-340d1a4d9e79044d","region":"eu"},"relays":[{"node_id":"r1","endpoint":"1.2.3.4:3478","region":"eu","capabilities":["turn"],"active_allocations":1,"reliability":95}],"caches":[{"node_id":"c1","endpoint":"","region":"eu","capabilities":["cache_node"],"active_allocations":0,"reliability":99}]}""")
            drain()
            assertEquals("127-0-0-1-340d1a4d9e79044d", hub.state.value.source)
            assertEquals(listOf("r1"), hub.state.value.relays.map { it.id })
            assertEquals(listOf("c1"), hub.state.value.caches.map { it.id })

            // Post & incoming posted
            val payload = byteArrayOf(1, 2, 3, 4, 5)
            assertTrue(hub.post(ownKey, payload))
            val sentPost = Json.parseToJsonElement(t.sent.last()).jsonObject
            assertEquals("post", sentPost["type"]!!.jsonPrimitive.content)
            assertArrayEquals(payload, decodePostData(sentPost["data"]!!.jsonPrimitive.content))

            t.feed("""{"type":"posted","data":"${Base64.getEncoder().encodeToString(payload)}"}""")
            drain()
            assertEquals(1, posted.size)
            assertArrayEquals(payload, posted[0])

            hub.stop()
        } finally {
            dir.deleteRecursively()
        }
    }

    @Test
    fun wrongNonceDeniedAdvancesAndBackgroundPlanHasOneConnection() {
        val dir = Files.createTempDirectory("lo-hub-plan").toFile()
        try {
            val (id, spki, sign) = makeIdentity()
            val transports = mutableListOf<FakeTransport>()
            val queue = ArrayDeque<() -> Unit>()
            val now = 2_000L
            val listDoc = """{"version":1,"masters":[
                {"id":"m1","signal_url":"wss://m1.example","api_url":"https://m1.example","region":"eu"},
                {"id":"m2","signal_url":"wss://m2.example","api_url":"https://m2.example","region":"eu"},
                {"id":"m3","signal_url":"wss://m3.example","api_url":"https://m3.example","region":"us"}
            ]}"""
            val hub = MasterHub(
                host = makeHost(dir, id, spki, sign),
                postToOwner = { synchronized(queue) { queue.addLast(it) } },
                transportMaker = { url, _, opened, msg, changed ->
                    FakeTransport(url, opened, msg, changed).also { synchronized(transports) { transports.add(it) } }
                },
                healthCheck = { true },
                listFetcher = { null },
                allowPrivate = true,
                builtinJson = { listDoc },
                clock = { now }
            )
            fun drain() {
                while (true) {
                    val fn = synchronized(queue) { queue.removeFirstOrNull() } ?: break
                    fn()
                }
            }

            // Plan checks
            val fg = masterPlan(foreground = true, wifi = true, metered = false, on = true)
            assertEquals(2, fg.extra)
            assertEquals(20_000L, fg.pingMs)
            assertTrue(fg.probe)
            val bg = masterPlan(foreground = false, wifi = true, metered = false, on = true)
            assertEquals(0, bg.extra)
            assertEquals(4 * 60_000L, bg.pingMs)
            assertFalse(bg.probe)
            val mobile = masterPlan(foreground = true, wifi = false, metered = true, on = true)
            assertEquals(bg, mobile)
            assertFalse(masterPlan(true, true, false, on = false).on)

            // Start in background: only 1 connection opened (source)
            hub.serverAdd("lightsout://server?v=1&u=wss%3A%2F%2Fm1.example")
            hub.serverAdd("lightsout://server?v=1&u=wss%3A%2F%2Fm2.example")
            hub.start(now)
            hub.tick(bg, now)
            waitFor(::drain) { synchronized(transports) { transports.size == 1 } }
            drain()
            assertEquals(1, transports.size)

            // Bad nonce fails m1 without sending prove
            val t1 = transports[0]
            t1.feed("""{"type":"nonce","master":"m1","nonce":"NOT-HEX"}""")
            drain()
            assertEquals(1, t1.sent.size) // hello only
            waitFor(::drain) { synchronized(transports) { transports.size == 2 } }
            drain()

            // `not allowed` marks m2 private and advances to m3
            val t2 = transports[1]
            t2.feed("""{"type":"error","error":"not allowed"}""")
            drain()
            waitFor(::drain) { synchronized(transports) { transports.size == 3 } }
            drain()
            assertEquals("wss://m3.example", transports[2].url)
            assertEquals("private", hub.state.value.servers.first { it.url == "wss://m2.example" }.state)
            hub.stop()
        } finally {
            dir.deleteRecursively()
        }
    }

    @Test
    fun wsReaderHandlesBinaryFrames() {
        val raw = byteArrayOf(0x00, 0x01, 0x00, 0x00, 0x21, 0x12, 0xA4.toByte(), 0x42)
        val frame = byteArrayOf(0x82.toByte(), raw.size.toByte()) + raw
        val (op, body) = WsReader(ByteArrayInputStream(frame)).read()
        assertEquals(WS_BINARY, op)
        assertArrayEquals(raw, body)
    }
}
