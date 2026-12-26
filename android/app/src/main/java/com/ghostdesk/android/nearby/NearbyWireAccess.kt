package com.ghostdesk.android.nearby

import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put

/* The messages that let a device control a computer, and the one that ends a pairing. */

private const val URL_MAX = 255

/** Asks to control a computer. */
internal fun nearbyConnectMessage(name: String, user: String): String = buildJsonObject {
    put("v", 1)
    put("type", "connect")
    put("name", cleanText(name, NEARBY_NAME_MAX))
    put("device", "phone")
    if (user.isNotEmpty()) put("user", user)
}.toString()

/** [left]: the sender's account was set or removed, so this is no removal (K1). */
internal fun nearbyUnpairMessage(left: Boolean = false): String = buildJsonObject {
    put("v", 1)
    put("type", "unpair")
    if (left) put("left", true)
}.toString()

internal fun nearbyUnpairLeft(text: String): Boolean = runCatching {
    (decode(JsonObject.serializer(), text)["left"] as? JsonPrimitive)?.let { !it.isString && it.content == "true" }
}.getOrNull() == true

/** What lets a device in: [port] with [token] on the local network, [url] over Tailscale. Each is 0 or empty when absent. */
internal class NearbyGrant(val port: Int, val token: String, val url: String)

private val served = Regex("https://[A-Za-z0-9-]+(\\.[A-Za-z0-9-]+)*(:[0-9]{1,5})?")

/** `https://<labels>.ts.net[:port]` and nothing after it. */
internal fun nearbyAccessUrlOk(url: String): Boolean {
    if (url.length > URL_MAX || !served.matches(url)) return false
    val rest = url.removePrefix("https://")
    val host = rest.substringBefore(':')
    val port = rest.substringAfter(':', "")
    return host.length <= 253 && host.endsWith(".ts.net") && (':' !in rest || port.toInt() in 1..65535)
}

/** Throws [NearbyException] `invalid`: one wrong field spoils the answer, as part of a permission is none. */
internal fun parseNearbyGrant(text: String): NearbyGrant {
    val fields = decode(JsonObject.serializer(), text)
    val port = fields.number("port")
    val token = fields.string("token")
    val url = fields.string("url")
    val local = port != null && token != null
    val fine = fields.string("type") == "access" && (port == null) == (token == null) && (local || url != null) &&
        (!local || port in 1L..65535L && token?.hexBytes(NEARBY_HASH_LEN) != null) && (url == null || nearbyAccessUrlOk(url))
    if (!fine) throw NearbyException("invalid")
    return NearbyGrant(port?.toInt() ?: 0, token.orEmpty(), url.orEmpty())
}

/** Whether [text] is a permission rather than a refusal. */
internal fun isNearbyGrant(text: String): Boolean =
    (decode(JsonObject.serializer(), text)["type"] as? JsonPrimitive)?.content == "access"
