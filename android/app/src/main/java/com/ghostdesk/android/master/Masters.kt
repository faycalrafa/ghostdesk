package com.ghostdesk.android.master

import com.ghostdesk.android.reach.netRelayUrl
import java.io.File
import java.net.HttpURLConnection
import java.net.Inet4Address
import java.net.InetAddress
import java.net.URI
import java.net.URL
import java.net.URLDecoder
import java.net.URLEncoder
import java.nio.charset.StandardCharsets
import java.nio.file.Files
import java.nio.file.attribute.PosixFilePermissions
import java.security.MessageDigest
import java.time.Instant
import java.time.ZoneOffset
import java.time.format.DateTimeFormatter
import java.util.Locale
import java.util.TimeZone
import javax.net.ssl.HttpsURLConnection
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.booleanOrNull
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.doubleOrNull
import kotlinx.serialization.json.intOrNull
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put

/* Master list parsing, ordering, server links, servers.json and zone place lookup (R16, R23). */

internal const val MASTERS_URL = "https://raw.githubusercontent.com/faycalrafa/ghostdesk/main/relay/masters.json"
internal const val MASTERS_FILE_MAX = 8000
internal const val MASTERS_MAX = 32
internal const val SERVERS_MAX = 8
internal const val SERVER_CODE_MAX = 64
internal const val MASTERS_CACHE_FILE = "relay-masters.json"
internal const val SERVERS_FILE = "servers.json"

data class MasterEntry(
    val id: String,
    val signalUrl: String,
    val apiUrl: String,
    val region: String,
    val lat: Double = 0.0,
    val lon: Double = 0.0,
    val placed: Boolean = false,
    val tier: Int = 1
)

data class ServerEntry(
    val id: String,
    val signalUrl: String,
    val apiUrl: String,
    val region: String,
    val by: String = "",
    val code: String = "",
    val friends: Boolean = false
)

internal fun isMasterSlug(s: String): Boolean =
    s.isNotEmpty() && s.length <= 32 && s.all { it in 'a'..'z' || it in '0'..'9' || it == '-' }

internal fun validSignalUrl(url: String): Boolean =
    netRelayUrl(url) && !url.contains('?') && !url.contains('#') && !url.contains('@')

internal fun validApiUrl(url: String): Boolean {
    if (!url.startsWith("https://") || url.length >= 256) return false
    if (url.contains('?') || url.contains('#') || url.contains('@')) return false
    val rest = url.removePrefix("https://")
    if (rest.contains('/')) return false
    val colon = rest.indexOf(':')
    val host = if (colon < 0) rest else rest.substring(0, colon)
    if (host.isEmpty() || !host.all { it in 'a'..'z' || it in 'A'..'Z' || it in '0'..'9' || it == '.' || it == '-' }) {
        return false
    }
    if (colon >= 0) {
        val portStr = rest.substring(colon + 1)
        if (portStr.isEmpty() || !portStr.all { it in '0'..'9' }) return false
        val port = portStr.toIntOrNull() ?: return false
        if (port !in 1..65535) return false
    }
    return true
}

internal fun isPrivateHost(url: String): Boolean {
    val host = runCatching { URI(url).host?.lowercase() }.getOrNull() ?: return true
    if (host.isEmpty() || host == "localhost" || host.endsWith(".localhost")) return true
    if (host.all { it in '0'..'9' || it == '.' }) {
        val parts = host.split('.').mapNotNull { it.toIntOrNull() }
        if (parts.size != 4 || parts.any { it !in 0..255 }) return true
        val (a, b) = parts[0] to parts[1]
        return a == 0 || a == 10 || a == 127 || a >= 224 ||
            (a == 172 && (b and 0xF0) == 16) ||
            (a == 192 && b == 168) ||
            (a == 169 && b == 254) ||
            (a == 100 && (b and 0xC0) == 64)
    }
    return false
}

