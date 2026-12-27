package com.ghostdesk.android.chat

import kotlinx.serialization.SerialName
import kotlinx.serialization.Serializable
import kotlinx.serialization.json.JsonElement
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.booleanOrNull
import kotlinx.serialization.json.longOrNull

/* One message of the chat: its text rules and the reading of it, as gd_chat_msg.c. */

internal const val CHAT_TEXT_MAX = 4000 // code points
internal const val CHAT_CAPTION_MAX = 1000 // code points, with a file
internal const val CHAT_SMALL = 1L shl 20 // a larger file is only offered
internal const val CHAT_NUMBER_MAX = (1L shl 53) - 1
private const val THUMB_MAX = 16384 // base64 of 12288 bytes
private const val NAME_BYTES = 255

/** Own messages wait, are delivered or seen; received ones are new or read. A state only rises. */
@Serializable
enum class ChatState {
    @SerialName("waiting") WAITING,
    @SerialName("delivered") DELIVERED,
    @SerialName("seen") SEEN,
    @SerialName("new") NEW,
    @SerialName("read") READ
}

@Serializable
enum class ChatKind {
    @SerialName("text") TEXT,
    @SerialName("file") FILE,
    @SerialName("voice") VOICE,
    @SerialName("react") REACT,
    @SerialName("ask") ASK,
    /** A line about a call: of this person's devices only, never sent to the other one. */
    @SerialName("call") CALL
}

@Serializable
data class ChatFile(
    /** As sent: clean it before showing or saving. */
    val name: String,
    val mime: String,
    val size: Long,
    /** Small files only. */
    val sha: String = "",
    /** 0: not said. */
    val w: Int = 0,
    val h: Int = 0,
    val ms: Long = 0,
    /** A base64 JPEG. */
    val thumb: String = "",
    /** Large files only. */
    val holder: String = ""
)

