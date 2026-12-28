package com.ghostdesk.android.nearby

import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.reach.NetFound
import com.ghostdesk.android.reach.NetHub
import java.net.InetAddress
import java.util.concurrent.CompletableFuture
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put

/* Showing and using codes: QR codes (R5 of icm/docs/reach.md), with the message `join` of tr_nearby_qr.c, both
 * sides, and the code that finds a person (R13), as gd_net_invite.c. */

private const val SAY_MS = 10_000L
private const val OPEN_MS = 18_000L // all of the search for a person
private const val HELLO_MS = 3_000L // an own network or Tailscale
private const val STEP_MS = 100L
private const val INVITE_NAME_MAX = 63
private const val NOT_CODE = "This is not a Lightsout code."
private const val DAMAGED = "This code is not complete. Copy it again."
private const val HIDDEN = "This phone is hidden, so a code cannot reach it."
private val TOKEN = Regex("[0-9a-f]{32}")

/** What a code led to: a person [found], who is asked only after a tap, or else what was [said] about it. */
internal data class QrOpened(val found: NetFound? = null, val friend: Boolean = false, val ok: Boolean = false, val said: String = "")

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
    private val ownTailnet: () -> InetAddress?, private val saveAccount: (NearbyAccount) -> String?,
    private val place: () -> Pair<NearbyMeshCoordinator, NetHub>
) {
    val codes = NearbyQrCodes()

    /** A code from another app that waits for the owner's yes. */
    val linked = MutableStateFlow<String?>(null)

    /** A code pasted elsewhere, for the scanner to open. */
    var pasted: String? = null

    /** Whom [text] names, as far as it says it, for people. */
    fun who(text: String): String {
        val code = Invite.compact(text)
        val said = Invite.parse(code)?.let { it.user.ifEmpty { it.name } } ?: NearbyQr.parse(code)?.user
        return nearbyPlain(said.orEmpty().ifEmpty { "that device" })
    }

    /** A code from another app: only kept for the question. Null, or why it is not asked. */
    fun offer(text: String): String? {
        val code = Invite.compact(text)
        if (Invite.claims(code)) {
            if (Invite.parse(code) == null) return DAMAGED
        } else when (NearbyQr.parse(code)?.kind) {
            QrKind.FRIEND -> Unit
            QrKind.DEVICE -> return "To join an account, scan the code with Lightsout."
            null -> return NOT_CODE
        }
        linked.value = code
        return null
    }

    /** Our own code that finds us (R13). Not on the main thread. */
    fun code(): QrShown {
        val open = port() ?: return QrShown(problem = HIDDEN)
        val id = runCatching { identity().id }.getOrNull() ?: return QrShown(problem = "No code could be made.")
        val (outside, nodes) = place().second.invitePlaces()
        val addresses = ips().map { InviteEp(it, open) } + listOfNotNull(outside?.let(InviteEp::of))
        val invite = Invite(
            id, System.currentTimeMillis() / 1000, trust.user.value.orEmpty(), Invite.border(nearbyName(name()), INVITE_NAME_MAX),
            addresses.take(6),
            nodes.take(2).map { (node, at) -> InviteNode(node, at?.let(InviteEp::of) ?: InviteEp("0.0.0.0", 0)) }
        )
        return Invite.text(invite)?.let { QrShown(it) } ?: QrShown(problem = "No code could be made.")
    }

    /** Does what [text] says, up to asking a person that it names. [done] may come on another thread. */
    fun open(text: String, done: (QrOpened) -> Unit) {
        val code = Invite.compact(text)
        fun refuse(said: String) = done(QrOpened(said = said))
        if (NearbyQr.claims(code)) {
            val add = NearbyQr.parse(code) ?: return refuse(DAMAGED)
            return add(add) { ok, said -> done(QrOpened(ok = ok, said = said)) }
        }
        if (!Invite.claims(code)) return refuse(NOT_CODE)
        val invite = Invite.parse(code) ?: return refuse(DAMAGED)
        if (invite.id == runCatching { identity().id }.getOrNull()) return refuse("This is your own code.")
        if (trust.find(invite.id) != null) return refuse("That is already one of your devices.")
        if (port() == null) return refuse(HIDDEN)
        thread(name = "nearby-invite", isDaemon = true) { done(find(invite)) }
    }

    /** R13: listed, or a hello to its near addresses, or the search over the Internet. */
    private fun find(invite: Invite): QrOpened {
        val start = nearbyClock()
        var device = current(invite.id)
        var found: NetFound? = null
        if (device == null) {
            val (mesh, net) = place()
            val near = invite.ep.filter { it.near }
            near.forEach { mesh.invite(it.ip, it.port) }
            while (near.isNotEmpty() && device == null && nearbyClock() - start < HELLO_MS) {
                Thread.sleep(STEP_MS)
                device = current(invite.id)
            }
            val user = nearbyUser(invite.user).orEmpty()
            if (device == null && user.isNotEmpty() && net.online()) {
                val left = OPEN_MS - (nearbyClock() - start)
                val answer = CompletableFuture<NetFound?>()
                net.find(user, invite.id.take(16), invite.record(), left) { who, _ -> answer.complete(who) }
                found = runCatching { answer.get(left + 3_000, TimeUnit.MILLISECONDS) }.getOrNull()?.takeIf { it.id == invite.id }
                device = current(invite.id)
            }
        }
        if (device == null && found == null) {
            val who = invite.user.ifEmpty { invite.name }
            return QrOpened(said = "${if (who.isEmpty()) "This device" else nearbyPlain(who)} cannot be reached now.")
        }
        val name = device?.name ?: found?.name?.ifEmpty { null } ?: invite.name.ifEmpty { invite.user }
        val friend = friends.find(invite.id) != null
        return QrOpened(NetFound(invite.id, name, device?.user?.ifEmpty { null } ?: invite.user), friend, ok = true)
    }

    /** Asks the person of a code to be friends. What is said now; [refused] gets, on another thread, why not later. */
    fun befriend(found: NetFound, refused: (String) -> Unit): String {
        val device = current(found.id) ?: return "That device cannot be reached now."
        return friendService().ask(device, refused) ?: "Asked ${nearbyPlain(found.name)} to be friends"
    }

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
