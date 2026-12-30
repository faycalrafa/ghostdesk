package com.ghostdesk.android.master

import com.ghostdesk.android.reach.NetHost
import com.ghostdesk.android.reach.NetKind
import com.ghostdesk.android.reach.ReachNative
import com.ghostdesk.android.reach.RelayClient
import java.security.SecureRandom
import java.util.concurrent.CompletableFuture
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.intOrNull
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive

/* Master source + up to 2 further servers, directory ranking, listen/post and server commands (R16, R22, R23). */

private const val POSTS_MAX = 2
private const val PRIVATE_RETRY_MS = 60 * 60_000L
private const val RETRY_MS = 30_000L
private const val EARLIER_MS = 10 * 60_000L
private const val SHORT_WELCOME_MS = 60_000L
private const val FETCH_FIRST_MS = 60_000L
private const val FETCH_EVERY_MS = 24 * 60 * 60_000L
private const val FETCH_NONE_MS = 10 * 60_000L
private const val PEOPLE_EVERY_MS = 10_000L
private const val PROBE_GAP_MS = 100L
private const val CMD_WAIT_MS = 5_000L
private const val RANK_TRIES = 3

internal class MasterHub(
    private val host: NetHost,
    private val postToOwner: (() -> Unit) -> Unit,
    private val sendUdp: (ByteArray, ByteArray) -> Unit = { _, _ -> },
    private val onPosted: (ByteArray) -> Unit = {},
    private val ownKeyHex: () -> String? = { null },
    private val transportMaker: MasterTransportMaker = { url, ping, opened, message, changed ->
        RelayMasterTransport(RelayClient(url, ping, { opened() }, message, changed))
    },
    private val healthCheck: (String) -> Boolean = { apiUrl ->
        fetchHttps("$apiUrl/healthz", 4096)?.let { body ->
            runCatching { Json.parseToJsonElement(body).jsonObject["status"]?.jsonPrimitive?.content == "ok" }
                .getOrDefault(false)
        } ?: false
    },
    private val listFetcher: () -> String? = { fetchHttps(MASTERS_URL, MASTERS_FILE_MAX) },
    private val allowPrivate: Boolean = host.testServers != null,
    private val builtinJson: () -> String? = { null },
    private val zonesTable: () -> String? = { null },
    private val clock: () -> Long = { System.nanoTime() / 1_000_000 }
) {
    private class Slot(var entry: ServerEntry) {
        var priv = false; var up = false; var retryAt = 0L; var role = ""; var limitTill = -1L
        var needPeople = false; var lastPeopleMs = 0L; var lastPeopleHash = 0
    }
    private class PendingCmd(val url: String, val expectType: String, val future: CompletableFuture<Result<String>>)
    private class ProbeRun(
        val relays: List<DirNode>, val caches: List<DirNode>,
        val rRank: Long, val cRank: Long, var triesSent: Int = 0, var nextTryMs: Long = 0L
    )

    private val lock = Any()
    private val random = SecureRandom()
    private val _state = MutableStateFlow(MasterState())
    val state: StateFlow<MasterState> = _state.asStateFlow()

    private val slots = ArrayList<Slot>()
    private var ordered = emptyList<MasterEntry>()
    private var tier1: String? = null
    private var tier2: String? = null
    private var place: Pair<Int, Int>? = null
    private var plan = MasterPlan(false)
    private var source: MasterLink? = null
    private var sourceIdx = -1
    private var checkingIdx = -1
    private var checkingUrl = ""
    private var retrySourceMs = 0L
    private var earlierMs = 0L
    private var fetchMs = 0L
    private var fetching = false
    private var relays = emptyList<DirNode>()
    private var caches = emptyList<DirNode>()
    private var probe: ProbeRun? = null
    private val extras = arrayOfNulls<MasterLink>(POSTS_MAX)
    private val extraRetry = LongArray(POSTS_MAX)
    private var pendingCmd: PendingCmd? = null
    private var loaded = false
    private val jobWorker by lazy {
        java.util.concurrent.Executors.newSingleThreadExecutor { Thread(it, "master-jobs").apply { isDaemon = true } }
    }
    var onLimit: (RelayLimit) -> Unit = {}; internal val turn = MasterTurn { limit -> onLimit(limit) }
    val relayLimit: StateFlow<RelayLimit> get() = turn.limitState
    private val jobs = MasterJobs(
        ownId = host::id,
        getCaches = { synchronized(lock) { caches } },
        sendRaw = { json -> synchronized(lock) { source?.takeIf { it.ready }?.send(json) == true } },
        onKept = { job -> jobWorker.execute { runCatching { host.kept(job) } } },
        onDone = { done -> jobWorker.execute { runCatching { host.done(done) } } },
        deliver = { job, data, reply ->
            jobWorker.execute {
                val res = runCatching { host.received(job, data) }.getOrNull()
                postToOwner { reply(res) }
            }
        }
    )

    fun turnCredentials(nowMs: Long = clock()): List<TurnCred> = synchronized(lock) { turn.credentials(nowMs) }
    fun wantTurn(nowMs: Long = clock()) = synchronized(lock) { source?.takeIf { it.ready }?.also { if (turn.listDue(nowMs)) it.send(buildDirectory(place)) }?.let { turn.want(relays, nowMs, it::send) } }
    fun forgetTurn(credential: String) = synchronized(lock) { turn.forget(credential) }
    fun hasTurnRelay(): Boolean = synchronized(lock) { relays.any { "turn" in it.capabilities } }
    fun connected(): Boolean = synchronized(lock) { source?.ready == true || extras.any { it?.ready == true } }
    fun give(job: String, to: List<String>, tillS: Long, data: ByteArray): Boolean = synchronized(lock) { source?.ready == true && jobs.give(job, to, tillS, data, caches) }

    private fun ensureLoaded() {
        if (loaded) return
        loaded = true
        slots.clear()
        loadServers(host.dir).forEach { slots.add(Slot(it)) }
        tier1 = builtinJson()
        tier2 = readMastersCache(host.dir)
        place = lookupZonePlace(zonesTable())
        rebuildOrder()
    }

    private fun rebuildOrder() { ordered = orderMasters(slots.map { it.entry }, tier1, tier2) }
    private fun save() = saveServers(host.dir, slots.map { it.entry })

    fun start(nowMs: Long) = synchronized(lock) {
        ensureLoaded()
        fetchMs = nowMs + if (ordered.isEmpty()) 0L else FETCH_FIRST_MS
        earlierMs = nowMs + EARLIER_MS
    }

    fun stop() = synchronized(lock) {
        dropSource(0)
        for (i in extras.indices) dropExtra(i, 0)
        pendingCmd?.future?.complete(Result.failure(IllegalStateException("Stopped")))
        pendingCmd = null
        publish()
    }

    fun reconnect() = synchronized(lock) {
        source?.reconnect()
        extras.forEach { it?.reconnect() }
    }

    fun tick(next: MasterPlan, nowMs: Long) {
        val ready = synchronized(lock) {
            ensureLoaded()
            if (next != plan) {
                plan = next
                if (!plan.on) { stop(); return }
                while (extras.count { it != null } > plan.extra) {
                    extras.indexOfLast { it != null }.takeIf { it >= 0 }?.let { dropExtra(it, 0) }
                }
                if (!plan.probe) clearProbe()
            }
            if (!plan.on) return
            tickFetch(nowMs)
            tickSource(nowMs)
            tickExtras(nowMs)
            tickProbe(nowMs)
            tickPeople(nowMs)
            publish()
            source?.ready == true
        }
        if (ready) jobs.tick(nowMs)
    }

    private fun tickFetch(nowMs: Long) {
        if (fetching || nowMs < fetchMs || (ordered.isNotEmpty() && nowMs < FETCH_FIRST_MS)) return
        fetching = true
        fetchMs = nowMs + if (ordered.isEmpty()) FETCH_NONE_MS else FETCH_EVERY_MS
        thread(name = "master-fetch", isDaemon = true) {
            val body = runCatching { listFetcher() }.getOrNull()
            postToOwner {
                synchronized(lock) {
                    fetching = false
                    if (body != null && keepMasters(host.dir, body)) { tier2 = body; rebuildOrder() }
                }
            }
        }
    }

    private fun tickSource(nowMs: Long) {
        val cur = source
        if (cur != null) {
            if (!cur.ready && nowMs - cur.beganMs >= MASTER_HANDSHAKE_MS) {
                val n = sourceIdx + 1; dropSource(nowMs + RETRY_MS); tryStartSource(n, nowMs); return
            }
            if (cur.ready && nowMs - cur.heardMs >= MASTER_SILENT_MS) {
                val n = if (nowMs - cur.welcomeMs < SHORT_WELCOME_MS) sourceIdx + 1 else 0
                dropSource(nowMs + RETRY_MS); tryStartSource(n, nowMs); return
            }
            if (cur.ready && nowMs - cur.pingedMs >= plan.pingMs) cur.sendPing(nowMs)
            if (cur.ready && sourceIdx > 0 && nowMs >= earlierMs && checkingIdx < 0) {
                earlierMs = nowMs + EARLIER_MS
                val better = ordered.indices.firstOrNull { it < sourceIdx && !isPrivate(ordered[it].signalUrl, nowMs) }
                if (better != null) startHealth(ordered[better], better, nowMs)
            }
            return
        }
        if (checkingIdx < 0 && nowMs >= retrySourceMs) tryStartSource(0, nowMs)
    }

    private fun tryStartSource(fromIdx: Int, nowMs: Long) {
        val idx = (fromIdx until ordered.size).firstOrNull { !isPrivate(ordered[it].signalUrl, nowMs) }
        if (idx == null) retrySourceMs = nowMs + RETRY_MS else startHealth(ordered[idx], idx, nowMs)
    }

    private fun startHealth(entry: MasterEntry, idx: Int, nowMs: Long) {
        checkingIdx = idx; checkingUrl = entry.signalUrl
        thread(name = "master-health", isDaemon = true) {
            val ok = runCatching { healthCheck(entry.apiUrl) }.getOrDefault(false)
            postToOwner {
                synchronized(lock) {
                    if (checkingIdx != idx || checkingUrl != entry.signalUrl) return@synchronized
                    checkingIdx = -1; checkingUrl = ""
                    if (!plan.on) return@synchronized
                    if (!ok) { tryStartSource(idx + 1, nowMs); return@synchronized }
                    if (source != null) dropSource(0)
                    extras.indices.filter { extras[it]?.entry?.signalUrl == entry.signalUrl }.forEach { dropExtra(it, 0) }
                    sourceIdx = idx
                    source = makeLink(entry).also { it.start(nowMs) }
                }
            }
        }
    }

    private fun tickExtras(nowMs: Long) {
        val srcUrl = source?.entry?.signalUrl
        for (i in 0 until plan.extra) {
            val cur = extras[i]
            if (cur != null) {
                if (srcUrl != null && cur.entry.signalUrl == srcUrl) dropExtra(i, 0)
                else if (!cur.ready && nowMs - cur.beganMs >= MASTER_HANDSHAKE_MS) dropExtra(i, nowMs + RETRY_MS)
                else if (cur.ready && nowMs - cur.heardMs >= MASTER_SILENT_MS) dropExtra(i, nowMs + RETRY_MS)
                else if (cur.ready && nowMs - cur.pingedMs >= plan.pingMs) cur.sendPing(nowMs)
            } else if (nowMs >= extraRetry[i]) {
                val cand = ordered.firstOrNull { m ->
                    !isPrivate(m.signalUrl, nowMs) && m.signalUrl != srcUrl && m.signalUrl != checkingUrl &&
                        (source != null || checkingIdx < 0) &&
                        extras.none { it?.entry?.signalUrl == m.signalUrl }
                }
                if (cand != null) extras[i] = makeLink(cand).also { it.start(nowMs) }
            }
        }
    }

    private fun makeLink(entry: MasterEntry) = MasterLink(
        entry = entry, deviceId = host.id(), publicKeySpki = host.publicKey(), sign = host::sign,
        enterCode = { synchronized(lock) { slotByUrl(entry.signalUrl)?.entry?.code.orEmpty() } },
        pingMs = { plan.pingMs }, maker = transportMaker,
        onEvent = { link, ev -> postToOwner { handleEvent(link, ev, clock()) } }, clock = clock
    )

    private fun handleEvent(link: MasterLink, ev: MasterLink.Event, nowMs: Long) {
        val isSource = synchronized(lock) { link === source }
        val extraIdx = synchronized(lock) { extras.indexOfFirst { it === link } }
        if (!isSource && extraIdx < 0) return
        when (ev) {
            is MasterLink.Event.Welcome -> synchronized(lock) {
                slotByUrl(link.entry.signalUrl)?.let { s ->
                    s.priv = false; s.retryAt = 0; s.up = true; s.role = link.role
                    if (s.limitTill > 0L && System.currentTimeMillis() / 1000 >= s.limitTill) s.limitTill = -1L
                    val reg = if (isMasterSlug(link.region)) link.region else s.entry.region
                    if (s.entry.code.isNotEmpty() || reg != s.entry.region) {
                        s.entry = s.entry.copy(code = "", region = reg); save()
                    }
                    if (link.role == "owner" || link.role == "own") s.needPeople = true
                }
                ownKeyHex()?.let { key -> buildListen(key)?.let(link::send) }
                if (isSource) link.send(buildDirectory(place))
                publish()
            }
            is MasterLink.Event.Denied -> synchronized(lock) {
                slotByUrl(link.entry.signalUrl)?.let { it.priv = true; it.up = false; it.retryAt = nowMs + PRIVATE_RETRY_MS }
                if (isSource) { val n = sourceIdx + 1; dropSource(0); tryStartSource(n, nowMs) }
                else dropExtra(extraIdx, nowMs + 5_000L)
                publish()
            }
            is MasterLink.Event.Failed -> synchronized(lock) {
                if (isSource) {
                    val n = if (link.ready && nowMs - link.welcomeMs >= SHORT_WELCOME_MS) 0 else sourceIdx + 1
                    dropSource(0); tryStartSource(n, nowMs)
                } else dropExtra(extraIdx, nowMs + RETRY_MS)
                publish()
            }
            is MasterLink.Event.Message -> handleMessage(link, isSource, ev, nowMs)
        }
    }

    private fun handleMessage(link: MasterLink, isSource: Boolean, msg: MasterLink.Event.Message, nowMs: Long) {
        when (msg.type) {
            "posted" -> decodePostData(msg.json["data"]?.jsonPrimitive?.content.orEmpty())?.let(onPosted)
            "directory" -> if (isSource) synchronized(lock) { onDirectory(msg.json, nowMs) }
            "probe_ok" -> if (isSource) synchronized(lock) {
                val p = probe ?: return@synchronized
                val id = msg.json["node_id"]?.jsonPrimitive?.content.orEmpty()
                val n = msg.json["n"]?.jsonPrimitive?.intOrNull ?: return@synchronized
                val idx = p.caches.indexOfFirst { it.id == id }
                if (idx >= 0 && n in 0 until RANK_TRIES) ReachNative.rankNumber(p.cRank, idx, n, nowMs)
                maybeFinishProbe(nowMs)
            }
            "people", "invite", "error" -> synchronized(lock) {
                val cmd = pendingCmd ?: return@synchronized
                if (cmd.url != link.entry.signalUrl || (msg.type != cmd.expectType && msg.type != "error")) return@synchronized
                pendingCmd = null
                if (msg.type == "error") cmd.future.complete(Result.failure(
                    IllegalStateException(msg.json["error"]?.jsonPrimitive?.content ?: "Refused.")
                )) else cmd.future.complete(Result.success(msg.raw))
            }
            else -> if (isSource) {
                if (turn.handleMessage(msg.type, msg.json, nowMs)) { if (msg.type == "limit") markLimit(link.entry.signalUrl) }
                else jobs.handleMessage(msg.type, msg.json, nowMs)
            }
        }
    }

    private fun onDirectory(msg: JsonObject, nowMs: Long) {
        val myId = host.id()
        val r = parseDirNodes(msg["relays"], myId, needEndpoint = true)
        val c = parseDirNodes(msg["caches"], myId, needEndpoint = false)
        if (!plan.probe || !ReachNative.available || (r.isEmpty() && c.isEmpty())) {
            relays = r; caches = c; publish(); return
        }
        clearProbe()
        val rAddrs = ByteArray(r.size * 6)
        r.forEachIndexed { i, n -> parseEndpoint(n.endpoint)?.copyInto(rAddrs, i * 6) }
        val rRank = ReachNative.rankNew(Array(r.size) { r[it].id }, rAddrs, IntArray(r.size) { r[it].activeAllocations })
        val cRank = ReachNative.rankNew(Array(c.size) { c[it].id }, null, IntArray(c.size) { c[it].activeAllocations })
        probe = ProbeRun(r, c, rRank, cRank, nextTryMs = nowMs)
        tickProbe(nowMs)
    }

    private fun tickProbe(nowMs: Long) {
        val p = probe ?: return
        if (p.triesSent < RANK_TRIES && nowMs >= p.nextTryMs) {
            val k = p.triesSent++
            p.nextTryMs = nowMs + PROBE_GAP_MS
            for (i in p.relays.indices) {
                val pkt = ReachNative.rankRequest(p.rRank, i, k, ByteArray(12).also(random::nextBytes), nowMs) ?: continue
                parseEndpoint(p.relays[i].endpoint)?.let { sendUdp(it, pkt) }
            }
            for (i in p.caches.indices) {
                ReachNative.rankMarkSent(p.cRank, i, k, nowMs)
                source?.send(buildProbe(p.caches[i].id, k))
            }
        }
        maybeFinishProbe(nowMs)
    }

    fun onUdp(from: ByteArray, data: ByteArray, nowMs: Long): Boolean = synchronized(lock) {
        val p = probe ?: return@synchronized false
        val matched = p.rRank != 0L && ReachNative.rankAnswer(p.rRank, data, from, nowMs)
        if (matched) maybeFinishProbe(nowMs)
        matched
    }

    private fun maybeFinishProbe(nowMs: Long) {
        val p = probe ?: return
        if (p.triesSent < RANK_TRIES) return
        if ((p.rRank != 0L && !ReachNative.rankOver(p.rRank, nowMs)) ||
            (p.cRank != 0L && !ReachNative.rankOver(p.cRank, nowMs))
        ) return
        relays = applySort(p.rRank, p.relays)
        caches = applySort(p.cRank, p.caches)
        clearProbe(); publish()
    }

    private fun applySort(handle: Long, nodes: List<DirNode>): List<DirNode> {
        if (handle == 0L || nodes.isEmpty()) return nodes
        val ids = Array(nodes.size) { "" }
        val med = ReachNative.rankSort(handle, ids) ?: return nodes
        val byId = nodes.associateBy { it.id }
        return ids.mapIndexedNotNull { i, id -> byId[id]?.copy(rtt = med.getOrElse(i) { -1 }) }
    }

    private fun clearProbe() {
        probe?.let { if (it.rRank != 0L) ReachNative.rankFree(it.rRank); if (it.cRank != 0L) ReachNative.rankFree(it.cRank) }
        probe = null
    }

    private fun tickPeople(nowMs: Long) {
        val ready = listOfNotNull(source, *extras).filter { it.ready }
        if (ready.isEmpty()) return
        val known = host.known()
        val own = (listOf(host.id()) + known.filter { it.kind == NetKind.OWN }.map { it.id }).distinct().sorted().take(64)
        val friends = known.filter { it.kind == NetKind.FRIEND }.map { it.id }.distinct().sorted().take(512)
        for (link in ready) {
            val s = slotByUrl(link.entry.signalUrl) ?: continue
            if (!s.up || (s.role != "owner" && s.role != "own")) continue
            if (s.lastPeopleMs != 0L && nowMs - s.lastPeopleMs < PEOPLE_EVERY_MS) continue
            val frList = if (s.entry.friends) friends else emptyList()
            val hash = own.hashCode() * 31 + frList.hashCode()
            if (!s.needPeople && hash == s.lastPeopleHash) continue
            if (link.send(buildPeopleSet(own, frList))) { s.needPeople = false; s.lastPeopleMs = nowMs; s.lastPeopleHash = hash }
        }
    }

    /** Posts a sealed knock/here/ways payload to every connected server (R23). */
    fun post(toKey: ByteArray, data: ByteArray): Boolean {
        val hex = toKey.joinToString("") { "%02x".format(it.toInt() and 0xFF) }
        val json = buildPost(hex, data) ?: return false
        return synchronized(lock) { listOfNotNull(source, *extras).count { it.ready && it.send(json) } > 0 }
    }

    fun serverAdd(link: String): Result<String> {
        val e = parseServerLink(link, allowPrivate) ?: return Result.failure(IllegalArgumentException("Invalid or private server link."))
        synchronized(lock) {
            ensureLoaded()
            val cur = slotByUrl(e.signalUrl)
            if (cur != null) {
                cur.priv = false; cur.retryAt = 0; cur.limitTill = -1L
                cur.entry = cur.entry.copy(by = "", code = e.code.ifEmpty { cur.entry.code })
            } else if (slots.size >= SERVERS_MAX) {
                return Result.failure(IllegalStateException("At most 8 servers are supported."))
            } else slots.add(Slot(e))
            save(); rebuildOrder(); publish()
        }
        return Result.success(e.id)
    }

    fun serverRemove(id: String): Boolean = synchronized(lock) {
        ensureLoaded(); slots.removeAll { it.entry.id == id }.also { if (it) { save(); rebuildOrder(); publish() } }
    }

    fun serverFriends(id: String, on: Boolean): Boolean = synchronized(lock) {
        ensureLoaded()
        val s = slots.find { it.entry.id == id && it.entry.by.isEmpty() } ?: return false
        s.entry = s.entry.copy(friends = on); s.needPeople = true; s.lastPeopleMs = 0
        save(); publish(); true
    }

    fun sharedServers(): List<ServerEntry> = synchronized(lock) { ensureLoaded(); slots.filter { it.entry.by.isEmpty() && it.entry.friends && isServerOwnerRole(it.role) }.map { it.entry }.take(2) }
    fun setFriendServers(person: String, list: List<ServerEntry>) = synchronized(lock) {
        ensureLoaded()
        val before = slots.size
        slots.removeAll { it.entry.by == person }
        var added = 0
        for (e in list) {
            if (added >= 2 || slots.size >= SERVERS_MAX) break
            if (!validSignalUrl(e.signalUrl) || !validApiUrl(e.apiUrl)) continue
            if ((!allowPrivate && (isPrivateHost(e.signalUrl) || isPrivateHost(e.apiUrl))) || slots.any { it.entry.signalUrl == e.signalUrl }) continue
            slots.add(Slot(e.copy(id = serverId(e.signalUrl), by = person, code = "", friends = false))); added++
        }
        if (before != slots.size || added > 0) { save(); rebuildOrder(); publish() }
    }

    fun pruneFriends(validPersons: Set<String>) = synchronized(lock) {
        ensureLoaded()
        if (slots.removeAll { it.entry.by.isNotEmpty() && it.entry.by !in validPersons }) { save(); rebuildOrder(); publish() }
    }

    fun serverCmd(id: String, json: String, expectType: String?): Result<String> {
        val future = CompletableFuture<Result<String>>()
        val link = synchronized(lock) {
            val s = slots.find { it.entry.id == id } ?: return Result.failure(IllegalArgumentException("Server not found."))
            val target = listOfNotNull(source, *extras).firstOrNull { it.ready && it.entry.signalUrl == s.entry.signalUrl }
                ?: return Result.failure(IllegalStateException("Server is not connected."))
            if (expectType != null) pendingCmd = PendingCmd(target.entry.signalUrl, expectType, future)
            target
        }
        if (!link.send(json)) {
            if (expectType != null) synchronized(lock) { pendingCmd = null }
            return Result.failure(IllegalStateException("Server is not connected."))
        }
        if (expectType == null) return Result.success("{}")
        return runCatching { future.get(CMD_WAIT_MS, TimeUnit.MILLISECONDS) }.getOrElse {
            synchronized(lock) { if (pendingCmd?.future === future) pendingCmd = null }
            Result.failure(IllegalStateException("Server did not answer."))
        }
    }

    private fun slotByUrl(url: String) = slots.find { it.entry.signalUrl == url }
    private fun isPrivate(url: String, nowMs: Long) = slotByUrl(url)?.let { it.priv && nowMs < it.retryAt } == true
    private fun dropSource(retryAt: Long) {
        source?.let { l -> slotByUrl(l.entry.signalUrl)?.up = false; l.close() }
        source = null; sourceIdx = -1; retrySourceMs = retryAt; clearProbe()
        turn.reset(); jobs.reset()
    }
    private fun markLimit(url: String) = synchronized(lock) {
        if (isMonthLimit(turn.lastLimit)) { slotByUrl(url)?.limitTill = turn.lastLimit.till.coerceAtLeast(0L); publish() }
    }
    private fun dropExtra(idx: Int, retryAt: Long) {
        extras[idx]?.let { l -> slotByUrl(l.entry.signalUrl)?.up = false; l.close() }
        extras[idx] = null; extraRetry[idx] = retryAt
    }
    private fun publish() {
        val list = slots.map {
            ServerState(it.entry.id, it.entry.signalUrl, it.entry.apiUrl, it.entry.region, it.entry.by, it.entry.friends,
                it.role, serverStateOf(it.priv, it.limitTill, it.up), it.retryAt, it.limitTill.coerceAtLeast(0L))
        }
        _state.value = MasterState(list, source?.takeIf { it.ready }?.entry?.id.orEmpty(), relays, caches)
    }
}
