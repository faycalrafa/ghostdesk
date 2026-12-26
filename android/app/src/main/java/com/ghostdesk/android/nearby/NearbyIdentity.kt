package com.ghostdesk.android.nearby

import android.annotation.SuppressLint
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.math.BigInteger
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.net.SocketTimeoutException
import java.security.KeyPairGenerator
import java.security.KeyStore
import java.security.MessageDigest
import java.security.Principal
import java.security.PrivateKey
import java.security.SecureRandom
import java.security.cert.X509Certificate
import java.security.spec.ECGenParameterSpec
import java.util.Calendar
import javax.net.ssl.SSLContext
import javax.net.ssl.SSLEngine
import javax.net.ssl.SSLSocket
import javax.net.ssl.X509ExtendedKeyManager
import javax.net.ssl.X509ExtendedTrustManager
import javax.security.auth.x500.X500Principal

private const val KEYSTORE = "AndroidKeyStore"
private const val ALIAS = "ghostdesk-nearby"

/** How often a blocked read looks at deadlines, answers and cancelling. */
private const val TICK_MS = 100

/** Everything before the coordinates in the usual form of a P-256 key: a named curve and an uncompressed point. */
private val KEY_START = "3059301306072a8648ce3d020106082a8648ce3d03010703420004".chunked(2).map { it.toInt(16).toByte() }.toByteArray()

/**
 * First 32 hexadecimal digits of the SHA-256 of the certificate's public key: what the network calls this device.
 * Nothing else in the certificate has an influence, or someone could try until the digits are another device's.
 * Throws [NearbyException] `identity` for any key that is not P-256 in its usual form.
 */
fun nearbyId(certificate: X509Certificate): String {
    val key = try {
        writtenKey(certificate.tbsCertificate).takeIf { it.contentEquals(certificate.publicKey.encoded) }
    } catch (e: Exception) {
        throw NearbyException("identity", e)
    }
    if (key == null || key.size != KEY_START.size + 64 || !key.copyOf(KEY_START.size).contentEquals(KEY_START)) {
        throw NearbyException("identity")
    }
    return MessageDigest.getInstance("SHA-256").digest(key).take(16).joinToString("") { "%02x".format(it) }
}

/** The public key as the certificate has it. Android's `publicKey` turns unusual forms into the usual one. */
private fun writtenKey(content: ByteArray): ByteArray {
    var at = 0
    /** Moves past a tag and a length, and returns the length. */
    fun header(): Int {
        val first = content[at + 1].toInt() and 0xFF
        val more = if (first < 0x80) 0 else first - 0x80
        var size = if (first < 0x80) first else 0
        for (i in 0 until more) size = size shl 8 or (content[at + 2 + i].toInt() and 0xFF)
        at += 2 + more
        return size
    }
    header()
    // The version may be missing. Then: serial number, algorithm, issuer, validity, subject.
    repeat(if (content[at] == 0xA0.toByte()) 6 else 5) {
        val size = header()
        at += size
    }
    val start = at
    val end = header() + at
    return content.copyOfRange(start, end)
}

/** The device code people compare, `XXXX-XXXX-XXXX-XXXX`; null when [id] is not a device id. */
fun nearbyCode(id: String): String? =
    if (!Regex("[0-9a-f]{32}").matches(id)) null
    else id.take(16).map { if (it in 'a'..'f') it - 32 else it }.joinToString("").chunked(4).joinToString("-")

/** This device's lasting key. The private key itself never leaves the Android Keystore. */
class NearbyIdentity(val key: PrivateKey, val certificate: X509Certificate) {
    val id: String = nearbyId(certificate)

    companion object {
        /**
         * Creates the key the first time. An existing key that cannot be read is an error, not a reason
         * to replace it: other devices know this one by it.
         */
        @Synchronized
        fun load(): NearbyIdentity = try {
            val store = KeyStore.getInstance(KEYSTORE).apply { load(null) }
            if (!store.containsAlias(ALIAS)) create()
            val key = store.getKey(ALIAS, null) as? PrivateKey
            val certificate = store.getCertificate(ALIAS) as? X509Certificate
            if (key == null || certificate == null) throw NearbyException("identity")
            NearbyIdentity(key, certificate)
        } catch (e: NearbyException) {
            throw e
        } catch (e: Exception) {
            throw NearbyException("identity", e)
        }

        private fun create() {
            val from = Calendar.getInstance().apply { add(Calendar.DAY_OF_MONTH, -1) }
            val until = Calendar.getInstance().apply { add(Calendar.YEAR, 100) }
            val spec = KeyGenParameterSpec.Builder(
                ALIAS, KeyProperties.PURPOSE_SIGN or KeyProperties.PURPOSE_VERIFY
            )
                .setAlgorithmParameterSpec(ECGenParameterSpec("secp256r1"))
                .setDigests(
                    KeyProperties.DIGEST_NONE, KeyProperties.DIGEST_SHA256,
                    KeyProperties.DIGEST_SHA384, KeyProperties.DIGEST_SHA512
                )
                .setCertificateSubject(X500Principal("CN=GhostDesk"))
                .setCertificateSerialNumber(BigInteger(126, SecureRandom()).setBit(126))
                .setCertificateNotBefore(from.time)
                .setCertificateNotAfter(until.time)
                .build()
            KeyPairGenerator.getInstance(KeyProperties.KEY_ALGORITHM_EC, KEYSTORE)
                .apply { initialize(spec) }
                .generateKeyPair()
        }
    }
}

