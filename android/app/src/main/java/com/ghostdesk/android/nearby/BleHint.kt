package com.ghostdesk.android.nearby

import java.nio.ByteBuffer
import java.security.MessageDigest
import java.security.SecureRandom
import java.util.UUID
import javax.crypto.Mac
import javax.crypto.spec.SecretKeySpec

const val BLE_SERVICE_UUID_STRING = "000b8e9e-40eb-476e-93cd-23d27e4d3d17"
val BLE_SERVICE_UUID: UUID = UUID.fromString(BLE_SERVICE_UUID_STRING)

const val BLE_AD_LEN = 10
const val BLE_HINT_LEN = 6
const val BLE_AD_VERSION = 1

const val BLE_FLAG_DESKTOP = 0x01
const val BLE_FLAG_STRANGERS = 0x02
const val BLE_FLAG_HOST = 0x04

private const val BLE_HOUR_SECONDS = 3600L
private const val HMAC_SHA256 = "HmacSHA256"
private val BLE_HKDF_INFO = "ghostdesk-ble-v1".toByteArray(Charsets.UTF_8)
private val random = SecureRandom()

/**
 * 10-byte BLE service data payload (B1):
 * `[1 version=1][2 PSM big-endian][1 flags][6 hint]`.
 */
data class BleAd(
    val version: Int,
    val psm: Int,
    val flags: Int,
    val hint: ByteArray
) {
    /** Encodes this advertisement into its 10-byte big-endian wire representation. */
    fun encode(): ByteArray {
        require(version in 0..0xFF) { "version out of range: $version" }
        require(psm in 0..0xFFFF) { "psm out of range: $psm" }
        require(flags in 0..0xFF) { "flags out of range: $flags" }
        require(hint.size == BLE_HINT_LEN) { "hint must be $BLE_HINT_LEN bytes" }
        val out = ByteArray(BLE_AD_LEN)
        out[0] = version.toByte()
        out[1] = (psm ushr 8).toByte()
        out[2] = psm.toByte()
        out[3] = flags.toByte()
        System.arraycopy(hint, 0, out, 4, BLE_HINT_LEN)
        return out
    }

    override fun equals(other: Any?): Boolean {
        if (this === other) return true
        if (other !is BleAd) return false
        return version == other.version && psm == other.psm && flags == other.flags && hint.contentEquals(other.hint)
    }

    override fun hashCode(): Int {
        var result = version
        result = 31 * result + psm
        result = 31 * result + flags
        result = 31 * result + hint.contentHashCode()
        return result
    }

    companion object {
        /** Decodes a 10-byte BLE advertisement; returns null if malformed or wrong version. */
        fun decode(bytes: ByteArray): BleAd? {
            if (bytes.size != BLE_AD_LEN) return null
            val version = bytes[0].toInt() and 0xFF
            if (version != BLE_AD_VERSION) return null
            val psm = ((bytes[1].toInt() and 0xFF) shl 8) or (bytes[2].toInt() and 0xFF)
            val flags = bytes[3].toInt() and 0xFF
            val hint = bytes.copyOfRange(4, BLE_AD_LEN)
            return BleAd(version, psm, flags, hint)
        }
    }
}

private fun hmacSha256(key: ByteArray, data: ByteArray): ByteArray {
    val mac = Mac.getInstance(HMAC_SHA256)
    mac.init(SecretKeySpec(key, HMAC_SHA256))
    return mac.doFinal(data)
}

/**
 * Derives the 32-byte BLE hint key from [secret] using RFC 5869 HKDF-SHA-256:
 * `ikm = UTF-8(secret)`, `salt = ""` (32 zero bytes), `info = "ghostdesk-ble-v1"`, `len = 32`.
 */
fun bleHintKey(secret: String): ByteArray {
    val ikm = secret.toByteArray(Charsets.UTF_8)
    val salt = ByteArray(32)
    val prk = hmacSha256(salt, ikm)
    return try {
        val infoWithCounter = ByteArray(BLE_HKDF_INFO.size + 1)
        System.arraycopy(BLE_HKDF_INFO, 0, infoWithCounter, 0, BLE_HKDF_INFO.size)
        infoWithCounter[BLE_HKDF_INFO.size] = 0x01
        hmacSha256(prk, infoWithCounter)
    } finally {
        ikm.fill(0)
        prk.fill(0)
    }
}

private fun bleHintForHour(key: ByteArray, hour: Long): ByteArray {
    val msg = ByteBuffer.allocate(8).putLong(hour).array()
    return hmacSha256(key, msg).copyOf(BLE_HINT_LEN)
}

/** Returns the 6-byte rotating account hint for [unixSeconds]. */
fun bleHintAt(key: ByteArray, unixSeconds: Long): ByteArray {
    val hour = if (unixSeconds < 0L) 0L else unixSeconds / BLE_HOUR_SECONDS
    return bleHintForHour(key, hour)
}

/** Constant-time match of [hint] against `hour - 1`, `hour`, and `hour + 1` (guarding `hour == 0`). */
fun bleHintMatches(key: ByteArray, unixSeconds: Long, hint: ByteArray): Boolean {
    if (hint.size != BLE_HINT_LEN) return false
    val hour = if (unixSeconds < 0L) 0L else unixSeconds / BLE_HOUR_SECONDS
    var matched = false
    if (hour > 0L) {
        matched = MessageDigest.isEqual(bleHintForHour(key, hour - 1L), hint) || matched
    }
    matched = MessageDigest.isEqual(bleHintForHour(key, hour), hint) || matched
    if (hour < Long.MAX_VALUE) {
        matched = MessageDigest.isEqual(bleHintForHour(key, hour + 1L), hint) || matched
    }
    return matched
}

/** Whether to dial [ad]: matches our account hint window, or [looking] and open to strangers (`0x02`). */
fun bleShouldConnect(key: ByteArray?, unixSeconds: Long, looking: Boolean, ad: BleAd): Boolean {
    if (ad.version != BLE_AD_VERSION || ad.psm !in 1..0xFFFF || ad.hint.size != BLE_HINT_LEN) return false
    if (key != null && bleHintMatches(key, unixSeconds, ad.hint)) return true
    return looking && (ad.flags and BLE_FLAG_STRANGERS) != 0
}

/** 6 random bytes for devices without an account, rotated every hour. */
internal fun bleRandomHint(): ByteArray = ByteArray(BLE_HINT_LEN).also(random::nextBytes)
