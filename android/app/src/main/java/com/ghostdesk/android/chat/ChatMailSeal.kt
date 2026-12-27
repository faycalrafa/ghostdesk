package com.ghostdesk.android.chat

import com.ghostdesk.android.nearby.Person
import com.ghostdesk.android.nearby.PersonCard
import com.ghostdesk.android.nearby.PersonKeys
import java.nio.ByteBuffer
import java.security.GeneralSecurityException
import java.security.MessageDigest
import java.security.SecureRandom
import javax.crypto.Cipher
import javax.crypto.Mac
import javax.crypto.spec.GCMParameterSpec
import javax.crypto.spec.SecretKeySpec
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put

/* A message sealed for one person, as gd_mail.c (contract R7): 0x01, an ephemeral P-256 point, a nonce, AES-256-GCM over
 * [length][JSON][media] with the job's id as additional data, and the tag. */

private const val POINT = 65
private const val NONCE = 12
private const val TAG_BYTES = 16
private const val HEAD = 1 + POINT + NONCE
private const val MAIL_JSON_MAX = 65536
private const val KEYS = 5 // the present one and the earlier ones
internal const val MAIL_MEDIA_MAX = 1 shl 20

/** The most a sealed job may be, as GD_NODE_DATA_MAX. */
internal const val MAIL_DATA_MAX = 1_200_000

internal fun chatJobId(writer: String, receiver: String, message: String): String =
    MessageDigest.getInstance("SHA-256").digest("lightsout-job-v1\n$writer\n$receiver\n$message".toByteArray())
        .joinToString("") { "%02x".format(it.toInt() and 0xFF) }

private fun signedText(job: String) = "lightsout-mail-v1\n$job".toByteArray()

/** A job that opened: the writer's verified card, the message and the bytes of a small file. */
internal class ChatMailJob(val card: PersonCard, val message: JsonObject, val media: ByteArray)

private fun hmac(key: ByteArray, data: ByteArray): ByteArray =
    Mac.getInstance("HmacSHA256").run { init(SecretKeySpec(key, "HmacSHA256")); doFinal(data) }

/** HKDF-SHA-256, one block: the salt is the ephemeral point. */
private fun mailKey(shared: ByteArray, point: ByteArray): ByteArray =
    hmac(hmac(point, shared), "lightsout-mail-v1".toByteArray() + 1.toByte())

private fun gcm(mode: Int, key: ByteArray, nonce: ByteArray, job: String, data: ByteArray, from: Int): ByteArray =
    Cipher.getInstance("AES/GCM/NoPadding").run {
        init(mode, SecretKeySpec(key, "AES"), GCMParameterSpec(TAG_BYTES * 8, nonce))
        updateAAD(job.toByteArray())
        doFinal(data, from, data.size - from)
    }

/** Seals [message], whose id is [messageId], for the person of [to]. The job's id and its bytes; null on failure. */
internal fun chatMailSeal(
    writer: Person, to: PersonCard, messageId: String, message: JsonObject, media: ByteArray
): Pair<String, ByteArray>? {
    if (media.size > MAIL_MEDIA_MAX) return null
    val card = writer.card.value
    val job = chatJobId(card.id, to.id, messageId)
    val head = buildJsonObject {
        put("v", 1)
        put("person", Json.encodeToJsonElement(PersonCard.serializer(), card))
        put("sig", writer.sign(signedText(job)) ?: return null)
        put("msg", message)
    }.toString().toByteArray()
    if (head.size > MAIL_JSON_MAX) return null
    return try {
        val (point, shared) = PersonKeys.ephemeral(to.key) ?: return null
        val nonce = ByteArray(NONCE).also(SecureRandom()::nextBytes)
        val plain = ByteBuffer.allocate(4 + head.size + media.size).putInt(head.size).put(head).put(media).array()
        val sealed = gcm(Cipher.ENCRYPT_MODE, mailKey(shared, point), nonce, job, plain, 0)
        val out = byteArrayOf(1) + point + nonce + sealed
        if (out.size <= MAIL_DATA_MAX) job to out else null
    } catch (_: GeneralSecurityException) {
        null
    }
}

/**
 * Null unless the job opens with the present key or an earlier one, the card is valid, its key signed the job, and [job]
 * is the one of this writer, receiver and message.
 */
internal fun chatMailOpen(receiver: Person, data: ByteArray, job: String): ChatMailJob? {
    if (data.size < HEAD + TAG_BYTES + 4 || data.size > HEAD + TAG_BYTES + 4 + MAIL_JSON_MAX + MAIL_MEDIA_MAX ||
        data[0] != 1.toByte() || job.length != 64
    ) return null
    val point = data.copyOfRange(1, 1 + POINT)
    val nonce = data.copyOfRange(1 + POINT, HEAD)
    var to = ""
    var plain: ByteArray? = null
    for (i in 0 until KEYS) {
        val (shared, id) = receiver.agree(i, point) ?: continue
        plain = try {
            gcm(Cipher.DECRYPT_MODE, mailKey(shared, point), nonce, job, data, HEAD)
        } catch (_: GeneralSecurityException) {
            continue
        }
        to = id
        break
    }
    val bytes = plain ?: return null
    if (bytes.size < 4) return null
    val length = ByteBuffer.wrap(bytes).int
    if (length !in 1..MAIL_JSON_MAX || length > bytes.size - 4 || bytes.size - 4 - length > MAIL_MEDIA_MAX) return null
    return runCatching {
        val root = Json.parseToJsonElement(String(bytes, 4, length)) as JsonObject
        val message = root["msg"] as JsonObject
        fun text(o: JsonObject, key: String) = (o[key] as? JsonPrimitive)?.takeIf { it.isString }?.content.orEmpty()
        val card = PersonCard.parse(root["person"] as JsonObject) ?: return null
        val right = (root["v"] as? JsonPrimitive)?.takeIf { !it.isString }?.longOrNull == 1L &&
            PersonKeys.verify(card.key, text(root, "sig"), signedText(job)) &&
            chatJobId(card.id, to, text(message, "id")) == job
        ChatMailJob(card, message, bytes.copyOfRange(4 + length, bytes.size)).takeIf { right }
    }.getOrNull()
}