@Serializable
data class ChatMessage(
    /** Made by whoever wrote it. */
    val id: String,
    val out: Boolean,
    val text: String,
    /** Milliseconds since 1970, by the writer's clock. */
    val at: Long,
    val state: ChatState,
    val kind: ChatKind = ChatKind.TEXT,
    val reply: String = "",
    val file: ChatFile? = null,
    /** 0 when not placed yet. */
    val sort: Long = 0,
    val told: Boolean = false,
    val gone: Boolean = false,
    val lost: Boolean = false,
    val held: Boolean = false,
    /** The store's number of the last change. */
    val c: Long = 0,
    /** Of a call: how long it was open, 0 for never, and why it ended. */
    val ms: Long = 0,
    val why: String = ""
) {
    companion object {
        /** A line of a file, or a record of another own device. Null unless every field that is there has its form. */
        fun parse(v: JsonObject): ChatMessage? {
            val id = v["id"].string()?.takeIf(::chatIdOk) ?: return null
            val state = ChatState.entries.find { it.name.lowercase() == v["state"].string() } ?: return null
            val out = v["out"].bool() ?: return null
            val at = v["at"].number() ?: return null
            if (out != (state <= ChatState.SEEN)) return null
            val kind = ChatKind.entries.find { it.name.lowercase() == v["kind"].string() } ?: ChatKind.TEXT
            val gone = v["gone"].bool() == true
            val reply = v["reply"]?.let { it.string()?.takeIf(::chatIdOk) ?: return null }.orEmpty()
            val c = v["c"]?.let { it.number()?.takeIf { n -> n in 0..CHAT_NUMBER_MAX } ?: return null } ?: 0
            val carries = kind == ChatKind.FILE || kind == ChatKind.VOICE
            val file = if (carries && !gone) file(v["file"]) ?: return null else null
            if (kind == ChatKind.REACT && reply.isEmpty()) return null
            val ms = v["ms"]?.let { it.number()?.takeIf { n -> n in 0..CHAT_NUMBER_MAX } ?: return null } ?: 0
            val why = v["why"]?.let { it.string()?.takeIf { s -> s.length <= 15 && s.all { c -> c in 'a'..'z' } } ?: return null }.orEmpty()
            val raw = v["text"].string() ?: return null
            val text = if (gone) "" else text(raw, kind) ?: return null
            return ChatMessage(
                id, out, text, at, state, kind, reply, file, v["sort"].number() ?: at, v["told"].bool() == true, gone,
                v["lost"].bool() == true, v["held"].bool() == true, c, ms, why
            )
        }

        /** The text of a message of this kind, cleaned; null when the kind does not allow it. */
        private fun text(raw: String, kind: ChatKind): String? {
            val empty = kind == ChatKind.FILE || kind == ChatKind.VOICE || kind == ChatKind.REACT
            if (raw.isEmpty()) return raw.takeIf { empty }
            val clean = chatClean(raw) ?: return null
            return clean.takeIf {
                when (kind) {
                    ChatKind.FILE, ChatKind.VOICE -> it.codePointCount(0, it.length) <= CHAT_CAPTION_MAX
                    ChatKind.REACT -> it.toByteArray().size <= 32
                    ChatKind.ASK -> it == "control" || it == "screen" || it == "folders"
                    ChatKind.TEXT, ChatKind.CALL -> true
                }
            }
        }

        private fun file(v: JsonElement?): ChatFile? {
            if (v !is JsonObject) return null
            val name = v["name"].string() ?: return null
            if (name.toByteArray().size !in 1..NAME_BYTES || name.codePoints().anyMatch { it == 0 || it in 0xD800..0xDFFF }) return null
            val mime = v["mime"].string() ?: return null
            if (mime.length !in 3..100 || !mime.all { it in 'a'..'z' || it in '0'..'9' || it in ".+/-" }) return null
            val size = v["size"].number()?.takeIf { it in 1..CHAT_NUMBER_MAX } ?: return null
            val sha = v["sha"]?.let { it.string()?.takeIf { s -> s.length == 64 && hex(s) } ?: return null }.orEmpty()
            val holder = v["holder"]?.let { it.string()?.takeIf(::chatIdOk) ?: return null }.orEmpty()
            fun optional(key: String, max: Long): Long? {
                val value = v[key] ?: return 0
                return value.number()?.takeIf { it in 0..max }
            }
            val w = optional("w", Int.MAX_VALUE.toLong()) ?: return null
            val h = optional("h", Int.MAX_VALUE.toLong()) ?: return null
            val ms = optional("ms", CHAT_NUMBER_MAX) ?: return null
            if (size <= CHAT_SMALL && (sha.isEmpty() || holder.isNotEmpty())) return null
            if (size > CHAT_SMALL && (sha.isNotEmpty() || holder.isEmpty())) return null
            val thumb = v["thumb"]?.let {
                it.string()?.takeIf { s ->
                    s.length in 1..THUMB_MAX && s.length % 4 == 0 &&
                        s.all { c -> c in 'A'..'Z' || c in 'a'..'z' || c in '0'..'9' || c in "+/=" }
                } ?: return null
            }.orEmpty()
            return ChatFile(name, mime, size, sha, w.toInt(), h.toInt(), ms, thumb, holder)
        }
    }
}

private fun JsonElement?.string(): String? = (this as? JsonPrimitive)?.takeIf { it.isString }?.content

private fun JsonElement?.number(): Long? = (this as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull

private fun JsonElement?.bool(): Boolean? = (this as? JsonPrimitive)?.takeIf { !it.isString }?.booleanOrNull

private fun hex(s: String) = s.all { it in '0'..'9' || it in 'a'..'f' }

/** 32 lower case hex digits: the only thing that may become a file name. */
fun chatIdOk(id: String): Boolean = id.length == 32 && hex(id)

/** Control characters other than newline and tab as spaces; null when empty, broken or too long. */
fun chatClean(text: String): String? {
    val out = StringBuilder()
    var points = 0
    var i = 0
    while (i < text.length) {
        val c = text.codePointAt(i)
        if (c in 0xD800..0xDFFF || ++points > CHAT_TEXT_MAX) return null
        if (c < 0x20 && c != '\n'.code && c != '\t'.code || c in 0x7F..0x9F) out.append(' ') else out.appendCodePoint(c)
        i += Character.charCount(c)
    }
    return out.toString().ifEmpty { null }
}

/** The first [points] code points. */
fun chatCut(text: String, points: Int): String =
    if (text.codePointCount(0, text.length) <= points) text else text.substring(0, text.offsetByCodePoints(0, points))
