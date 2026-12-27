package com.ghostdesk.android.reach

/**
 * The shared reach library (icm/docs/reach.md). When `liblo.so` cannot be loaded, [available] is false and
 * every function returns null.
 */
object ReachNative {
    val available: Boolean = try {
        System.loadLibrary("lo")
        true
    } catch (_: UnsatisfiedLinkError) {
        false
    }

    class FindKeys(
        val f: ByteArray,
        val signSeed: ByteArray,
        val signPublic: ByteArray,
        val seal: ByteArray,
        val nostrSecret: ByteArray,
        val nostrPublic: ByteArray,
    )

    /** Keys from the folded username and the 16 lower-case hex digits of the device code. */
    fun findKeys(userFolded: String, code16: String): FindKeys? {
        if (!available) return null
        val all = nativeFindKeys(userFolded.encodeToByteArray(), code16.encodeToByteArray()) ?: return null
        fun part(i: Int) = all.copyOfRange(i * KEY, (i + 1) * KEY)
        return FindKeys(part(0), part(1), part(2), part(3), part(4), part(5)).also { all.fill(0) }
    }

    fun seal(key: ByteArray, nonce: ByteArray, data: ByteArray): ByteArray? =
        if (available) nativeSeal(key, nonce, data) else null

    fun open(key: ByteArray, sealed: ByteArray): ByteArray? = if (available) nativeOpen(key, sealed) else null

    fun wipe(data: ByteArray) = data.fill(0)

    /** Private router addresses at TTL 2 and 3, four bytes each; null when the sockets are refused. */
    fun traceOuter(timeoutMs: Int): List<ByteArray>? {
        if (!available) return null
        val all = nativeTraceOuter(timeoutMs) ?: return null
        return List(all.size / 4) { all.copyOfRange(it * 4, it * 4 + 4) }
    }

    private const val KEY = 32

    private external fun nativeFindKeys(user: ByteArray, code: ByteArray): ByteArray?
    private external fun nativeSeal(key: ByteArray, nonce: ByteArray, data: ByteArray): ByteArray?
    private external fun nativeOpen(key: ByteArray, sealed: ByteArray): ByteArray?
    private external fun nativeTraceOuter(timeoutMs: Int): ByteArray?
}
