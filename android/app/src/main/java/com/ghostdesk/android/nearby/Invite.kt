package com.ghostdesk.android.nearby

import com.ghostdesk.android.reach.NetRecord
import java.io.ByteArrayOutputStream
import java.nio.ByteBuffer
import java.util.Base64
import java.util.zip.CRC32

/* The code that finds a person (contract R13 in icm/docs/reach.md): "lightsout://me/…", as tr_invite.c. It holds
 * no secret and gives nothing; it leads to an ordinary friend request. */

private const val PREFIX = "lightsout://me/"
private const val TEXT_MAX = 271
private const val BYTES_MAX = 192 // (TEXT_MAX - 15) * 3 / 4
private const val NAME_SHORT = 16
private const val EP_MAX = 6
private const val NODE_MAX = 2
private val ALPHABET = Regex("[A-Za-z0-9_-]*")
private val ID = Regex("[0-9a-f]{32}")

/** An IPv4 address and port; `0.0.0.0:0`: not known. */
internal data class InviteEp(val ip: String, val port: Int) {
    /** Of an own network or of Tailscale; the rest is the public Internet. */
    val near: Boolean get() = port != 0 && isShareableIpv4(ip)

    /** Four bytes of the address, two of the port. */
    fun bytes(): ByteArray = ByteArray(6).also { out ->
        ip.split('.').forEachIndexed { i, part -> out[i] = part.toInt().toByte() }
        out[4] = (port shr 8).toByte()
        out[5] = port.toByte()
    }

    companion object {
        fun of(bytes: ByteArray) = InviteEp(
            (0..3).joinToString(".") { (bytes[it].toInt() and 0xFF).toString() },
            (bytes[4].toInt() and 0xFF shl 8) or (bytes[5].toInt() and 0xFF)
        )
    }
}

internal data class InviteNode(val id: String, val ep: InviteEp)

/** What a code says; [at] in Unix seconds. [user] and [name] may be empty: show them as plain text. */
internal data class Invite(
    val id: String, val at: Long, val user: String, val name: String,
    val ep: List<InviteEp>, val node: List<InviteNode>
) {
    /** What the search of R6 takes as its first record: the public addresses and the nodes. */
    fun record() = NetRecord(
        "", ByteArray(8), id, ByteArray(65), at, ep.filter { it.port != 0 && !it.near }.map { it.bytes() },
        node.map { it.id }, "", ""
    )

    companion object {
        fun claims(text: String): Boolean = text.startsWith(PREFIX)

        /** Without white space, which chats put into long lines. */
        fun compact(text: String): String = text.filterNot { it == ' ' || it == '\t' || it == '\r' || it == '\n' }

        /** The code, shortened as R13 says until it fits; null when it cannot be written. */
        fun text(value: Invite): String? {
            var v = value
            if (v.ep.size > EP_MAX || v.node.size > NODE_MAX || v.user.bytes() > 64 || v.name.bytes() > 63 ||
                !ID.matches(v.id) || v.node.any { !ID.matches(it.id) }
            ) return null
            fun size() = 29 + v.user.bytes() + v.name.bytes() + 6 * v.ep.size + 22 * v.node.size
            if (size() > BYTES_MAX) v = v.copy(name = border(v.name, NAME_SHORT))
            while (size() > BYTES_MAX && v.node.isNotEmpty()) v = v.copy(node = v.node.dropLast(1))
            while (size() > BYTES_MAX && v.ep.isNotEmpty()) v = v.copy(ep = v.ep.dropLast(1))
            while (size() > BYTES_MAX && v.name.isNotEmpty()) v = v.copy(name = border(v.name, v.name.bytes() - 1))

            val out = ByteArrayOutputStream()
            out.write(1)
            out.write(hex(v.id))
            out.write(ByteBuffer.allocate(4).putInt(v.at.toInt()).array())
            for (word in listOf(v.user, v.name)) {
                out.write(word.bytes())
                out.write(word.toByteArray())
            }
            out.write(v.ep.size)
            v.ep.forEach { out.write(it.bytes()) }
            out.write(v.node.size)
            v.node.forEach {
                out.write(hex(it.id))
                out.write(it.ep.bytes())
            }
            out.write(ByteBuffer.allocate(4).putInt(crc(out.toByteArray())).array())
            return PREFIX + Base64.getUrlEncoder().withoutPadding().encodeToString(out.toByteArray())
        }

        /** Null for anything but a whole, right code. */
        fun parse(text: String): Invite? {
            val t = compact(text)
            if (t.length > TEXT_MAX || !claims(t)) return null
            val word = t.substring(PREFIX.length)
            if (word.length % 4 == 1 || !ALPHABET.matches(word)) return null
            val all = Base64.getUrlDecoder().decode(word)
            if (all.size < 4 || all.size > BYTES_MAX) return null
            val body = all.copyOf(all.size - 4)
            if (ByteBuffer.wrap(all, body.size, 4).int != crc(body)) return null
            return runCatching { fields(ByteBuffer.wrap(body)) }.getOrNull()
        }

        /** Throws, or gives null, for what is not as R13 lays it out. */
        private fun fields(r: ByteBuffer): Invite? {
            fun bytes(size: Int) = ByteArray(size).also { r.get(it) }
            fun count() = r.get().toInt() and 0xFF
            fun word(max: Int): String? {
                val size = count()
                if (size > max) return null
                val text = Charsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(bytes(size))).toString()
                return text.takeIf { it.none(Char::isISOControl) }
            }
            fun ep(): InviteEp? {
                val at = bytes(6)
                val first = at[0].toInt() and 0xFF
                val zero = (0..3).all { at[it].toInt() == 0 }
                val broadcast = (0..3).all { at[it].toInt() == -1 }
                val found = InviteEp.of(at)
                return found.takeUnless { first == 127 || first and 0xF0 == 0xE0 || broadcast || zero && found.port != 0 }
            }
            if (r.get().toInt() != 1) return null
            val id = bytes(16).joinToString("") { "%02x".format(it) }
            val at = r.int.toLong() and 0xFFFFFFFFL
            val user = word(64) ?: return null
            val name = word(63) ?: return null
            val eps = count().takeIf { it <= EP_MAX } ?: return null
            val ep = List(eps) { ep() ?: return null }
            val nodes = count().takeIf { it <= NODE_MAX } ?: return null
            val node = List(nodes) {
                val of = bytes(16).joinToString("") { "%02x".format(it) }
                InviteNode(of, ep() ?: return null)
            }
            return Invite(id, at, user, name, ep, node).takeIf { !r.hasRemaining() }
        }

        private fun String.bytes() = toByteArray().size

        private fun hex(id: String) = ByteArray(16) { id.substring(2 * it, 2 * it + 2).toInt(16).toByte() }

        private fun crc(data: ByteArray): Int = CRC32().apply { update(data) }.value.toInt()

        /** The longest start of [text] of at most [max] bytes that ends between two characters. */
        fun border(text: String, max: Int): String {
            val all = text.toByteArray()
            if (all.size <= max) return text
            var size = maxOf(0, max)
            while (size > 0 && all[size].toInt() and 0xC0 == 0x80) size--
            return String(all, 0, size)
        }
    }
}
