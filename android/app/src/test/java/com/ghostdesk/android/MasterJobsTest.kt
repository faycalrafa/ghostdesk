package com.ghostdesk.android

import com.ghostdesk.android.data.NearbyWho
import com.ghostdesk.android.master.DirNode
import com.ghostdesk.android.master.JOB_DATA_MAX
import com.ghostdesk.android.master.JOB_PART_MAX
import com.ghostdesk.android.master.MasterHub
import com.ghostdesk.android.master.MasterJobs
import com.ghostdesk.android.master.MasterTransport
import com.ghostdesk.android.master.masterPlan
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.reach.NetHost
import com.ghostdesk.android.reach.NetKnown
import java.io.ByteArrayOutputStream
import java.net.Socket
import java.nio.file.Files
import java.security.KeyPairGenerator
import java.security.MessageDigest
import java.security.Signature
import java.security.spec.ECGenParameterSpec
import java.util.Base64
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.put
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class MasterJobsTest {
    private val ownId = "0".repeat(32)
    private fun jobId(n: Int) = "%064x".format(n)
    private fun node(id: String) = DirNode(id, "", "eu", listOf("cache_node"), 0, 99)
    private fun parse(s: String) = Json.parseToJsonElement(s).jsonObject
    private fun JsonObject.str(k: String) = getValue(k).jsonPrimitive.content

    private fun partFrames(job: String, data: ByteArray): List<JsonObject> {
        val out = ArrayList<JsonObject>()
        var off = 0
        var n = 0
        val enc = Base64.getEncoder()
        while (off < data.size || n == 0) {
            val end = minOf(off + JOB_PART_MAX, data.size)
            val slice = data.copyOfRange(off, end)
            out.add(buildJsonObject {
                put("type", "job_data")
                put("job", job)
                put("n", n)
                put("data", enc.encodeToString(slice))
                put("last", end >= data.size)
            })
            off = end
            n++
        }
        return out
    }

    @Test
    fun give700KbToThreeNearestCachesAndKept() {
        val sent = ArrayList<String>()
        val kept = ArrayList<String>()
        val caches = listOf(node(ownId), node("c1"), node("c2"), node("c3"), node("c4"))
        val jobs = MasterJobs(
            ownId = { ownId },
            getCaches = { caches },
            sendRaw = { sent.add(it); true },
            onKept = { kept.add(it) }
        )
        val payload = ByteArray(700_000) { ((it * 31) and 0xFF).toByte() }
        val j1 = jobId(1)
        val j2 = jobId(2)
        val to = listOf("a".repeat(32))
        assertTrue(jobs.give(j1, to, 1_900_000_000L, payload))
        assertTrue(jobs.give(j2, to, 1_900_000_000L, byteArrayOf(1, 2, 3)))

        // Only one give starts at a time, to the 3 nearest non-self caching nodes.
        jobs.tick(1_000L)
        assertEquals(1, sent.size)
        val put = parse(sent[0])
        assertEquals("job_put", put.str("type"))
        assertEquals(j1, put.str("job"))
        assertEquals(700_000, put.str("size").toInt())
        assertEquals(listOf("c1", "c2", "c3"), put.getValue("nodes").jsonArray.map { it.jsonPrimitive.content })

        // job_go streams parts <= 32 768 bytes followed by job_end.
        jobs.handleMessage("job_go", buildJsonObject { put("job", j1) }, 1_100L)
        val assembled = ByteArrayOutputStream()
        var parts = 0
        for (i in 1 until sent.size - 1) {
            val p = parse(sent[i])
            assertEquals("job_part", p.str("type"))
            assertEquals(parts, p.str("n").toInt())
            val chunk = Base64.getDecoder().decode(p.str("data"))
            assertTrue(chunk.size in 1..JOB_PART_MAX)
            assembled.write(chunk)
            parts++
        }
        assertEquals("job_end", parse(sent.last()).str("type"))
        assertArrayEquals(payload, assembled.toByteArray())

        // While waiting for job_kept, j2 does not start.
        val countBeforeKept = sent.size
        jobs.tick(2_000L)
        assertEquals(countBeforeKept, sent.size)

        // job_kept fires callback and advances queue to j2.
        jobs.handleMessage("job_kept", buildJsonObject { put("job", j1) }, 2_100L)
        assertEquals(listOf(j1), kept)
        jobs.tick(2_200L)
        assertEquals("job_put", parse(sent.last()).str("type"))
        assertEquals(j2, parse(sent.last()).str("job"))
    }

    @Test
    fun limitValidationQueueCapAndTimeouts() {
        val sent = ArrayList<String>()
        val kept = ArrayList<String>()
        val refused = ArrayList<Pair<String, String>>()
        var caches = listOf(node("c1"), node("c2"))
        val jobs = MasterJobs(
            ownId = { ownId },
            getCaches = { caches },
            sendRaw = { sent.add(it); true },
            onKept = { kept.add(it) },
            onNo = { j, w -> refused.add(j to w) }
        )
        val to = listOf("b".repeat(32))
        assertFalse(jobs.give("not-hex", to, 100, byteArrayOf(1)))
        assertFalse(jobs.give(jobId(1), emptyList(), 100, byteArrayOf(1)))
        assertFalse(jobs.give(jobId(1), to, 100, ByteArray(0)))
        assertFalse(jobs.give(jobId(1), to, 100, ByteArray(JOB_DATA_MAX + 1)))
        caches = emptyList()
        assertFalse(jobs.give(jobId(1), to, 100, byteArrayOf(1)))

        // Queue cap is 8.
        caches = listOf(node("c1"), node("c2"))
        for (i in 1..8) assertTrue(jobs.give(jobId(i), to, 100, byteArrayOf(i.toByte())))
        assertFalse(jobs.give(jobId(9), to, 100, byteArrayOf(9)))

        // Refusal with `limit` during WAIT_GO clears active give and advances.
        jobs.tick(1_000L)
        jobs.handleMessage("job_no", buildJsonObject { put("job", jobId(1)); put("why", "limit") }, 1_100L)
        assertEquals(listOf(jobId(1) to "limit"), refused)
        assertTrue(kept.isEmpty())

        // During WAIT_KEPT with 2 nodes, first `full` waits; second `limit` clears.
        jobs.tick(1_200L)
        assertEquals(jobId(2), parse(sent.last()).str("job"))
        jobs.handleMessage("job_go", buildJsonObject { put("job", jobId(2)) }, 1_300L)
        jobs.handleMessage("job_no", buildJsonObject { put("job", jobId(2)); put("why", "full") }, 1_400L)
        assertEquals(1, refused.size)
        jobs.handleMessage("job_no", buildJsonObject { put("job", jobId(2)); put("why", "limit") }, 1_500L)
        assertEquals(jobId(2) to "limit", refused.last())

        // Timeout in WAIT_KEPT after 60 s clears active give.
        jobs.tick(1_600L)
        jobs.handleMessage("job_go", buildJsonObject { put("job", jobId(3)) }, 1_700L)
        val afterEnd = sent.size
        jobs.tick(61_699L)
        assertEquals(afterEnd, sent.size)
        jobs.tick(61_700L)
        assertEquals(jobId(4), parse(sent.last()).str("job"))
    }

    @Test
    fun take700KbSendsDoneSkipsRepeatAndHandlesErrors() {
        val sent = ArrayList<String>()
        val got = ArrayList<Pair<String, ByteArray>>()
        val dones = ArrayList<JsonObject>()
        val payload = ByteArray(700_000) { ((it * 17) and 0xFF).toByte() }
        val j1 = jobId(10)
        val j2 = jobId(11)
        val doneObj = """{"job":"$j1","by":"${"b".repeat(32)}","key":"","at":1,"sig":""}"""
        val jobs = MasterJobs(
            ownId = { ownId },
            getCaches = { listOf(node("c1")) },
            sendRaw = { sent.add(it); true },
            onDone = { dones.add(it) },
            deliver = { job, data, cb ->
                got.add(job to data)
                cb(listOf("a".repeat(32)) to doneObj)
            }
        )

        val listMsg = buildJsonObject {
            put("list", buildJsonArray {
                add(buildJsonObject { put("job", j1); put("size", payload.size) })
            })
        }
        jobs.handleMessage("jobs", listMsg, 1_000L)
        assertEquals("job_get", parse(sent.single()).str("type"))
        assertEquals(j1, parse(sent.single()).str("job"))

        for (frame in partFrames(j1, payload)) jobs.handleMessage("job_data", frame, 1_100L)
        assertEquals(1, got.size)
        assertEquals(j1, got[0].first)
        assertArrayEquals(payload, got[0].second)
        val doneSent = parse(sent.last())
        assertEquals("job_done", doneSent.str("type"))
        assertEquals(j1, doneSent.getValue("done").jsonObject.str("job"))

        // Second listing of same job is ignored.
        val countAfterDone = sent.size
        jobs.handleMessage("jobs", listMsg, 1_200L)
        assertEquals(countAfterDone, sent.size)

        // Incoming job_done forwarded to onDone.
        jobs.handleMessage("job_done", buildJsonObject { put("done", parse(doneObj)) }, 1_300L)
        assertEquals(1, dones.size)

        // Bad sequence triggers failure; reset requeues; 3rd failure drops job.
        val list2 = buildJsonObject {
            put("list", buildJsonArray { add(buildJsonObject { put("job", j2); put("size", 4) }) })
        }
        for (attempt in 1..3) {
            jobs.handleMessage("jobs", list2, 2_000L + attempt)
            jobs.handleMessage("job_data", buildJsonObject {
                put("job", j2); put("n", 5); put("data", "AAAA"); put("last", true)
            }, 2_100L + attempt)
            if (attempt < 3) jobs.reset()
        }
        assertEquals(3, sent.count { parse(it).str("type") == "job_get" && parse(it).str("job") == j2 })
        jobs.reset()
        jobs.tick(3_000L)
        assertEquals(3, sent.count { parse(it).str("type") == "job_get" && parse(it).str("job") == j2 })

        // gone=true removes immediately and starts next.
        val j3 = jobId(12)
        val j4 = jobId(13)
        jobs.handleMessage("jobs", buildJsonObject {
            put("list", buildJsonArray {
                add(buildJsonObject { put("job", j3); put("size", 4) })
                add(buildJsonObject { put("job", j4); put("size", 4) })
            })
        }, 4_000L)
        jobs.handleMessage("job_data", buildJsonObject { put("job", j3); put("gone", true) }, 4_100L)
        assertEquals(j4, parse(sent.last()).str("job"))
    }

    @Test
    fun masterHubWiresJobsEndToEnd() {
        val dir = Files.createTempDirectory("lo-hub-jobs").toFile()
        try {
            val kp = KeyPairGenerator.getInstance("EC").apply { initialize(ECGenParameterSpec("secp256r1")) }.generateKeyPair()
            val spki = kp.public.encoded
            val id = MessageDigest.getInstance("SHA-256").digest(spki).copyOf(16).joinToString("") { "%02x".format(it.toInt() and 0xFF) }
            val sign: (ByteArray) -> ByteArray = { msg ->
                Signature.getInstance("SHA256withECDSA").run { initSign(kp.private); update(msg); sign() }
            }
            val queue = ArrayDeque<() -> Unit>()
            val kept = ArrayList<String>()
            val received = ArrayList<Pair<String, ByteArray>>()
            val dones = ArrayList<JsonObject>()
            val j = jobId(42)
            val sent = ArrayList<String>()
            var feedFn: ((String) -> Unit)? = null
            val host = object : NetHost {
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
                override fun known() = emptyList<NetKnown>()
                override fun friendly(id: String) = false
                override fun blocked(id: String) = false
                override fun listed() = emptyList<NearbyDevice>()
                override fun nodes() = emptyList<String>()
                override fun link(id: String, name: String, user: String, socket: Socket) = Unit
                override fun incoming(socket: Socket, id: String) = Unit
                override fun met(id: String) = Unit
                override fun received(job: String, data: ByteArray): Pair<List<String>, String> {
                    synchronized(received) { received.add(job to data) }
                    return listOf("c".repeat(32)) to """{"job":"$job","by":"$id","key":"","at":1,"sig":""}"""
                }
                override fun done(json: JsonObject) { synchronized(dones) { dones.add(json) } }
                override fun kept(job: String) { synchronized(kept) { kept.add(job) } }
            }
            val hub = MasterHub(
                host = host,
                postToOwner = { synchronized(queue) { queue.addLast(it) } },
                transportMaker = { url, _, opened, msg, changed ->
                    object : MasterTransport {
                        override val url = url
                        override var open = false
                        override fun start() {
                            open = true
                            feedFn = { s -> msg(s.toByteArray(Charsets.UTF_8)) }
                            opened()
                        }
                        override fun reconnect() = Unit
                        override fun close() { open = false; changed() }
                        override fun send(text: ByteArray): Boolean { synchronized(sent) { sent.add(String(text)) }; return true }
                        override fun ping() = Unit
                    }
                },
                healthCheck = { true },
                listFetcher = { null },
                allowPrivate = true
            )
            fun drain() {
                while (true) {
                    val fn = synchronized(queue) { queue.removeFirstOrNull() } ?: break
                    fn()
                }
            }
            fun waitUntil(cond: () -> Boolean) {
                val end = System.currentTimeMillis() + 3_000
                while (System.currentTimeMillis() < end) {
                    drain()
                    if (cond()) return
                    Thread.sleep(10)
                }
                drain()
                assertTrue("timed out", cond())
            }
            val plan = masterPlan(foreground = true, wifi = true, metered = false, on = true)
            assertTrue(hub.serverAdd("lightsout://server?v=1&u=wss%3A%2F%2F127.0.0.1%3A9444").isSuccess)
            hub.start(1_000L)
            hub.tick(plan, 1_000L)
            waitUntil { feedFn != null }
            val feed = checkNotNull(feedFn)
            feed("""{"type":"nonce","master":"127-0-0-1","nonce":"${"a".repeat(64)}"}""")
            drain()
            feed("""{"type":"welcome","master":"127-0-0-1","region":"eu","role":"owner"}""")
            drain()
            feed("""{"type":"directory","source":{"id":"127-0-0-1","region":"eu"},"relays":[],"caches":[{"node_id":"c1","endpoint":"","region":"eu","capabilities":["cache_node"],"active_allocations":0,"reliability":99}]}""")
            drain()

            assertTrue(hub.give(j, listOf("d".repeat(32)), 1_900_000_000L, byteArrayOf(7, 8, 9)))
            hub.tick(plan, 1_100L)
            assertTrue(sent.any { it.contains(""""type":"job_put"""") && it.contains(j) })
            feed("""{"type":"job_go","job":"$j"}""")
            drain()
            assertTrue(sent.any { it.contains(""""type":"job_end"""") && it.contains(j) })
            feed("""{"type":"job_kept","job":"$j"}""")
            waitUntil { synchronized(kept) { kept == listOf(j) } }

            val jIn = jobId(43)
            feed("""{"type":"jobs","list":[{"job":"$jIn","size":3}]}""")
            drain()
            feed("""{"type":"job_data","job":"$jIn","n":0,"data":"AQID","last":true}""")
            waitUntil { synchronized(sent) { sent.any { it.contains(""""type":"job_done"""") && it.contains(jIn) } } }
            assertEquals(jIn, synchronized(received) { received.single().first })
            assertArrayEquals(byteArrayOf(1, 2, 3), synchronized(received) { received.single().second })

            feed("""{"type":"job_done","done":{"job":"$j","by":"$id","key":"","at":1,"sig":""}}""")
            waitUntil { synchronized(dones) { dones.size == 1 } }
            hub.stop()
        } finally {
            dir.deleteRecursively()
        }
    }
}