/**
 * TLS that presents [identity] and accepts ANY certificate. TLS still proves that the peer holds the key
 * of the certificate it shows, but not who that is: callers must compare [nearbyId] of that certificate
 * with the device they mean, or show its code to the user. Never use this for anything else.
 */
fun nearbySslContext(identity: NearbyIdentity): SSLContext =
    SSLContext.getInstance("TLS").apply { init(arrayOf(OwnKey(identity)), arrayOf(AnyPeer), null) }

private class OwnKey(private val identity: NearbyIdentity) : X509ExtendedKeyManager() {
    private fun alias(types: Array<out String>?) = ALIAS.takeIf { types?.any { it.startsWith("EC") } == true }
    private fun alias(type: String?) = alias(arrayOf(type.orEmpty()))

    override fun chooseClientAlias(types: Array<out String>?, issuers: Array<out Principal>?, socket: Socket?) = alias(types)
    override fun chooseEngineClientAlias(types: Array<out String>?, issuers: Array<out Principal>?, engine: SSLEngine?) = alias(types)
    override fun chooseServerAlias(type: String?, issuers: Array<out Principal>?, socket: Socket?) = alias(type)
    override fun chooseEngineServerAlias(type: String?, issuers: Array<out Principal>?, engine: SSLEngine?) = alias(type)
    override fun getClientAliases(type: String?, issuers: Array<out Principal>?) = alias(type)?.let { arrayOf(it) }
    override fun getServerAliases(type: String?, issuers: Array<out Principal>?) = alias(type)?.let { arrayOf(it) }
    override fun getCertificateChain(alias: String?) = arrayOf(identity.certificate)
    override fun getPrivateKey(alias: String?) = identity.key
}

@SuppressLint("CustomX509TrustManager", "TrustAllX509TrustManager")
private object AnyPeer : X509ExtendedTrustManager() {
    override fun checkClientTrusted(chain: Array<out X509Certificate>?, type: String?) = Unit
    override fun checkClientTrusted(chain: Array<out X509Certificate>?, type: String?, socket: Socket?) = Unit
    override fun checkClientTrusted(chain: Array<out X509Certificate>?, type: String?, engine: SSLEngine?) = Unit
    override fun checkServerTrusted(chain: Array<out X509Certificate>?, type: String?) = Unit
    override fun checkServerTrusted(chain: Array<out X509Certificate>?, type: String?, socket: Socket?) = Unit
    override fun checkServerTrusted(chain: Array<out X509Certificate>?, type: String?, engine: SSLEngine?) = Unit
    override fun getAcceptedIssuers(): Array<X509Certificate> = emptyArray()
}

