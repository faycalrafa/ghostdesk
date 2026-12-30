package com.ghostdesk.android

import com.ghostdesk.android.nearby.NearbyEvents
import com.ghostdesk.android.nearby.NearbyIdentity
import com.ghostdesk.android.nearby.NearbyOffer
import com.ghostdesk.android.nearby.NearbyResult
import com.ghostdesk.android.nearby.NearbySource
import com.ghostdesk.android.nearby.NearbyStore
import com.ghostdesk.android.nearby.NearbyTicket
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.security.KeyPairGenerator
import java.security.Signature
import java.security.cert.CertificateFactory
import java.security.cert.X509Certificate
import java.security.spec.ECGenParameterSpec
import java.util.concurrent.CompletableFuture
import java.util.concurrent.TimeUnit

/** The certificates in a file of `tests/fixtures`. */
fun certificates(file: String): List<ByteArray> {
    val text = Recorder::class.java.getResource("/$file")!!.readText()
    return text.split("(?=-----BEGIN)".toRegex()).filter { it.startsWith("-----") }.map { it.toByteArray() }
}

fun certificate(bytes: ByteArray) =
    CertificateFactory.getInstance("X.509").generateCertificate(ByteArrayInputStream(bytes)) as X509Certificate

/** Made with OpenSSL. Its key was thrown away. */
val storedCertificate: X509Certificate by lazy { certificate(certificates("nearby-device.pem").single()) }

/** A new key in the stored certificate: Java can sign one but offers no way to build it. */
fun testIdentity(): NearbyIdentity {
    fun der(tag: Int, body: ByteArray): ByteArray {
        val size = when {
            body.size < 128 -> byteArrayOf(body.size.toByte())
            else -> byteArrayOf(0x82.toByte(), (body.size shr 8).toByte(), body.size.toByte())
        }
        return byteArrayOf(tag.toByte()) + size + body
    }
    val keys = KeyPairGenerator.getInstance("EC").apply { initialize(ECGenParameterSpec("secp256r1")) }.generateKeyPair()
    val content = storedCertificate.tbsCertificate
    val old = storedCertificate.publicKey.encoded
    val at = (0..content.size - old.size).first { content.copyOfRange(it, it + old.size).contentEquals(old) }
    keys.public.encoded.copyInto(content, at)
    val signature = Signature.getInstance("SHA256withECDSA").run { initSign(keys.private); update(content); sign() }
    val algorithm = der(0x30, der(0x06, byteArrayOf(0x2A, 0x86.toByte(), 0x48, 0xCE.toByte(), 0x3D, 4, 3, 2)))
    return NearbyIdentity(keys.private, certificate(der(0x30, content + algorithm + der(0x03, byteArrayOf(0) + signature))))
}

fun source(name: String, bytes: ByteArray, size: Long = bytes.size.toLong()) =
    NearbySource(name, size) { ByteArrayInputStream(bytes) }

class MemoryStore(var free: Long = Long.MAX_VALUE, var problem: Exception? = null) : NearbyStore {
    var onWrite: () -> Unit = {}
    var crash: Error? = null
    val saved = LinkedHashMap<String, ByteArray>()
    val discarded = mutableListOf<String>()

    override fun freeBytes() = free
    override fun create(name: String) = object : NearbyStore.Saver {
        private val bytes = ByteArrayOutputStream()
        override fun write(buffer: ByteArray, count: Int) {
            onWrite()
            problem?.let { throw it }
            crash?.let { throw it }
            bytes.write(buffer, 0, count)
        }
        override fun commit() { saved[name] = bytes.toByteArray() }
        override fun discard() { discarded += name }
    }
}

/** Remembers what happened; [respond] runs when a request arrives. */
class Recorder(private val respond: (NearbyTicket) -> Unit = {}) : NearbyEvents {
    val request = CompletableFuture<Pair<String, NearbyOffer>>()
    val direct = CompletableFuture<Pair<String, NearbyOffer>>()
    val active = CompletableFuture<Unit>()
    val end = CompletableFuture<NearbyResult>()

    @Volatile
    var bytes = 0L

    override fun onRequest(peerId: String, offer: NearbyOffer, ticket: NearbyTicket) {
        request.complete(peerId to offer)
        respond(ticket)
    }
    override fun onDirect(peerId: String, offer: NearbyOffer, ticket: NearbyTicket) { direct.complete(peerId to offer) }
    override fun onActive() { active.complete(Unit) }
    override fun onProgress(bytes: Long) { this.bytes = bytes }
    override fun onEnd(result: NearbyResult) { check(end.complete(result)) { "ended twice" } }
}

/** Runs [block] on a thread of its own. */
fun <T> background(block: () -> T): CompletableFuture<T> = CompletableFuture<T>().also { future ->
    Thread { runCatching(block).fold(future::complete, future::completeExceptionally) }.apply { isDaemon = true }.start()
}

fun <T> CompletableFuture<T>.soon(): T = get(20, TimeUnit.SECONDS)

/** Files in [folder], written under a name of their own until they are complete, as NearbyStorage does. */
class PartStore(val folder: java.io.File) : NearbyStore {
    @Volatile var onWrite: () -> Unit = {}
    override fun freeBytes() = Long.MAX_VALUE
    fun parts(): List<String> = folder.list().orEmpty().filter { it.endsWith(".part") }
    override fun drop(location: String) { java.io.File(location).takeIf { it.name.endsWith(".part") }?.delete() }
    override fun create(name: String) = Part(name, java.io.File(folder.apply { mkdirs() }, "${System.nanoTime()}.part"), 0)
    override fun reopen(location: String, at: Long, name: String) =
        java.io.File(location).takeIf { it.isFile && it.length() >= at }?.let { Part(name, it, at) }

    inner class Part(private val name: String, private val part: java.io.File, at: Long) : NearbyStore.Saver {
        private val out = java.io.RandomAccessFile(part, "rw").apply { setLength(at); seek(at) }
        private var target: java.io.File? = null
        override fun write(buffer: ByteArray, count: Int) { onWrite(); out.write(buffer, 0, count) }
        override fun commit() {
            out.close()
            target = java.io.File(folder, name).also { check(part.renameTo(it)) }
        }
        override fun discard() { out.close(); part.delete() }
        override fun keep(): String { out.close(); return part.path }
        override val location: String get() = (target ?: part).path
    }
}