/** Parses one masters.json document matching gd_masters.c rules, appending unique entries to [out]. */
internal fun parseMasters(json: String, tier: Int, out: MutableList<MasterEntry>): Int {
    val bytes = json.toByteArray(StandardCharsets.UTF_8)
    if (bytes.isEmpty() || bytes.size > MASTERS_FILE_MAX) return 0
    val root = runCatching { Json.parseToJsonElement(json) as? JsonObject }.getOrNull() ?: return 0
    val ver = (root["version"] as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull ?: return 0
    if (ver != 1L) return 0
    val arr = root["masters"] as? JsonArray ?: return 0
    var added = 0
    for (el in arr) {
        if (out.size >= MASTERS_MAX) break
        val obj = el as? JsonObject ?: continue
        val id = (obj["id"] as? JsonPrimitive)?.takeIf { it.isString }?.content ?: continue
        val sig = (obj["signal_url"] as? JsonPrimitive)?.takeIf { it.isString }?.content ?: continue
        val api = (obj["api_url"] as? JsonPrimitive)?.takeIf { it.isString }?.content ?: continue
        val reg = (obj["region"] as? JsonPrimitive)?.takeIf { it.isString }?.content ?: continue
        if (!isMasterSlug(id) || !isMasterSlug(reg) || !validSignalUrl(sig) || !validApiUrl(api)) continue
        val latEl = obj["lat"]
        val lonEl = obj["lon"]
        var lat = 0.0
        var lon = 0.0
        var placed = false
        if (latEl != null || lonEl != null) {
            val la = (latEl as? JsonPrimitive)?.takeIf { !it.isString }?.doubleOrNull ?: continue
            val lo = (lonEl as? JsonPrimitive)?.takeIf { !it.isString }?.doubleOrNull ?: continue
            if (!la.isFinite() || !lo.isFinite() || la < -90.0 || la > 90.0 || lo < -180.0 || lo > 180.0) continue
            lat = la
            lon = lo
            placed = true
        }
        if (out.any { it.id == id || it.signalUrl == sig }) continue
        out.add(MasterEntry(id, sig, api, reg, lat, lon, placed, tier))
        added++
    }
    return added
}

/** Validates a masters.json string without keeping it. */
internal fun validMastersDoc(json: String): Boolean {
    val bytes = json.toByteArray(StandardCharsets.UTF_8)
    if (bytes.isEmpty() || bytes.size > MASTERS_FILE_MAX) return false
    val root = runCatching { Json.parseToJsonElement(json) as? JsonObject }.getOrNull() ?: return false
    val ver = (root["version"] as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull ?: return false
    return ver == 1L && root["masters"] is JsonArray
}

/** Orders own servers first, then friend-named servers, then tier 1, then tier 2 (R16, R23). */
internal fun orderMasters(servers: List<ServerEntry>, tier1Json: String?, tier2Json: String?): List<MasterEntry> {
    val out = ArrayList<MasterEntry>()
    fun addServer(s: ServerEntry) {
        if (out.size >= MASTERS_MAX) return
        if (out.none { it.id == s.id || it.signalUrl == s.signalUrl }) {
            out.add(MasterEntry(s.id, s.signalUrl, s.apiUrl, s.region, tier = 0))
        }
    }
    servers.filter { it.by.isEmpty() }.forEach(::addServer)
    servers.filter { it.by.isNotEmpty() }.forEach(::addServer)
    if (!tier1Json.isNullOrEmpty()) parseMasters(tier1Json, 1, out)
    if (!tier2Json.isNullOrEmpty()) parseMasters(tier2Json, 2, out)
    return out
}

/** Parses `lightsout://server?v=1&u=<wss-percent-encoded>&c=<code>` (R23). */
internal fun parseServerLink(link: String, allowPrivate: Boolean = false): ServerEntry? {
    if (!link.startsWith("lightsout://server?")) return null
    var verOk = false
    var sig = ""
    var code = ""
    for (part in link.removePrefix("lightsout://server?").split('&')) {
        when {
            part.startsWith("v=") -> verOk = part == "v=1"
            part.startsWith("u=") -> sig = runCatching {
                URLDecoder.decode(part.substring(2), StandardCharsets.UTF_8.name())
            }.getOrNull() ?: return null
            part.startsWith("c=") -> code = runCatching {
                URLDecoder.decode(part.substring(2), StandardCharsets.UTF_8.name())
            }.getOrNull() ?: return null
        }
    }
    if (!verOk || !validSignalUrl(sig) || code.length > SERVER_CODE_MAX) return null
    if (!allowPrivate && isPrivateHost(sig)) return null
    if (sig.any { it.code < 0x20 || it.code == 0x7F } || code.any { it.code < 0x20 || it.code == 0x7F }) return null
    val hp = sig.removePrefix("wss://")
    val hostPort = hp.substringBefore('/')
    if (hostPort.length >= 247) return null
    val apiUrl = "https://$hostPort"
    return ServerEntry(serverId(sig), sig, apiUrl, "own", "", code, friends = true) // counts only where we are the owner
}

/**
 * The id that we sign for this server (R22): made from the host we connect to and nothing else, so that nobody who
 * names a server can have us sign for another one.
 */
internal fun serverId(signalUrl: String): String {
    val host = signalUrl.substringAfter("://").substringBefore('/').lowercase().removeSuffix(":443")
    val name = StringBuilder()
    for (c in host.substringBefore(':')) {
        if (name.length >= 15) break
        if (c in 'a'..'z' || c in '0'..'9') name.append(c) else if (name.isNotEmpty() && name.last() != '-') name.append('-')
    }
    if (name.isNotEmpty() && name.last() != '-') name.append('-')
    val sha = MessageDigest.getInstance("SHA-256").digest(host.toByteArray())
    return name.toString() + sha.take(8).joinToString("") { "%02x".format(it) }
}

internal fun writeFile0600(file: File, text: String): Boolean = runCatching {
    file.parentFile?.mkdirs()
    val tmp = File(file.parentFile, "${file.name}.tmp")
    tmp.writeText(text, StandardCharsets.UTF_8)
    runCatching {
        Files.setPosixFilePermissions(tmp.toPath(), PosixFilePermissions.fromString("rw-------"))
    }
    if (!tmp.renameTo(file)) {
        file.writeText(text, StandardCharsets.UTF_8)
        runCatching {
            Files.setPosixFilePermissions(file.toPath(), PosixFilePermissions.fromString("rw-------"))
        }
        tmp.delete()
    }
    true
}.getOrDefault(false)

internal fun keepMasters(dir: File, json: String): Boolean =
    validMastersDoc(json) && writeFile0600(File(dir, MASTERS_CACHE_FILE), json)

internal fun readMastersCache(dir: File): String? = runCatching {
    val file = File(dir, MASTERS_CACHE_FILE)
    if (!file.isFile || file.length() > MASTERS_FILE_MAX) null
    else file.readText(StandardCharsets.UTF_8)
}.getOrNull()

internal fun loadServers(dir: File): List<ServerEntry> = runCatching {
    val file = File(dir, SERVERS_FILE)
    if (!file.isFile || file.length() > 8192) return@runCatching emptyList()
    val root = Json.parseToJsonElement(file.readText(StandardCharsets.UTF_8)).jsonObject
    if (root["v"]?.jsonPrimitive?.intOrNull != 1) return@runCatching emptyList()
    root["servers"]?.jsonArray.orEmpty().take(SERVERS_MAX).mapNotNull { el ->
        val o = el as? JsonObject ?: return@mapNotNull null
        val sig = o["signal_url"]?.jsonPrimitive?.content.orEmpty()
        val api = o["api_url"]?.jsonPrimitive?.content.orEmpty()
        val reg = o["region"]?.jsonPrimitive?.content.orEmpty()
        val by = o["by"]?.jsonPrimitive?.content.orEmpty()
        val code = o["code"]?.jsonPrimitive?.content.orEmpty()
        val friends = o["friends"]?.jsonPrimitive?.booleanOrNull ?: false
        if (!isMasterSlug(reg) || !validSignalUrl(sig) || !validApiUrl(api) ||
            by.length > 32 || code.length > SERVER_CODE_MAX
        ) null else ServerEntry(serverId(sig), sig, api, reg, by, code, friends)
    }
}.getOrDefault(emptyList())

internal fun saveServers(dir: File, servers: List<ServerEntry>): Boolean {
    val json = buildJsonObject {
        put("v", 1)
        put("servers", buildJsonArray {
            for (s in servers.take(SERVERS_MAX)) {
                add(buildJsonObject {
                    put("id", s.id)
                    put("signal_url", s.signalUrl)
                    put("api_url", s.apiUrl)
                    put("region", s.region)
                    put("by", s.by)
                    if (s.code.isNotEmpty()) put("code", s.code)
                    put("friends", s.friends)
                })
            }
        })
    }.toString()
    return writeFile0600(File(dir, SERVERS_FILE), json)
}

/** HTTPS-only, no redirects, 4 s timeout, bounded body. */
internal fun fetchHttps(url: String, maxBytes: Int = MASTERS_FILE_MAX): String? {
    if (!url.startsWith("https://")) return null
    val conn = runCatching { URL(url).openConnection() as? HttpsURLConnection }.getOrNull() ?: return null
    return try {
        conn.instanceFollowRedirects = false
        conn.connectTimeout = 4_000
        conn.readTimeout = 4_000
        conn.requestMethod = "GET"
        if (conn.responseCode != HttpURLConnection.HTTP_OK) return null
        val bytes = conn.inputStream.use { input ->
            val buf = ByteArray(maxBytes + 1)
            var total = 0
            while (total < buf.size) {
                val n = input.read(buf, total, buf.size - total)
                if (n < 0) break
                total += n
            }
            if (total > maxBytes) return null
            buf.copyOf(total)
        }
        String(bytes, StandardCharsets.UTF_8)
    } catch (_: Exception) {
        null
    } finally {
        conn.disconnect()
    }
}

/** Looks up [zoneId] (default: system time zone) in the compact `zone lat lon` table from zones.txt. */
internal fun lookupZonePlace(table: String?, zoneId: String = TimeZone.getDefault().id): Pair<Int, Int>? {
    if (table.isNullOrEmpty() || zoneId.isEmpty()) return null
    for (line in table.lineSequence()) {
        val parts = line.trim().split(' ')
        if (parts.size == 3 && parts[0] == zoneId) {
            val lat = parts[1].toIntOrNull() ?: return null
            val lon = parts[2].toIntOrNull() ?: return null
            return if (lat in -90..90 && lon in -180..180) lat to lon else null
        }
    }
    return null
}

internal fun parseEndpoint(ep: String): ByteArray? {
    if (ep.isEmpty() || ep.length > 21) return null
    val colon = ep.lastIndexOf(':')
    if (colon <= 0 || colon == ep.lastIndex) return null
    val host = ep.substring(0, colon)
    if (!host.all { it in '0'..'9' || it == '.' }) return null
    val port = ep.substring(colon + 1).toIntOrNull() ?: return null
    if (port !in 1..65535) return null
    val addr = runCatching { InetAddress.getByName(host) as? Inet4Address }.getOrNull()?.address ?: return null
    if (addr[0] == 0.toByte()) return null
    return addr + byteArrayOf((port ushr 8).toByte(), port.toByte())
}

data class MasterPlan(val on: Boolean, val extra: Int = 0, val pingMs: Long = 20_000L, val probe: Boolean = false)

/** Foreground Wi-Fi: source + 2 others, 20 s ping, probes. Background or metered: 1 connection, 4 min ping, no probes. */
fun masterPlan(foreground: Boolean, wifi: Boolean, metered: Boolean, on: Boolean): MasterPlan =
    if (!on) MasterPlan(false)
    else if (foreground && wifi && !metered) MasterPlan(true, extra = 2, pingMs = 20_000L, probe = true)
    else MasterPlan(true, extra = 0, pingMs = 4 * 60_000L, probe = false)

data class ServerState(
    val id: String, val url: String, val apiUrl: String, val region: String,
    val by: String = "", val friends: Boolean = false, val role: String = "",
    val state: String = "off", val retryAt: Long = 0L, val limitTill: Long = 0L
)

data class ServerPerson(val device: String, val bytes: Long, val seen: String = "", val group: String = "")
data class ServerInvite(val code: String, val left: Int, val till: Long)
data class ServerPeople(
    val own: List<ServerPerson> = emptyList(),
    val friends: List<ServerPerson> = emptyList(),
    val guests: List<ServerPerson> = emptyList(),
    val invites: List<ServerInvite> = emptyList(),
    val month: String = "",
    val bytes: Long = 0L,
    val limit: Long = 0L
)

internal fun isServerLink(text: String): Boolean = text.trim().startsWith("lightsout://server?")

internal fun isOwnedServer(s: ServerState): Boolean = s.by.isEmpty()

internal fun isServerOwnerRole(role: String): Boolean = role == "owner" || role == "own"

internal fun serverHostOf(signalUrl: String): String = runCatching {
    val uri = URI(signalUrl)
    val host = uri.host ?: signalUrl.removePrefix("wss://").substringBefore('/')
    if (uri.port in 1..65535 && uri.port != 443) "$host:${uri.port}" else host
}.getOrDefault(signalUrl.removePrefix("wss://").substringBefore('/'))

internal fun serverLimitDate(tillUnixS: Long): String = runCatching {
    DateTimeFormatter.ofPattern("d MMM yyyy", Locale.US)
        .withZone(ZoneOffset.UTC)
        .format(Instant.ofEpochSecond(tillUnixS))
}.getOrDefault("")

internal fun serverStateLabel(s: ServerState): String = when (s.state) {
    "up" -> "Connected"
    "private" -> "Private"
    "month" -> if (s.limitTill > 0L) "Month used up until ${serverLimitDate(s.limitTill)}" else "Month used up"
    else -> "Not reachable"
}

internal fun serverRowTitle(s: ServerState): String = "${s.id} · ${s.region}"

internal fun formatServerBytes(bytes: Long): String {
    val b = bytes.coerceAtLeast(0L)
    if (b < 1024L) return "$b B"
    val kb = b / 1024.0
    if (kb < 1024.0) return String.format(Locale.US, "%.1f KB", kb)
    val mb = kb / 1024.0
    if (mb < 1024.0) return String.format(Locale.US, "%.1f MB", mb)
    return String.format(Locale.US, "%.1f GB", mb / 1024.0)
}

internal fun buildServerInviteLink(signalUrl: String, code: String): String {
    val u = URLEncoder.encode(signalUrl, StandardCharsets.UTF_8.name())
    val c = URLEncoder.encode(code, StandardCharsets.UTF_8.name())
    return "lightsout://server?v=1&u=$u&c=$c"
}

internal fun buildPeopleCmd(): String = buildJsonObject { put("type", "people") }.toString()

internal fun buildInviteCmd(uses: Int, days: Int): String = buildJsonObject {
    put("type", "invite")
    put("uses", uses.coerceIn(1, 50))
    put("days", days.coerceIn(1, 90))
}.toString()

internal fun buildUninviteCmd(code: String): String = buildJsonObject {
    put("type", "uninvite")
    put("code", code)
}.toString()

internal fun buildRemoveCmd(device: String): String = buildJsonObject {
    put("type", "remove")
    put("device", device)
}.toString()

internal fun parseServerInvite(raw: String): Pair<String, Long>? = runCatching {
    val o = Json.parseToJsonElement(raw).jsonObject
    val code = o["code"]?.jsonPrimitive?.content.orEmpty()
    val till = o["till"]?.jsonPrimitive?.longOrNull ?: 0L
    if (code.isEmpty()) null else code to till
}.getOrNull()

internal fun parseServerPeople(raw: String): ServerPeople? = runCatching {
    val o = Json.parseToJsonElement(raw).jsonObject
    fun group(key: String, label: String) = (o[key] as? JsonArray).orEmpty().mapNotNull { el ->
        val p = el as? JsonObject ?: return@mapNotNull null
        val dev = p["device"]?.jsonPrimitive?.content.orEmpty()
        if (dev.isEmpty()) null else ServerPerson(
            dev, p["bytes"]?.jsonPrimitive?.longOrNull ?: 0L,
            p["seen"]?.jsonPrimitive?.content.orEmpty(), label
        )
    }
    val invites = (o["invites"] as? JsonArray).orEmpty().mapNotNull { el ->
        val inv = el as? JsonObject ?: return@mapNotNull null
        val code = inv["code"]?.jsonPrimitive?.content.orEmpty()
        if (code.isEmpty()) null else ServerInvite(
            code, inv["left"]?.jsonPrimitive?.intOrNull ?: 0,
            inv["till"]?.jsonPrimitive?.longOrNull ?: 0L
        )
    }
    ServerPeople(
        own = group("own", "Own"),
        friends = group("friends", "Friend"),
        guests = group("guests", "Guest"),
        invites = invites,
        month = o["month"]?.jsonPrimitive?.content.orEmpty(),
        bytes = o["bytes"]?.jsonPrimitive?.longOrNull ?: 0L,
        limit = o["limit"]?.jsonPrimitive?.longOrNull ?: 0L
    )
}.getOrNull()

data class DirNode(
    val id: String, val endpoint: String, val region: String,
    val capabilities: List<String>, val activeAllocations: Int, val reliability: Int, val rtt: Int = -1
)

data class MasterState(
    val servers: List<ServerState> = emptyList(), val source: String = "",
    val relays: List<DirNode> = emptyList(), val caches: List<DirNode> = emptyList()
)

internal fun parseDirNodes(el: Any?, myId: String, needEndpoint: Boolean): List<DirNode> {
    val arr = el as? JsonArray ?: return emptyList()
    return arr.mapNotNull { item ->
        val o = item as? JsonObject ?: return@mapNotNull null
        val id = o["node_id"]?.jsonPrimitive?.content.orEmpty()
        if (id.isEmpty() || id.length > 32 || id == myId) return@mapNotNull null
        val ep = o["endpoint"]?.jsonPrimitive?.content.orEmpty()
        if ((needEndpoint || ep.isNotEmpty()) && parseEndpoint(ep) == null) return@mapNotNull null
        val caps = (o["capabilities"] as? JsonArray)?.map { it.jsonPrimitive.content }.orEmpty()
        val load = (o["active_allocations"]?.jsonPrimitive?.intOrNull ?: 0).coerceAtLeast(0)
        val score = (o["reliability"]?.jsonPrimitive?.intOrNull ?: 0).coerceIn(0, 100)
        DirNode(id, ep, o["region"]?.jsonPrimitive?.content.orEmpty(), caps, load, score)
    }.take(8)
}