/** An encrypted connection whose peer is known by [peerId]. */
class NearbyLink internal constructor(
    private val plain: Socket, private val tls: SSLSocket, private val watchdog: NearbyWatchdog
) {
    val peerId: String = nearbyId(tls.session.peerCertificates[0] as X509Certificate)
    internal val address: java.net.InetAddress? get() = plain.inetAddress

    /** Called every [TICK_MS] during a read and after each one. What it throws, the read throws. */
    @Volatile
    var onTick: () -> Unit = {}

    val input: InputStream = object : InputStream() {
        private val source = tls.inputStream

        override fun read(): Int = ByteArray(1).let { if (read(it, 0, 1) < 0) -1 else it[0].toInt() and 0xFF }

        override fun read(buffer: ByteArray, offset: Int, length: Int): Int {
            while (true) {
                val got = try {
                    source.read(buffer, offset, length)
                } catch (_: SocketTimeoutException) {
                    onTick()
                    continue
                }
                onTick()
                return got
            }
        }
    }
    val output: OutputStream = tls.outputStream

    /** The peer has [ms] from now on. The connection is closed soon after, whatever it is blocked in. */
    internal fun allow(ms: Long) = watchdog.allow(ms)
    internal val late: Boolean get() = watchdog.late
    internal fun <T> pause(block: () -> T): T = watchdog.pause(block)

    /** Listens for one tick: a byte the peer sent, -1 when it closed, null when it was silent. */
    fun listen(): Int? = try {
        tls.inputStream.read()
    } catch (_: SocketTimeoutException) {
        null
    }

    /** Drops the connection. Safe from any thread; reads and writes in progress fail. */
    fun abort() {
        watchdog.close()
        plain.closeQuietly()
    }

    /**
     * Says goodbye, then reads what still arrives for up to [lingerMs]: closing with unread data would
     * discard our last message on its way.
     */
    fun finish(lingerMs: Long) {
        val end = System.nanoTime() + lingerMs * 1_000_000
        try {
            tls.close()
            plain.shutdownOutput()
            if (plain !is StreamSocket) {
                val sink = ByteArray(16384)
                while (true) {
                    val left = (end - System.nanoTime()) / 1_000_000
                    if (left <= 0) break
                    plain.soTimeout = left.toInt()
                    if (plain.getInputStream().read(sink) < 0) break
                }
            }
        } catch (_: Exception) {
            // The peer is gone, or the time is up.
        } finally {
            abort()
        }
    }
}

/**
 * Connects to a device and proves that it is [expectedId]. Throws [NearbyException] with `unreachable`,
 * `connection` or `identity`. [onSocket] gets the socket first: closing it ends the attempt.
 */
fun nearbyConnect(
    address: InetAddress,
    port: Int,
    expectedId: String,
    identity: NearbyIdentity,
    clock: () -> Long = ::nearbyClock,
    handshakeMs: Long = HANDSHAKE_MS,
    /** Of the network the address is on. */
    newSocket: () -> Socket = { Socket() },
    onSocket: (Socket) -> Unit = {}
): NearbyLink {
    val plain = newSocket()
    onSocket(plain)
    try {
        plain.connect(InetSocketAddress(address, port), CONNECT_MS)
    } catch (e: Exception) {
        plain.closeQuietly()
        throw NearbyException("unreachable", e)
    }
    val link = secure(plain, identity, clock, handshakeMs, client = true)
    if (link.peerId != expectedId) {
        link.abort()
        throw NearbyException("identity")
    }
    return link
}

/** The receiving side of [nearbyConnect], for an accepted socket. Closes it on failure. */
fun nearbyAccept(
    socket: Socket, identity: NearbyIdentity, clock: () -> Long = ::nearbyClock, handshakeMs: Long = HANDSHAKE_MS
): NearbyLink = secure(socket, identity, clock, handshakeMs, client = false)

/**
 * Secures an already-connected stream-backed socket (such as [StreamSocket]) with mutual TLS.
 * When [expectedId] is non-null, closes and throws [NearbyException] `identity` on mismatch.
 */
fun nearbySecureStream(
    socket: Socket,
    expectedId: String?,
    identity: NearbyIdentity,
    client: Boolean,
    clock: () -> Long = ::nearbyClock,
    handshakeMs: Long = HANDSHAKE_MS
): NearbyLink {
    val link = secure(socket, identity, clock, handshakeMs, client = client)
    if (expectedId != null && link.peerId != expectedId) {
        link.abort()
        throw NearbyException("identity")
    }
    return link
}

private fun secure(plain: Socket, identity: NearbyIdentity, clock: () -> Long, handshakeMs: Long, client: Boolean): NearbyLink {
    val watchdog = NearbyWatchdog(plain, clock).apply { allow(handshakeMs) }
    try {
        plain.tcpNoDelay = true
        plain.soTimeout = handshakeMs.toInt()
        // A context of its own, so no session is ever resumed from another connection.
        val tls = nearbySslContext(identity).socketFactory
            .createSocket(plain, plain.inetAddress.hostAddress, plain.port, false) as SSLSocket
        tls.useClientMode = client
        if (!client) tls.needClientAuth = true
        tls.enabledProtocols = tls.supportedProtocols.filter { it == "TLSv1.2" || it == "TLSv1.3" }.toTypedArray()
        tls.startHandshake()
        tls.soTimeout = TICK_MS
        return NearbyLink(plain, tls, watchdog) // whoever uses it sets the next deadline
    } catch (e: Exception) {
        watchdog.close()
        plain.closeQuietly()
        throw e as? NearbyException ?: NearbyException("connection", e)
    }
}

private const val CONNECT_MS = 5_000
internal const val HANDSHAKE_MS = 10_000L
