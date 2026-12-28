package com.ghostdesk.android.face

import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.nearby.PERSON_AT_MAX
import com.ghostdesk.android.nearby.PersonCard
import com.ghostdesk.android.nearby.PersonKeys
import com.ghostdesk.android.nearby.personHex
import com.ghostdesk.android.nearby.personId
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.booleanOrNull
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put

/* The pictures on disk and their signed heads (icm/docs/reach.md, R14): the same rules as gd_face_store.c. */

internal const val FACE_OTHERS = 256
private const val ENTRIES = FACE_OTHERS + 8 // the others, and the own one under a new key
private const val AHEAD_S = 600L

/** The signed word about a person's picture; [sha] "": removed. */
internal data class FaceHead(val person: String, val sha: String, val at: Long, val key: String, val sig: String) {
    fun json(): JsonObject = buildJsonObject {
        put("person", person)
        put("sha", sha)
        put("at", at)
        put("key", key)
        put("sig", sig)
    }

    companion object {
        private fun text(person: String, at: Long, sha: String) = "lightsout-face-v1\n$person\n$at\n$sha".toByteArray()

        /** A head of anybody: every field has its form, the signature is right, [key] has the id and [at] is not too far ahead. */
        fun parse(v: JsonObject?, now: Long): FaceHead? {
            if (v == null) return null
            fun hex(name: String, min: Int, max: Int) =
                (v[name] as? JsonPrimitive)?.takeIf { it.isString }?.content?.takeIf { personHex(it, min, max) }
            val person = hex("person", 32, 32) ?: return null
            val sha = hex("sha", 0, 64)?.takeIf { it.isEmpty() || it.length == 64 } ?: return null
            val key = hex("key", 130, 130) ?: return null
            val sig = hex("sig", 16, 144) ?: return null
            val at = (v["at"] as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull ?: return null
            if (at <= 0 || at > PERSON_AT_MAX || at - AHEAD_S > now || personId(key) != person) return null
            return FaceHead(person, sha, at, key, sig).takeIf { PersonKeys.verify(key, sig, text(person, at, sha)) }
        }

        /** A head of the person of [card], signed by [sign] with its present key. */
        fun sign(card: PersonCard, sha: String, at: Long, sign: (ByteArray) -> String?): FaceHead? {
            val data = text(card.id, at, sha)
            val sig = sign(data) ?: return null
            // Checked: the key may have changed since the card was read.
            return FaceHead(card.id, sha, at, card.key, sig).takeIf { PersonKeys.verify(card.key, sig, data) }
        }
    }
}

/** [friend]: of a friend, so it goes when the friendship ends. */
internal data class FaceEntry(val head: FaceHead, val own: Boolean = false, val friend: Boolean = false)

/**
 * `<person>.jpg` and `<person>.json` in [folder]: the own picture and at most [FACE_OTHERS] others. It reads and writes
 * files. Not safe from several threads at once.
 */
internal class FaceStore(private val folder: File) {
    private val list = LinkedHashMap<String, FaceEntry>()

    init {
        folder.mkdirs()
        folder.listFiles()?.forEach { if (it.name.length == 37 && it.name.endsWith(".json")) load(it.name.take(32)) }
    }

    val entries: List<FaceEntry> get() = list.values.toList()

    fun find(person: String): FaceEntry? = list[person]

    private fun file(person: String, ending: String) = File(folder, "$person.$ending")

    private fun bytes(file: File, max: Int): ByteArray? =
        runCatching { file.takeIf { it.isFile && it.length() in 1..max }?.readBytes() }.getOrNull()

    /** The picture; null without one. */
    fun read(person: String): ByteArray? =
        if (list[person]?.head?.sha.isNullOrEmpty()) null else bytes(file(person, "jpg"), FACE_MAX)

    fun remove(person: String) {
        if (list.remove(person) == null) return
        file(person, "json").delete()
        file(person, "jpg").delete()
    }

