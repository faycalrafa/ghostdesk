package com.ghostdesk.android.nearby

import java.net.InetAddress
import java.security.MessageDigest
import java.security.SecureRandom

/* The text of a QR code and the codes this phone shows (contract R5 in icm/docs/reach.md): the same rules as
 * tr_nearby_qr.c. */

private const val PREFIX = "lightsout://add?"
private const val TEXT_MAX = 1024
private const val LIFE_MS = 5 * 60 * 1000L
private const val WRONG_MAX = 5
private const val WRONG_MS = 10 * 60 * 1000L
private val TOKEN = Regex("[0-9a-f]{32}")

/** `k=f` asks to become friends, `k=d` to join the account. */
enum class QrKind(val letter: String) { FRIEND("f"), DEVICE("d") }

data class QrAddress(val ip: String, val port: Int)

/** What a code says. [user] is chosen by whoever made it and may be empty: show it as plain text. */
data class QrAdd(val kind: QrKind, val id: String, val user: String, val token: String, val addresses: List<QrAddress>) {
    override fun toString() = "QrAdd($kind, $id)" // never the token
}

object NearbyQr {
    /** Whether [text] claims to add somebody; [parse] still has to agree. */
    fun claims(text: String): Boolean = text.startsWith(PREFIX)

    fun text(add: QrAdd): String = PREFIX + "v=1&k=${add.kind.letter}&id=${add.id}&u=${encode(add.user)}&t=${add.token}&a=" +
        add.addresses.joinToString(",") { "${it.ip}:${it.port}" }

    /** Null for anything that is not exactly a code of this version with addresses of our own networks. */
    fun parse(text: String): QrAdd? {
        if (text.length > TEXT_MAX || !claims(text)) return null
        val fields = HashMap<String, String>()
        for (part in text.substring(PREFIX.length).split('&')) {
            val at = part.indexOf('=')
            if (at < 1 || fields.put(part.substring(0, at), part.substring(at + 1)) != null) return null
        }
        if (fields.keys != setOf("v", "k", "id", "u", "t", "a") || fields["v"] != "1") return null
        val kind = QrKind.entries.find { it.letter == fields["k"] } ?: return null
        val id = fields.getValue("id")
        val token = fields.getValue("t")
        val user = decode(fields.getValue("u")) ?: return null
        if (nearbyCode(id) == null || !TOKEN.matches(token) || user.toByteArray().size > NEARBY_NAME_MAX) return null
        val list = fields.getValue("a").let { if (it.isEmpty()) emptyList() else it.split(',') }
        if (list.size > NEARBY_PEER_IPS_MAX) return null
        val addresses = list.map { address(it) ?: return null }
        return QrAdd(kind, id, user, token, addresses)
    }

    private fun address(text: String): QrAddress? {
        val ip = text.substringBeforeLast(':', "")
        val port = text.substringAfterLast(':')
        if (!isShareableIpv4(ip) || port.length !in 1..5 || port.any { it !in '0'..'9' }) return null
        return port.toInt().takeIf { it in 1..65535 }?.let { QrAddress(ip, it) }
    }

    private fun plain(c: Char) = c in 'a'..'z' || c in 'A'..'Z' || c in '0'..'9' || c in "-._~"

    private fun encode(text: String): String = buildString {
        for (byte in text.toByteArray()) {
            val c = (byte.toInt() and 0xFF).toChar()
            if (plain(c)) append(c) else append('%').append("%02X".format(c.code))
        }
    }

    private fun decode(text: String): String? {
        val bytes = java.io.ByteArrayOutputStream()
        var at = 0
        while (at < text.length) {
            val c = text[at]
            if (c == '%') {
                if (at + 2 >= text.length) return null
                val high = Character.digit(text[at + 1], 16)
                val low = Character.digit(text[at + 2], 16)
                if (high < 0 || low < 0) return null
                bytes.write(high * 16 + low)
                at += 3
            } else {
                if (!plain(c)) return null
                bytes.write(c.code)
                at++
            }
        }
        val decoded = runCatching {
            Charsets.UTF_8.newDecoder().decode(java.nio.ByteBuffer.wrap(bytes.toByteArray())).toString()
        }.getOrNull()
        return decoded?.takeIf { word -> word.none { Character.isISOControl(it) } }
    }

    internal fun ip(address: QrAddress): InetAddress = InetAddress.getByName(address.ip) // checked: digits only
}

/** The shown codes, one for each kind: held in memory only, good once. Safe from any thread. */
class NearbyQrCodes(private val clock: () -> Long = ::nearbyClock) {
    private class Shown(val token: String, val until: Long)

    private val shown = HashMap<QrKind, Shown>()
    private val wrong = ArrayDeque<Long>()

    /** A new token, which replaces the one of this kind. */
    @Synchronized
    fun show(kind: QrKind): String {
        val bytes = ByteArray(16).also { SecureRandom().nextBytes(it) }
        val token = bytes.joinToString("") { "%02x".format(it) }
        shown[kind] = Shown(token, clock() + LIFE_MS)
        return token
    }

    @Synchronized
    fun hide(kind: QrKind) {
        shown.remove(kind)
    }

    /** True once for the shown token. The fifth wrong one within 10 min ends all. */
    @Synchronized
    fun take(kind: QrKind, token: String): Boolean {
        val now = clock()
        val code = shown[kind]?.takeIf { now < it.until }
        if (code != null && MessageDigest.isEqual(code.token.toByteArray(), token.toByteArray())) {
            shown.remove(kind)
            return true
        }
        wrong.addLast(now)
        while (wrong.size > WRONG_MAX) wrong.removeFirst()
        if (wrong.size == WRONG_MAX && now - wrong.first() < WRONG_MS) {
            shown.clear()
            wrong.clear()
        }
        return false
    }
}
