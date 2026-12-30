package com.ghostdesk.android.reach

import com.ghostdesk.android.chat.ChatMail
import com.ghostdesk.android.chat.ChatRelay
import com.ghostdesk.android.data.NearbyWho
import com.ghostdesk.android.data.SettingsRepository
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyFriends
import com.ghostdesk.android.nearby.NearbyIdentity
import com.ghostdesk.android.nearby.NearbyTrust
import java.io.File
import java.net.Socket
import java.security.KeyFactory
import java.security.MessageDigest
import java.security.Signature
import java.security.spec.X509EncodedKeySpec
import kotlinx.serialization.json.JsonObject

/* What NetHub tells the screens, what it needs from the app, and the check of a record's signature. */

/** `services.net` of the computers. [nat] is empty while not known. */
data class NetState(
    val on: Boolean = false, val state: String = "off", val relays: Int = 0, val dht: Boolean = false,
    val nat: String = "", val relayList: List<String> = emptyList(),
    val relayLimit: String = "", val relayLimitTill: Long = 0L
)

/** Notice shown on the Devices page when a server limit stops relay traffic. */
internal fun relayLimitNotice(what: String): String? =
    if (what == "month" || what == "server") {
        "Your server's traffic for this month is used up. Direct connections still work."
    } else null

data class NetFound(val id: String, val name: String, val user: String)

enum class NetKind { OWN, FRIEND, ASKS, FIND }

/** One device to look for. */
data class NetKnown(val kind: NetKind, val id: String, val person: String, val user: String, val name: String)

/** What the net thread needs from the app. Any of these is called on it, but [received] and [done]. */
internal interface NetHost {
    val dir: File
    /** Only a test sets it: `dht=host:port,...;stun=host:port,...`, and then never the real relays. */
    val testServers: String? get() = null
    fun id(): String
    /** SubjectPublicKeyInfo of the device key. */
    fun publicKey(): ByteArray
    fun sign(message: ByteArray): ByteArray
    fun name(): String
    /** Empty without an account. */
    fun user(): String
    fun who(): NearbyWho
    fun enabled(): Boolean
    fun relayList(): List<String>
    fun known(): List<NetKnown>
    /** Paired or a friend. */
    fun friendly(id: String): Boolean
    fun blocked(id: String): Boolean
    fun listed(): List<NearbyDevice>
    /** Who has an open `reach` channel and is a node. */
    fun nodes(): List<String>
    /** A stream to [id] that this side knocked for. */
    fun link(id: String, name: String, user: String, socket: Socket)
    /** A stream that [id] opened to this phone. */
    fun incoming(socket: Socket, id: String)
    /** A stream to [id] runs over the Internet. */
    fun met(id: String)
    /** A sealed job from a relay; when taken: the devices of its writer and the `done` for them. */
    fun received(job: String, data: ByteArray): Pair<List<String>, String>?
    fun done(json: JsonObject)
    /** A sealed job given through a master was kept by a caching node (R19). */
    fun kept(job: String) {}
    /** A knock came; the phone may be asleep. */
    fun awake() {}
    /** Built-in relay/masters.json text from app assets, if supplied. */
    fun builtinMasters(): String? = null
    /** Compact zone1970.tab `zone lat lon` text from app assets, if supplied. */
    fun zones(): String? = null
}

/** SubjectPublicKeyInfo of an uncompressed P-256 point, up to the point. */
private val SPKI = "3059301306072a8648ce3d020106082a8648ce3d030107034200".chunked(2).map { it.toInt(16).toByte() }.toByteArray()

/** True when [id] is the id of [key] and [signature] is its signature over [message]. */
internal fun netCheck(id: String, key: ByteArray, message: ByteArray, signature: ByteArray): Boolean = runCatching {
    val spki = SPKI + key
    val own = MessageDigest.getInstance("SHA-256").digest(spki).copyOf(16).joinToString("") { "%02x".format(it.toInt() and 0xFF) }
    own == id && Signature.getInstance("SHA256withECDSA").run {
        initVerify(KeyFactory.getInstance("EC").generatePublic(X509EncodedKeySpec(spki)))
        update(message)
        verify(signature)
    }
}.getOrDefault(false)

/** [NetHub] with what [com.ghostdesk.android.nearby.NearbyHub] has, and the chat's way through the relays. */
internal fun createNet(
    folder: File, networks: NetNetworks, identity: () -> NearbyIdentity, phone: () -> String, settings: SettingsRepository,
    trust: NearbyTrust, friends: NearbyFriends, devices: () -> List<NearbyDevice>, reach: ReachService,
    stream: (Socket, String) -> Unit, chat: ChatMail, asset: (String) -> String?, wake: () -> Unit
): NetHub {
    val net = NetHub(object : NetHost {
        override val dir = folder
        override fun id() = identity().id
        override fun publicKey(): ByteArray = identity().certificate.publicKey.encoded
        override fun sign(message: ByteArray): ByteArray = Signature.getInstance("SHA256withECDSA").run {
            initSign(identity().key)
            update(message)
            sign()
        }
        override fun name() = phone()
        override fun user() = trust.user.value.orEmpty()
        override fun who() = settings.settings.value.who
        override fun enabled() = settings.settings.value.internet
        override fun relayList() = settings.settings.value.internetRelays
        override fun known(): List<NetKnown> =
            trust.devices.value.map { NetKnown(NetKind.OWN, it.id, "", user(), it.name) } +
                friends.list.value.flatMap { f ->
                    (listOf(f.id) + f.card?.devices.orEmpty()).map {
                        NetKnown(NetKind.FRIEND, it, f.card?.id ?: f.person, f.user, f.name)
                    }
                } + friends.asks.value.map { NetKnown(NetKind.ASKS, it.id, it.person, it.user, it.name) }
        override fun friendly(id: String) = trust.find(id) != null || friends.find(id) != null
        override fun blocked(id: String) = trust.removed(id)
        override fun listed() = devices()
        override fun nodes() = reach.nodes()
        override fun link(id: String, name: String, user: String, socket: Socket) = reach.link(id, name, user, socket)
        override fun incoming(socket: Socket, id: String) = stream(socket, id)
        override fun met(id: String) = reach.met(id)
        override fun received(job: String, data: ByteArray) = chat.receiveRelayed(job, data)
        override fun done(json: JsonObject) = chat.relayedDone(json)
        override fun kept(job: String) = chat.relayedKept(job)
        override fun awake() = wake()
        override fun builtinMasters() = asset("masters.json")
        override fun zones() = asset("zones.txt")
    }, networks)
    chat.relay = object : ChatRelay {
        override fun online() = net.online()
        override fun nodeInReach() = reach.nodes().isNotEmpty()
        override fun want(id: String) {
            net.want(id)
        }
        override fun mail(job: String, devices: List<String>, data: ByteArray) = net.mail(job, devices, data)
        override fun give(job: String, devices: List<String>, tillS: Long, data: ByteArray) =
            net.onThread { net.masters.give(job, devices, tillS, data) } == true
    }
    return net
}
