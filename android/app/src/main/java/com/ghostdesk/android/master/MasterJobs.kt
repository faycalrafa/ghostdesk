package com.ghostdesk.android.master

import java.io.ByteArrayOutputStream
import java.util.Base64
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.booleanOrNull
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.intOrNull
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put

/* Sealed job giving and taking through a master server (contract R19), mirroring linux/src/net/gd_dir_jobs.c. */

internal const val JOB_DATA_MAX = 1_200_000
internal const val JOB_PART_MAX = 32_768
internal const val JOB_NODES_MAX = 3
internal const val JOB_TO_MAX = 64
internal const val JOB_GIVER_BYTES_MAX = 5L * 1024 * 1024
internal const val JOB_GIVER_COUNT_MAX = 200
internal const val JOB_KEEP_S = 48 * 3600L

private const val GIVE_Q_MAX = 8
private const val TAKEN_MAX = 256
private const val TAKE_Q_MAX = 64
private const val TAKE_TRIES_MAX = 3
private const val GO_WAIT_MS = 10_000L
private const val KEPT_WAIT_MS = 60_000L

internal class MasterJobs(
    private val ownId: () -> String,
    private val getCaches: () -> List<DirNode>,
    private val sendRaw: (String) -> Boolean,
    private val onKept: (String) -> Unit = {},
    private val onDone: (JsonObject) -> Unit = {},
    private val onNo: (String, String) -> Unit = { _, _ -> },
    private val hasRoom: () -> Boolean = { true },
    private val deliver: (String, ByteArray, (Pair<List<String>, String>?) -> Unit) -> Unit = { _, _, cb -> cb(null) }
) {
    private enum class GivePhase { IDLE, WAIT_GO, SENDING, WAIT_KEPT }

    private class GiveReq(val job: String, val to: List<String>, val tillS: Long, val data: ByteArray)

    private class TakeEntry(val job: String, val size: Long, var tries: Int = 0, var failedConn: Boolean = false)

    private val queueLock = Any()
    private val giveQueue = ArrayDeque<GiveReq>()
    private var givePhase = GivePhase.IDLE
    private var active: GiveReq? = null
    private var activeSent = 0
    private var activeNextN = 0
    private var activeNodes = 0
    private var activeReplies = 0
    private var giveDeadlineMs = 0L

    private val taken = ArrayDeque<String>()
    private val takeQueue = ArrayList<TakeEntry>()
    private var takeActive = false
    private var takeDelivering = false
    private var takeGen = 0
    private var takeJob = ""
    private var takeExpected = 0L
    private var takeNextN = 0
    private var takeOut = ByteArrayOutputStream()

    private fun pickNodes(caches: List<DirNode>): List<String> {
        val self = ownId()
        return caches.asSequence().map { it.id }.filter { it.isNotEmpty() && it != self }.distinct().take(JOB_NODES_MAX).toList()
    }

    private fun giveClear() {
        active = null
        activeSent = 0
        activeNextN = 0
        activeNodes = 0
        activeReplies = 0
        giveDeadlineMs = 0L
        givePhase = GivePhase.IDLE
    }

    private fun takeClear() {
        takeActive = false
        takeDelivering = false
        takeJob = ""
        takeExpected = 0L
        takeNextN = 0
        takeOut = ByteArrayOutputStream()
    }

    fun reset() {
        synchronized(queueLock) { giveQueue.clear() }
        giveClear()
        takeGen++
        takeClear()
        takeQueue.forEach { it.failedConn = false }
    }

    /** Queues a sealed job for the 3 nearest caching nodes other than this device (R19). */
    fun give(
        job: String,
        to: List<String>,
        tillS: Long,
        data: ByteArray,
        caches: List<DirNode> = getCaches()
    ): Boolean {
        if (!isHex64(job) || to.isEmpty() || to.size > JOB_TO_MAX || data.isEmpty() || data.size > JOB_DATA_MAX) return false
        if (pickNodes(caches).isEmpty()) return false
        val copy = data.copyOf()
        val req = GiveReq(job, to.toList(), tillS, copy)
        synchronized(queueLock) {
            if (giveQueue.size >= GIVE_Q_MAX) return false
            giveQueue.addLast(req)
        }
        return true
    }

    fun tick(nowMs: Long) {
        if ((givePhase == GivePhase.WAIT_GO || givePhase == GivePhase.WAIT_KEPT) && nowMs >= giveDeadlineMs) {
            giveClear()
        }
        if (givePhase == GivePhase.IDLE) {
            val next = synchronized(queueLock) { giveQueue.removeFirstOrNull() }
            if (next != null) startGive(next, nowMs)
        }
        if (givePhase == GivePhase.SENDING) sendParts(nowMs)
        startNextTake()
    }

    private fun startGive(req: GiveReq, nowMs: Long) {
        val nodes = pickNodes(getCaches())
        if (nodes.isEmpty()) return
        val json = buildJsonObject {
            put("type", "job_put")
            put("job", req.job)
            put("to", buildJsonArray { req.to.forEach { add(JsonPrimitive(it)) } })
            put("till", req.tillS)
            put("size", req.data.size)
            put("nodes", buildJsonArray { nodes.forEach { add(JsonPrimitive(it)) } })
        }.toString()
        if (sendRaw(json)) {
            active = req
            activeNodes = nodes.size
            activeReplies = 0
            activeSent = 0
            activeNextN = 0
            giveDeadlineMs = nowMs + GO_WAIT_MS
            givePhase = GivePhase.WAIT_GO
        }
    }

    private fun sendParts(nowMs: Long) {
        val req = active ?: return
        val enc = Base64.getEncoder()
        while (givePhase == GivePhase.SENDING && hasRoom()) {
            if (activeSent >= req.data.size) {
                val endJson = buildJsonObject {
                    put("type", "job_end")
                    put("job", req.job)
                }.toString()
                if (sendRaw(endJson)) {
                    givePhase = GivePhase.WAIT_KEPT
                    giveDeadlineMs = nowMs + KEPT_WAIT_MS
                }
                break
            }
            val chunk = minOf(req.data.size - activeSent, JOB_PART_MAX)
            val slice = req.data.copyOfRange(activeSent, activeSent + chunk)
            val partJson = buildJsonObject {
                put("type", "job_part")
                put("job", req.job)
                put("n", activeNextN)
                put("data", enc.encodeToString(slice))
            }.toString()
            if (!sendRaw(partJson)) break
            activeSent += chunk
            activeNextN++
        }
    }

    private fun wasTaken(job: String): Boolean = taken.contains(job)

    private fun markTaken(job: String) {
        if (wasTaken(job)) return
        if (taken.size >= TAKEN_MAX) taken.removeFirst()
        taken.addLast(job)
    }

    private fun takeQueueRemove(job: String) {
        takeQueue.removeAll { it.job == job }
    }

    private fun startNextTake() {
        if (takeActive) return
        val next = takeQueue.firstOrNull { !it.failedConn && it.tries < TAKE_TRIES_MAX } ?: return
        val req = buildJsonObject {
            put("type", "job_get")
            put("job", next.job)
        }.toString()
        if (sendRaw(req)) {
            takeActive = true
            takeDelivering = false
            takeJob = next.job
            takeExpected = next.size
            takeNextN = 0
            takeOut = ByteArrayOutputStream()
        }
    }

    private fun takeFail(removeNow: Boolean) {
        val job = takeJob
        takeClear()
        if (removeNow) {
            takeQueueRemove(job)
        } else {
            val entry = takeQueue.firstOrNull { it.job == job }
            if (entry != null) {
                entry.failedConn = true
                entry.tries++
                if (entry.tries >= TAKE_TRIES_MAX) takeQueueRemove(job)
            }
        }
        startNextTake()
    }

    private fun onJobsList(msg: JsonObject) {
        val list = msg["list"] as? JsonArray ?: return
        for (el in list) {
            val obj = el as? JsonObject ?: continue
            val job = obj["job"]?.let { (it as? JsonPrimitive)?.takeIf(JsonPrimitive::isString)?.content }.orEmpty()
            val sz = (obj["size"] as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull ?: 0L
            if (!isHex64(job) || sz < 0L || sz > JOB_DATA_MAX.toLong() || wasTaken(job)) continue
            if (takeActive && takeJob == job) continue
            if (takeQueue.none { it.job == job } && takeQueue.size < TAKE_Q_MAX) {
                takeQueue.add(TakeEntry(job, sz))
            }
        }
        startNextTake()
    }

    private fun decodePart(b64: String): ByteArray? {
        if (b64.length % 4 != 0) return null
        if (b64.isEmpty()) return ByteArray(0)
        val raw = runCatching { Base64.getDecoder().decode(b64) }.getOrNull() ?: return null
        return if (raw.size <= JOB_PART_MAX) raw else null
    }

    private fun onJobData(msg: JsonObject) {
        if (!takeActive || takeDelivering) return
        val job = (msg["job"] as? JsonPrimitive)?.takeIf(JsonPrimitive::isString)?.content.orEmpty()
        if (job != takeJob) return
        if ((msg["gone"] as? JsonPrimitive)?.booleanOrNull == true) {
            takeFail(removeNow = true)
            return
        }
        val n = (msg["n"] as? JsonPrimitive)?.takeIf { !it.isString }?.intOrNull
        val b64 = (msg["data"] as? JsonPrimitive)?.takeIf(JsonPrimitive::isString)?.content
        val part = if (n == takeNextN && b64 != null) decodePart(b64) else null
        if (part == null || takeOut.size() + part.size > JOB_DATA_MAX ||
            (takeExpected > 0L && (takeOut.size() + part.size).toLong() > takeExpected)
        ) {
            takeFail(removeNow = false)
            return
        }
        if (part.isNotEmpty()) takeOut.write(part)
        takeNextN++
        if ((msg["last"] as? JsonPrimitive)?.booleanOrNull != true) return
        if (takeExpected > 0L && takeOut.size().toLong() != takeExpected) {
            takeFail(removeNow = false)
            return
        }
        val bytes = takeOut.toByteArray()
        val gen = takeGen
        takeDelivering = true
        deliver(job, bytes) { res ->
            if (gen != takeGen) return@deliver
            if (res == null) {
                takeFail(removeNow = false)
                return@deliver
            }
            markTaken(job)
            takeQueueRemove(job)
            val doneJson = res.second
            if (doneJson.startsWith('{')) sendRaw("""{"type":"job_done","done":$doneJson}""")
            takeClear()
            startNextTake()
        }
    }

    /** Handles R19 job messages from the source master; returns true if consumed. */
    fun handleMessage(type: String, msg: JsonObject, nowMs: Long): Boolean {
        val job = (msg["job"] as? JsonPrimitive)?.takeIf(JsonPrimitive::isString)?.content.orEmpty()
        return when (type) {
            "job_go" -> {
                if (givePhase == GivePhase.WAIT_GO && job == active?.job) {
                    givePhase = GivePhase.SENDING
                    sendParts(nowMs)
                }
                true
            }
            "job_kept" -> {
                if (givePhase == GivePhase.WAIT_KEPT && job == active?.job) {
                    val keptJob = active!!.job
                    giveClear()
                    onKept(keptJob)
                }
                true
            }
            "job_no" -> {
                if ((givePhase == GivePhase.WAIT_GO || givePhase == GivePhase.WAIT_KEPT) && job == active?.job) {
                    val why = (msg["why"] as? JsonPrimitive)?.takeIf(JsonPrimitive::isString)?.content.orEmpty()
                    if (givePhase == GivePhase.WAIT_GO || why == "done" || ++activeReplies >= activeNodes) {
                        giveClear()
                        onNo(job, why)
                    }
                }
                true
            }
            "job_done" -> {
                val done = msg["done"] as? JsonObject
                if (done != null) onDone(done)
                true
            }
            "jobs" -> {
                onJobsList(msg)
                true
            }
            "job_data" -> {
                onJobData(msg)
                true
            }
            else -> false
        }
    }
}
