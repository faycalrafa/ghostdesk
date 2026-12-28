package com.ghostdesk.android.link

import com.ghostdesk.android.reach.ReachNative
import com.ghostdesk.android.reach.RelayClient
import java.nio.ByteBuffer
import java.security.SecureRandom
import javax.crypto.Cipher
import javax.crypto.Mac
import javax.crypto.spec.GCMParameterSpec
import javax.crypto.spec.SecretKeySpec

/* The keys, sealed messages and relays of the control link (contract R15), as site/r/link.js. */

internal const val LINK_PHONE_CODE = "0000000000000001"
internal const val LINK_PAGE_CODE = "0000000000000002"
internal const val LINK_KIND = 20445

/** The first four of the usual relays, on both sides; an own relay list of the phone is not used here. */
internal val LINK_RELAYS = listOf("wss://relay.damus.io", "wss://nos.lol", "wss://relay.primal.net", "wss://nostr.mom")
private const val IV = 12
private const val TAG_BITS = 128
private const val PING_MS = 25_000L

internal class LinkKeys(val f: ByteArray, val nostrSecret: ByteArray, val nostrPublic: ByteArray)

internal class LinkEvent(val kind: Int, val to: ByteArray, val content: ByteArray)

/** What the shared reach library does for the link. */
internal interface LinkCrypto {
    fun keys(user: String, code: String): LinkKeys?

    /** The relay message of an event for [to], signed with a fresh key from the 64 bytes [random]. */
    fun event(random: ByteArray, created: Long, to: ByteArray, content: ByteArray): ByteArray?
    fun subscribe(own: ByteArray, now: Long): ByteArray?

    /** A relay message with a good event, else null. */
    fun read(message: ByteArray): LinkEvent?
}

internal object NativeLinkCrypto : LinkCrypto {
    override fun keys(user: String, code: String) =
        ReachNative.findKeys(user, code)?.let { LinkKeys(it.f, it.nostrSecret, it.nostrPublic) }

    override fun event(random: ByteArray, created: Long, to: ByteArray, content: ByteArray) =
        if (ReachNative.available) ReachNative.nostrEvent(random, LINK_KIND, created, to, 0, content) else null

    // Its filter for knocks is the one of R15: kind 20445 for this key, the last 90 s.
    override fun subscribe(own: ByteArray, now: Long) =
        if (ReachNative.available) ReachNative.nostrReq(own, now, now) else null

    override fun read(message: ByteArray): LinkEvent? {
        val event = (if (ReachNative.available) ReachNative.nostrRead(message) else null) ?: return null
        // [kind 4][created 8][to 32][id 64][content]
        return LinkEvent(ByteBuffer.wrap(event).int, event.copyOfRange(12, 44), event.copyOfRange(108, event.size))
    }
}

/** E, the key of the messages, from the phone's find secret. */
internal fun linkKey(f: ByteArray): ByteArray =
    Mac.getInstance("HmacSHA256").run { init(SecretKeySpec(f, "HmacSHA256")); doFinal("link".toByteArray()) }

private fun cipher(mode: Int, key: ByteArray, iv: ByteArray, from: String) = Cipher.getInstance("AES/GCM/NoPadding").apply {
    init(mode, SecretKeySpec(key, "AES"), GCMParameterSpec(TAG_BITS, iv))
    updateAAD(from.toByteArray())
}

/** [12 random][ciphertext and tag]; [from] is `phone` or `page`, who sends. */
internal fun linkSeal(key: ByteArray, text: String, from: String, iv: ByteArray): ByteArray =
    iv + cipher(Cipher.ENCRYPT_MODE, key, iv, from).doFinal(text.toByteArray())

/** The text, or null when the key, the sender or a byte is wrong. */
internal fun linkOpen(key: ByteArray, sealed: ByteArray, from: String): String? {
    if (sealed.size <= IV + TAG_BITS / 8) return null
    return runCatching {
        String(cipher(Cipher.DECRYPT_MODE, key, sealed.copyOf(IV), from).doFinal(sealed, IV, sealed.size - IV))
    }.getOrNull()
}

/**
 * The relays of one link, from [start] to [close]. [deliver] gets each text of the page that was sealed for this link,
 * on a relay's thread; one from several relays comes several times.
 */
internal class LinkWire private constructor(
    private val crypto: LinkCrypto, private val phone: LinkKeys, private val page: LinkKeys, private val deliver: (String) -> Unit
) {
    private val key = linkKey(phone.f)
    private val random = SecureRandom()
    private var relays = emptyList<RelayClient>()

    fun start() {
        relays = LINK_RELAYS.map { url ->
            RelayClient(url, { PING_MS }, ::subscribe, ::message, {}).also { it.start() }
        }
    }

    fun send(text: String) {
        val sealed = linkSeal(key, text, "phone", ByteArray(IV).also(random::nextBytes))
        val event = crypto.event(ByteArray(64).also(random::nextBytes), System.currentTimeMillis() / 1000, page.nostrPublic, sealed)
        if (event != null) relays.forEach { it.send(event) }
    }

    fun ping() = relays.forEach { it.ping() }

    fun close() {
        relays.forEach { it.close() }
        relays = emptyList()
        key.fill(0)
        phone.f.fill(0)
        phone.nostrSecret.fill(0)
    }

    private fun subscribe(relay: RelayClient) {
        crypto.subscribe(phone.nostrPublic, System.currentTimeMillis() / 1000)?.let { relay.send(it) }
    }

    private fun message(text: ByteArray) {
        val event = crypto.read(text) ?: return
        if (event.kind != LINK_KIND || !event.to.contentEquals(phone.nostrPublic)) return
        deliver(linkOpen(key, event.content, "page") ?: return)
    }

    companion object {
        /** [secret] is the 64 hex digits S of the link; null without the library. */
        fun of(secret: String, crypto: LinkCrypto, deliver: (String) -> Unit): LinkWire? {
            val phone = crypto.keys(secret, LINK_PHONE_CODE) ?: return null
            val page = crypto.keys(secret, LINK_PAGE_CODE) ?: return null
            return LinkWire(crypto, phone, page, deliver)
        }
    }
}