    /** Room for one more that is not the own one: the oldest that is no friend's goes first. */
    private fun room(): Boolean {
        val others = list.values.filter { !it.own }
        if (others.size < FACE_OTHERS) return true
        remove(others.filter { !it.friend }.minByOrNull { it.head.at }?.head?.person ?: return false)
        return true
    }

    /**
     * Stores the head with its picture; [jpeg] null keeps the stored one, which must have the head's `sha`. False with
     * nothing changed when it cannot be written or there is no room.
     */
    fun put(entry: FaceEntry, jpeg: ByteArray?): Boolean {
        val head = entry.head
        if (!personHex(head.person, 32, 32)) return false
        val old = list[head.person]
        if (head.sha.isNotEmpty() && jpeg == null && old?.head?.sha != head.sha) return false
        if (old == null && (!entry.own && !room() || list.size >= ENTRIES)) return false
        if (head.sha.isNotEmpty() && jpeg != null && !write(file(head.person, "jpg"), jpeg)) return false
        val json = buildJsonObject {
            head.json().forEach { (k, v) -> put(k, v) }
            put("own", entry.own)
            put("friend", entry.friend)
        }
        if (!write(file(head.person, "json"), json.toString().toByteArray())) return false
        if (head.sha.isEmpty()) file(head.person, "jpg").delete()
        list[head.person] = entry
        return true
    }

    private fun write(file: File, data: ByteArray): Boolean = try {
        folder.mkdirs()
        val next = File(folder, "${file.name}.new")
        next.delete()
        next.createNewFile()
        next.setReadable(false, false)
        next.setWritable(false, false)
        next.setReadable(true, true)
        next.setWritable(true, true)
        FileOutputStream(next).use {
            it.write(data)
            it.fd.sync()
        }
        Files.move(next.toPath(), file.toPath(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING)
        true
    } catch (e: IOException) {
        AppLog.e("Nearby", "A picture cannot be saved: ${e.javaClass.simpleName}")
        false
    }

    /** A head and its picture, as they were stored; anything else is left alone. */
    private fun load(person: String) {
        if (list.size >= ENTRIES) return
        val text = bytes(file(person, "json"), 1024) ?: return
        val root = runCatching { Json.parseToJsonElement(String(text)) as JsonObject }.getOrNull() ?: return
        val head = FaceHead.parse(root, PERSON_AT_MAX)?.takeIf { it.person == person } ?: return
        if (head.sha.isNotEmpty()) {
            val jpeg = bytes(file(person, "jpg"), FACE_MAX) ?: return
            if (!faceJpegOk(jpeg) || faceDigest(jpeg) != head.sha) return
        }
        fun flag(name: String) = (root[name] as? JsonPrimitive)?.booleanOrNull == true
        list[person] = FaceEntry(head, flag("own"), flag("friend"))
    }

    /**
     * Removes the pictures of friendships that ended, marks those of friends, and signs the own one anew under a new
     * key ([card] null: the own person is not known). Returns whether a shown picture changed, and the own one.
     */
    fun tidy(card: PersonCard?, friends: Set<String>, now: Long, sign: (ByteArray) -> String?): Pair<Boolean, Boolean> {
        var told = false
        var own = false
        for (e in entries) {
            val person = e.head.person
            val next = when {
                person == card?.id -> e.copy(own = true, friend = false)
                e.own && card != null -> { // under the key of before
                    val jpeg = if (find(card.id) == null) read(person) else null
                    val head = jpeg?.let { FaceHead.sign(card, e.head.sha, now, sign) }
                    if (head != null && put(FaceEntry(head, own = true), jpeg)) {
                        told = true
                        own = true
                    }
                    remove(person)
                    continue
                }
                person in friends -> e.copy(friend = true)
                e.friend -> {
                    remove(person)
                    told = true
                    continue
                }
                else -> e
            }
            if (next != e) put(next, null)
        }
        return told to own
    }
}
