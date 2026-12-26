package com.ghostdesk.android.walkie

import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonObjectBuilder
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.booleanOrNull
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put

internal const val WALKIE_SERVICE = "walkie"
internal const val WALKIE_SOUND = 0x30
internal const val PACKET = 2 + 2 * WALKIE_FRAMES
internal const val PENDING_MAX = 16
internal const val INVITES_MAX = 4
internal const val SCANS_MAX = 4
internal const val FOUND_MAX = 64
internal const val TICK_MS = 20L
private const val TICK_US = TICK_MS * 1000
internal const val LEVEL_MS = 250L
internal const val SCAN_MS = 10_000L
internal const val LOOK_MS = 30_000L // looking goes on this long after the screen last asked for it

/**
 * When the step after the one planned for [previous] is due, in microseconds, as gd_tick.h. A late clock catches up
 * at most two steps; a longer stop is forgotten.
 */
internal fun walkieNextTick(previous: Long, now: Long): Long {
    val next = previous + TICK_US
    return if (now - next > 2 * TICK_US) now else next
}

internal fun JsonObject.string(key: String): String? = (get(key) as? JsonPrimitive)?.takeIf { it.isString }?.content

internal fun JsonObject.number(key: String): Long? = (get(key) as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull

internal fun JsonObject.flag(key: String): Boolean? = (get(key) as? JsonPrimitive)?.takeIf { !it.isString }?.booleanOrNull

internal fun JsonObject.text(key: String, max: Int): String = walkieText(string(key).orEmpty(), max).second

internal fun message(type: String, fields: JsonObjectBuilder.() -> Unit = {}) =
    buildJsonObject { put("t", type); fields() }

internal fun roomId(id: String) = id.length == 16 && id.all { it in '0'..'9' || it in 'a'..'f' }
