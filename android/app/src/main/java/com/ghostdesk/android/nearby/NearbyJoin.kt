package com.ghostdesk.android.nearby

import com.ghostdesk.android.data.AppLog
import java.net.InetAddress
import kotlin.concurrent.thread
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put

/* Showing and using QR codes (R5 of icm/docs/reach.md): the message `join` of tr_nearby_qr.c, both sides. */

private const val SAY_MS = 10_000L
private val TOKEN = Regex("[0-9a-f]{32}")

/** [text] is a code to show for five minutes; null with [problem] when none could be made. */
data class QrShown(val text: String? = null, val problem: String = "")

/** The token of a `join`; null when it is none. */
internal fun joinToken(text: String): String? = runCatching {
    val fields = decode(JsonObject.serializer(), text)
    val token = fields.string("token")
    token?.takeIf {
        fields.number("v") == 1L && fields.string("type") == "join" && TOKEN.matches(it) &&
            fields.string("name")?.toByteArray()?.size in 1..NEARBY_NAME_MAX && fields.string("device") != null
    }
}.getOrNull()

/** The account of an answer to `join`; throws why not. Makes a verifier, which takes a moment. */
internal fun joinedAccount(answer: String): NearbyAccount {
    val fields = decode(JsonObject.serializer(), answer)
    if (fields.string("type") != "account") {
        val reply = NearbyReply.parse(answer)
        throw NearbyException(reply.reason?.ifEmpty { null } ?: "invalid")
    }
    val user = fields.string("user")
    val secret = fields.string("secret")
    if (user == null || nearbyUser(user) != user || secret == null || secret.hexBytes(NEARBY_HASH_LEN) == null) {
        throw NearbyException("invalid")
    }
    return NearbyAccount(user, secret, NearbyVerifier.make(secret))
}

private fun joinProblem(reason: String) = when (reason) {
    "identity" -> "This code does not match the device."
    "invalid" -> "This code no longer works. Show a new one."
    "limit" -> "Too many tries. Wait a little and try again."
    else -> "That device cannot be reached. Join the same network and try again."
}

internal class NearbyQrDesk(
    private val trust: NearbyTrust, private val friends: NearbyFriends, private val friendService: () -> NearbyFriendService,
    private val identity: () -> NearbyIdentity, private val name: () -> String, private val port: () -> Int?,
    private val ips: () -> List<String>, private val current: (String) -> NearbyDevice?,
    private val ownTailnet: () -> InetAddress?, private val saveAccount: (NearbyAccount) -> String?
) {
    val codes = NearbyQrCodes()

    /** A link from another app that waits for the owner's yes. */
    val linked = MutableStateFlow<QrAdd?>(null)

    /** A new code of this phone. Not on the main thread: the key may have to be read. */
    fun show(kind: QrKind): QrShown {
        val account = trust.user.value
        if (kind == QrKind.DEVICE && account == null) return QrShown(problem = "Set a username and passkey first.")
        val open = port() ?: return QrShown(problem = "This phone is hidden, so a code cannot reach it.")
        val id = runCatching { identity().id }.getOrNull() ?: return QrShown(problem = "No code could be made.")
        val addresses = ips().take(NEARBY_PEER_IPS_MAX).map { QrAddress(it, open) }
        val add = QrAdd(kind, id, account ?: nearbyName(name()), codes.show(kind), addresses)
        return QrShown(NearbyQr.text(add))
    }

    fun hide(kind: QrKind) = codes.hide(kind)

    /** The answer to a `join` of [peer], one frame. The secret is never logged. */
    fun serveJoin(peer: String, text: String, bluetooth: Boolean, blocked: Boolean): String {
        if (blocked) return NearbyReply.refuse("limit").encode()
        val token = joinToken(text)
        val account = trust.account()
        if (bluetooth || token == null || account == null || !codes.take(QrKind.DEVICE, token)) {
            return NearbyReply.refuse("invalid").encode()
        }
        // One that the owner removed before could not pair with the account it gets.
        if (trust.removed(peer)) trust.allow(peer)
        return buildJsonObject {
            put("type", "account")
            put("user", account.user)
            put("secret", account.secret)
        }.toString()
    }

    /** The device of a code: its addresses in turn, then every way it is listed with. */
    private fun device(add: QrAdd): NearbyDevice {
        val listed = current(add.id)
        val routes = add.addresses.map {
            val ip = NearbyQr.ip(it)
            NearbyRoute(ip, it.port, tailnet = isTailnetAddress(ip))
        }
        val called = listed?.name ?: add.user.ifEmpty { "Lightsout" }
        return NearbyDevice(
            add.id, nearbyName(called), listed?.type ?: "desktop", (routes + listed?.routes.orEmpty()).distinct(),
            user = listed?.user.orEmpty()
        )
    }

    /** Does what the code says. [done] comes on another thread, with a sentence for people. */
    fun add(add: QrAdd, done: (ok: Boolean, said: String) -> Unit) {
        val who = nearbyPlain(add.user.ifEmpty { "that device" })
        if (add.kind == QrKind.DEVICE) return join(add, done)
        val refused = friendService().askByCode(device(add), add.token) { why ->
            val friend = why == null && friends.find(add.id) != null
            done(friend, when {
                friend -> "You and $who are friends."
                why == null -> "Asked $who to be friends."
                why == "identity" -> "This code does not match the device."
                else -> nearbyFriendRefusal(who, why)
            })
        }
        if (refused != null) done(false, refused)
    }

    private fun join(add: QrAdd, done: (Boolean, String) -> Unit) {
        if (trust.account() != null) return done(false, "This phone already has an account.")
        thread(name = "nearby-join", isDaemon = true) {
            var link: NearbyLink? = null
            try {
                val device = device(add)
                val routes = device.routes.filterNot { it.bluetooth } // never over Bluetooth
                val open = reach(device.copy(routes = routes), ownTailnet, identity(), NearbyTicket(), ::nearbyClock, NearbyWaits())
                link = open
                open.allow(SAY_MS)
                writeFrame(open.output, buildJsonObject {
                    put("v", 1)
                    put("type", "join")
                    put("token", add.token)
                    put("name", nearbyName(name()))
                    put("device", "phone")
                }.toString())
                val account = joinedAccount(readFrame(open.input))
                open.finish(0)
                // Another account may have been set meanwhile.
                val problem = if (trust.account() != null) "This phone already has an account." else saveAccount(account)
                done(problem == null, problem ?: "This phone is now one of your devices.")
            } catch (e: Exception) {
                AppLog.w("Nearby", "Joining failed: ${e.javaClass.simpleName}")
                done(false, joinProblem((e as? NearbyException)?.reason ?: "connection"))
            } finally {
                link?.abort()
            }
        }
    }
}
