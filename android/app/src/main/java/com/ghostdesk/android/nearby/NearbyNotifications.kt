package com.ghostdesk.android.nearby

import android.app.DownloadManager
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Build
import android.os.SystemClock
import androidx.core.app.NotificationCompat
import androidx.core.app.Person
import androidx.core.app.RemoteInput
import androidx.core.graphics.drawable.IconCompat
import com.ghostdesk.android.MainActivity
import com.ghostdesk.android.chat.ChatThread
import com.ghostdesk.android.chat.chatCut
import com.ghostdesk.android.chat.chatPreview
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.face.faceShown
import java.util.Locale
import java.util.concurrent.ConcurrentHashMap
import kotlinx.serialization.json.JsonPrimitive

private const val READY = "ghostdesk_nearby_ready"
private const val REQUESTS = "ghostdesk_nearby_requests"
private const val TRANSFERS = "ghostdesk_nearby_transfers"
private const val REQUEST_ID = 4202
private const val PROGRESS_ID = 4203
private const val RESULT_ID = 4204
private const val PAIRED_ID = 4205
private const val PAUSE_ID = 4206
private const val FRIEND_TAG = "friend:"
private const val MESSAGES = "ghostdesk_nearby_messages"
private const val CHAT_ID = 4207
private const val LOOKS = "ghostdesk_nearby_looks"
private const val LOOKED_ID = 4212
private const val CHAT_SHOWN = 6
private const val CHAT_CUT = 120
internal const val NEARBY_REPLY_TEXT = "reply"
internal const val NEARBY_CHAT_ACTION = "com.ghostdesk.android.CHAT"
internal const val NEARBY_TRANSFERS_ACTION = "com.ghostdesk.android.TRANSFERS"
private const val PROGRESS_EVERY_MS = 500L

/** How a transfer ended, in the words of the desktop. */
fun nearbyOutcome(incoming: Boolean, state: NearbyState, reason: String): String {
    fun either(sending: String, receiving: String) = if (incoming) receiving else sending
    if (state == NearbyState.DONE) return either("Sent.", "Saved in Downloads.")
    if (state == NearbyState.CANCELLED) return "The transfer was cancelled."
    if (state == NearbyState.PAUSED) return if (reason.isEmpty()) "Goes on when the other device is back." else if (reason == "them") "The other device paused this." else "Paused."
    return when (reason) {
        "declined" -> either("The other device refused.", "The request was refused.")
        "timeout" -> "Nobody answered in time."
        "busy" -> either("The other device is busy with other requests. Try again shortly.", "Too many requests are waiting.")
        "limit" -> either(
            "Too many requests were not accepted. Try again in ten minutes.", "Too many requests were not accepted."
        )
        "space" -> either("The other device does not have enough free space.", "This phone does not have enough free space.")
        "hidden" -> either("The other device is hidden.", "This phone is hidden.")
        "invalid" -> "The devices did not understand each other. Update the app on both."
        "size" -> either("A file changed while it was being sent.", "The transfer stopped before it was complete.")
        "storage" -> either("The files could not be read or saved.", "The files could not be saved.")
        "unreachable" -> "The other device could not be reached."
        "identity" -> either("Another device answered in its place, so nothing was sent.", "Another device answered in its place.")
        "connection" -> "The connection was lost."
        "changed" -> "The file changed. Send it again."
        "full" -> "Too many transfers wait. Try again when one ends."
        else -> if (state == NearbyState.REFUSED) "Refused." else "The transfer failed."
    }
}

/** `1 byte`, `999 bytes`, `1.5 MB`: as on the desktop. */
fun nearbySize(bytes: Long): String {
    if (bytes < 1000) return if (bytes == 1L) "1 byte" else "$bytes bytes"
    var value = bytes / 1000.0
    var unit = 0
    while (value >= 999.95 && unit < 4) {
        value /= 1000
        unit++
    }
    return String.format(Locale.US, "%.1f %s", value, listOf("KB", "MB", "GB", "TB", "PB")[unit])
}

/** Follows a code when Tailscale is the way to the device, or the way its request came. */
internal fun nearbyVia(tailnet: Boolean): String = if (tailnet) " · Tailscale" else ""

/** The code of a listed device. One that is also on this network is reached there first. */
internal fun nearbyCodeLine(device: NearbyDevice): String = device.code + nearbyVia(device.routes.all { it.tailnet })

/** [nearbyRequestFacts], with the way the request came between the code and the size. */
internal fun nearbyRequestLine(request: NearbyTransfer): String =
    nearbyRequestFacts(request).replaceFirst(" · ", nearbyVia(request.overTailnet) + " · ")

/** Before Android 12 a notification's button also works on a locked phone, so `Accept` only opens the app there. */
internal fun nearbyAcceptOpensApp(sdk: Int): Boolean = sdk < 31

/** What a service asks the owner, after the name of who asks. */
internal fun nearbyPromptSentence(prompt: NearbyPrompt): String {
    val mode = (prompt.peer.args["mode"] as? JsonPrimitive)?.content.orEmpty()
    return when (prompt.service) {
        NEARBY_FRIEND -> "wants to be friends"
        "chat" -> "wants to chat"
        "remote" -> "wants to control this device"
        "screen" -> "wants a picture of this screen"
        "walkie" -> "wants to talk with you"
        "cast" -> "wants to cast to this device"
        "av" -> when (mode) {
            "speaker" -> "wants to use this device as a speaker"
            "mic" -> "wants to use this device's microphone"
            "camera" -> "wants to use this device as a webcam"
            else -> "wants to use this device's sound or camera"
        }
        else -> "wants to connect"
    }
}

/** What the owner should know before they allow it, if anything. */
internal fun nearbyPromptHint(service: String): String? =
    if (service == "screen") "After Allow you have 10 seconds to open what they may see. Lightsout itself is never shown to friends." else null

/** The two answers, the one that lets in first. */
internal fun nearbyPromptButtons(service: String): Pair<String, String> =
    if (service == "chat") "Accept" to "Block" else "Allow" to "Refuse"

/** Names in here come from strangers: they are only ever passed on as plain text. */
internal class NearbyNotifications(private val context: Context) {
    private val manager = context.getSystemService(NotificationManager::class.java)

    /** When each running transfer may show progress again. */
    private val next = ConcurrentHashMap<String, Long>()

    init {
        channel(READY, "Ready to receive", NotificationManager.IMPORTANCE_LOW)
        channel(REQUESTS, "Nearby requests", NotificationManager.IMPORTANCE_HIGH)
        channel(TRANSFERS, "Nearby transfers", NotificationManager.IMPORTANCE_LOW)
        channel(MESSAGES, "Messages", NotificationManager.IMPORTANCE_HIGH)
        // It does not pop up: it would be in the next picture.
        channel(LOOKS, "Pictures of this screen", NotificationManager.IMPORTANCE_DEFAULT)
    }

    private fun attempt(block: () -> Unit) {
        try {
            block()
        } catch (e: Exception) {
            AppLog.w("Nearby", "A notification could not be shown: $e")
        }
    }

    private fun channel(id: String, name: String, importance: Int) =
        attempt { manager?.createNotificationChannel(NotificationChannel(id, name, importance)) }

    private fun builder(channel: String, icon: Int) = NotificationCompat.Builder(context, channel)
        .setSmallIcon(icon)
        .setContentIntent(activity(Intent(context, MainActivity::class.java)))

    private fun activity(intent: Intent) = PendingIntent.getActivity(context, 0, intent, PendingIntent.FLAG_IMMUTABLE)

    /** The id is in the data, which also keeps the intents of two transfers apart. */
    private fun action(name: String, id: String = ""): PendingIntent = PendingIntent.getBroadcast(
        context, 0,
        Intent(name, Uri.fromParts("nearby", id, null), context, NearbyActionReceiver::class.java),
        PendingIntent.FLAG_IMMUTABLE
    )

    /** For the service, which must have one. [walkie] is the name of the walkie-talkie channel, when in one. */
    internal fun service(role: NearbyService.Role, walkie: String, talking: Boolean = false): Notification =
        builder(READY, android.R.drawable.stat_sys_download_done)
            .setContentTitle(
                when (role) {
                    NearbyService.Role.WALKIE -> "Walkie-talkie: channel ${nearbyPlain(walkie)}"
                    NearbyService.Role.READY -> "Ready to receive files"
                    NearbyService.Role.LINK -> "Connected to a nearby device"
                    else -> "Transferring files"
                }
            )
            .apply {
                if (role == NearbyService.Role.WALKIE) {
                    setContentText(if (talking) "Talking… Tap Stop when done" else "Tap Reply to talk")
                }
            }
            .setOngoing(true)
            .setShowWhen(false)
            .apply {
                if (role == NearbyService.Role.WALKIE) {
                    addAction(0, if (talking) "Stop" else "Reply", action(NearbyActionReceiver.WALKIE_REPLY))
                    addAction(0, "Leave", action(NearbyActionReceiver.WALKIE_LEAVE))
                    addAction(0, "Turn off", action(NearbyActionReceiver.WALKIE_OFF))
                } else if (role == NearbyService.Role.READY) addAction(0, "Turn off", action(NearbyActionReceiver.TURN_OFF))
            }
            .build()

    fun changeService(notification: Notification) = attempt { manager?.notify(SERVICE_ID, notification) }

    fun show(transfer: NearbyTransfer) = attempt {
        when (transfer.state) {
            null -> if (transfer.incoming) request(transfer)
            NearbyState.ACTIVE -> {
                removeRequest(transfer.id)
                progress(transfer)
            }
            else -> {
                removeRequest(transfer.id)
                next.remove(transfer.id)
                manager?.cancel(transfer.id, PROGRESS_ID)
                if (transfer.state != NearbyState.PAUSED) result(transfer) // one that goes on by itself is no news
            }
        }
    }

    /** A service asks. It shares the id of a transfer's request, so [removeRequest] takes it away too. */
    fun showPrompt(prompt: NearbyPrompt, ownUser: String?) = attempt {
        val peer = prompt.peer
        val title = "${nearbyPerson(peer.user, peer.name)} ${nearbyPromptSentence(prompt)}"
        val body = listOfNotNull(
            nearbyPromptHint(prompt.service),
            "Device code ${nearbyCode(peer.id).orEmpty()}${nearbyVia(peer.overTailnet)}",
            NEARBY_OWN_USER_WARNING.takeIf { peer.relation != NearbyRelation.OWN && nearbySameUser(peer.user, ownUser) }
        )
        val (yes, no) = nearbyPromptButtons(prompt.service)
        val notification = builder(REQUESTS, android.R.drawable.stat_sys_warning)
            .setContentTitle(title)
            .setContentText(body.joinToString(" · "))
            .setStyle(NotificationCompat.BigTextStyle().bigText(body.joinToString("\n")))
            .setPriority(NotificationCompat.PRIORITY_HIGH)
            .setCategory(NotificationCompat.CATEGORY_SOCIAL)
            .setTimeoutAfter(60_000)
            .addAction(agree(yes, NearbyActionReceiver.ACCEPT, prompt.id))
            .addAction(0, no, action(NearbyActionReceiver.REFUSE, prompt.id))
            .build()
        manager?.notify(prompt.id, REQUEST_ID, notification)
    }

    /** The last messages of a chat, with a direct reply. The lock screen shows only that there is one. */
    fun showChat(thread: ChatThread) = attempt {
        val face = faceShown.value?.bitmap(thread.id)
        val them = Person.Builder().setName(nearbyPlain(thread.name).ifEmpty { "Lightsout" }).setKey(thread.id)
            .setIcon(face?.let(IconCompat::createWithBitmap)).build()
        val style = NotificationCompat.MessagingStyle(Person.Builder().setName("You").build())
        for (m in thread.messages.takeLast(CHAT_SHOWN)) {
            style.addMessage(chatCut(chatPreview(m, nearbyPlain(thread.name)), CHAT_CUT), m.at, if (m.out) null else them)
        }
        val open = Intent(context, MainActivity::class.java)
            .setAction(NEARBY_CHAT_ACTION).setData(Uri.fromParts("chat", thread.id, null))
            .addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP or Intent.FLAG_ACTIVITY_SINGLE_TOP)
        // The system writes the typed text into the intent, so it must be mutable; it names our own receiver.
        val answer = PendingIntent.getBroadcast(
            context, 0,
            Intent(NearbyActionReceiver.REPLY, Uri.fromParts("nearby", thread.id, null), context, NearbyActionReceiver::class.java),
            if (Build.VERSION.SDK_INT >= 31) PendingIntent.FLAG_MUTABLE else 0
        )
        val reply = NotificationCompat.Action.Builder(android.R.drawable.ic_menu_send, "Reply", answer)
            .addRemoteInput(RemoteInput.Builder(NEARBY_REPLY_TEXT).setLabel("Reply").build())
            .setAuthenticationRequired(true)
            .setAllowGeneratedReplies(false)
            .build()
        val notification = builder(MESSAGES, android.R.drawable.stat_notify_chat)
            .setContentIntent(activity(open))
            .setStyle(style)
            .setLargeIcon(face)
            .setPriority(NotificationCompat.PRIORITY_HIGH)
            .setCategory(NotificationCompat.CATEGORY_MESSAGE)
            .setVisibility(NotificationCompat.VISIBILITY_PRIVATE)
            .setPublicVersion(builder(MESSAGES, android.R.drawable.stat_notify_chat).setContentTitle("New message").build())
            .setOnlyAlertOnce(thread.messages.lastOrNull()?.out == true)
            .setAutoCancel(true)
            .addAction(reply)
            .build()
        manager?.notify(thread.id, CHAT_ID, notification)
    }

    /** The people whose request is in the notifications. */
    private var requestsShown = emptySet<String>()

    /** One notice for each person who asked, gone once any own device answered. */
    fun showRequests(asked: List<NearbyFriendAsk>, ownUser: String?) = attempt {
        val wanted = asked.associateBy { FRIEND_TAG + it.key }
        // Also those of an earlier run of the app.
        manager?.activeNotifications?.filter { it.id == REQUEST_ID && it.tag?.startsWith(FRIEND_TAG) == true && it.tag !in wanted }
            ?.forEach { removeRequest(it.tag) }
        (requestsShown - wanted.keys).forEach(::removeRequest)
        for ((tag, ask) in wanted) if (tag !in requestsShown) showRequest(tag, ask, ownUser)
        requestsShown = wanted.keys.toSet()
    }

    private fun showRequest(tag: String, ask: NearbyFriendAsk, ownUser: String?) {
        val title = "${nearbyPlain(ask.user.ifEmpty { ask.name })} wants to be friends"
        val body = listOfNotNull(
            "${nearbyPlain(ask.name)} · ${nearbyCode(ask.id).orEmpty()}",
            NEARBY_OWN_USER_WARNING.takeIf { nearbySameUser(ask.user, ownUser) }
        )
        val notification = builder(REQUESTS, android.R.drawable.stat_sys_warning)
            .setContentTitle(title)
            .setContentText(body.joinToString(" · "))
            .setStyle(NotificationCompat.BigTextStyle().bigText(body.joinToString("\n")))
            .setPriority(NotificationCompat.PRIORITY_HIGH)
            .setCategory(NotificationCompat.CATEGORY_SOCIAL)
            .addAction(agree("Accept", NearbyActionReceiver.FRIEND_ACCEPT, ask.key))
            .addAction(0, "Refuse", action(NearbyActionReceiver.FRIEND_REFUSE, ask.key))
            .build()
        manager?.notify(tag, REQUEST_ID, notification)
    }

    /** After a button of a request. */
    fun removeFriendRequest(key: String) = removeRequest(FRIEND_TAG + key)

    fun removeChat(id: String) = attempt { manager?.cancel(id, CHAT_ID) }

    fun removeRequest(id: String) = attempt { manager?.cancel(id, REQUEST_ID) }

    private fun files(count: Int) = if (count == 1) "1 file" else "$count files"

    private fun request(transfer: NearbyTransfer) {
        val summary = nearbyRequestSummary(transfer)
        val body = nearbyRequestBody(transfer)
        val notification = builder(REQUESTS, android.R.drawable.stat_sys_download)
            .setContentTitle(summary)
            .setContentText(body.joinToString(" · "))
            .setStyle(NotificationCompat.BigTextStyle().bigText(body.joinToString("\n")))
            .setPriority(NotificationCompat.PRIORITY_HIGH)
            .setCategory(NotificationCompat.CATEGORY_SOCIAL)
            .setTimeoutAfter(60_000)
            .addAction(agree("Accept", NearbyActionReceiver.ACCEPT, transfer.id))
            .addAction(0, "Refuse", action(NearbyActionReceiver.REFUSE, transfer.id))
            .build()
        manager?.notify(transfer.id, REQUEST_ID, notification)
    }

    /** A button that lets another device in: not from the lock screen. */
    private fun agree(text: String, name: String, id: String): NotificationCompat.Action {
        val opensApp = nearbyAcceptOpensApp(Build.VERSION.SDK_INT)
        val intent = if (opensApp) activity(Intent(context, MainActivity::class.java)) else action(name, id)
        return NotificationCompat.Action.Builder(0, text, intent).setAuthenticationRequired(true).build()
    }

    /** A device was paired, from either side: nobody was asked, so the owner is told and can undo it. */
    fun showPaired(pairing: NearbyPairing) = attempt {
        val text = "It can send files to this phone."
        val notification = builder(REQUESTS, android.R.drawable.stat_sys_download_done)
            .setContentTitle("${nearbyPlain(pairing.name)} is now one of your devices")
            .setContentText(text)
            .setStyle(NotificationCompat.BigTextStyle().bigText(text))
            .setPriority(NotificationCompat.PRIORITY_HIGH)
            .setAutoCancel(true)
            .addAction(0, "Remove", action(NearbyActionReceiver.UNPAIR, pairing.peerId))
            .build()
        manager?.notify(pairing.peerId, PAIRED_ID, notification)
    }

    fun removePaired(id: String) = attempt { manager?.cancel(id, PAIRED_ID) }

    /** After each picture of this screen that went to another device, also to an own one. [name] comes from there. */
    fun showLooked(id: String, name: String) = attempt {
        val notification = builder(LOOKS, android.R.drawable.ic_menu_view)
            .setContentTitle("${nearbyPlain(name)} looked at this screen")
            .setContentText("It received one picture.")
            .setAutoCancel(true)
            .build()
        manager?.notify(id, LOOKED_ID, notification)
    }

    fun showPause() = attempt { note(null, PAUSE_ID, "Nearby sharing", NEARBY_PAUSE_TEXT) }

    private fun note(tag: String?, id: Int, title: String, text: String) {
        val notification = builder(REQUESTS, android.R.drawable.stat_sys_warning)
            .setContentTitle(title)
            .setContentText(text)
            .setStyle(NotificationCompat.BigTextStyle().bigText(text))
            .setPriority(NotificationCompat.PRIORITY_HIGH)
            .setAutoCancel(true)
            .build()
        manager?.notify(tag, id, notification)
    }

    /** Short transfers show only their result, unless nobody was asked: then it can be cancelled from the start. */
    private fun progress(transfer: NearbyTransfer) {
        val now = SystemClock.elapsedRealtime()
        if (now < next.getOrPut(transfer.id) { if (transfer.direct) now else now + PROGRESS_EVERY_MS }) return
        next[transfer.id] = now + PROGRESS_EVERY_MS
        val percent = if (transfer.total > 0) (transfer.done * 100.0 / transfer.total).toInt() else 100
        val icon = if (transfer.incoming) android.R.drawable.stat_sys_download else android.R.drawable.stat_sys_upload
        val notification = builder(TRANSFERS, icon)
            .setContentTitle(title(transfer, "Receiving", "Sending"))
            .setContentText("$percent% · ${nearbySize(transfer.done)} of ${nearbySize(transfer.total)}" + if (transfer.speed > 0) " · ${nearbySize(transfer.speed)}/s" else "")
            .setContentIntent(activity(Intent(context, MainActivity::class.java).setAction(NEARBY_TRANSFERS_ACTION).addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP or Intent.FLAG_ACTIVITY_SINGLE_TOP)))
            .setProgress(100, percent, false)
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setTimeoutAfter(90_000) // left behind only if Android ended the app
            .apply { if (transfer.tid.isNotEmpty()) addAction(0, "Pause", action(NearbyActionReceiver.PAUSE, transfer.id)) }
            .addAction(0, "Cancel", action(NearbyActionReceiver.CANCEL, transfer.id))
            .build()
        manager?.notify(transfer.id, PROGRESS_ID, notification)
    }

    private fun title(transfer: NearbyTransfer, receiving: String, sending: String): String {
        val name = nearbyPlain(transfer.peerName)
        val files = files(transfer.files.size)
        return if (transfer.incoming) "$receiving $files from $name" else "$sending $files to $name"
    }

    private fun result(transfer: NearbyTransfer) {
        if (transfer.incoming && transfer.reason == "declined") return // the user just did that
        val state = transfer.state ?: return
        val done = state == NearbyState.DONE
        val name = nearbyPlain(transfer.peerName)
        // Before Android 10 only this app's own folder can be written without asking.
        val inDownloads = Build.VERSION.SDK_INT >= 29
        val text = if (done && transfer.incoming && !inDownloads) "Saved in Android/data/${context.packageName}/files/Download."
        else nearbyOutcome(transfer.incoming, state, transfer.reason)
        val icon = if (transfer.incoming) android.R.drawable.stat_sys_download_done else android.R.drawable.stat_sys_upload_done
        val builder = builder(TRANSFERS, icon)
            .setContentTitle(
                when {
                    done -> title(transfer, "Received", "Sent")
                    transfer.incoming -> "Files from $name were not received"
                    else -> "Files were not sent to $name"
                }
            )
            .setContentText(text)
            .setStyle(NotificationCompat.BigTextStyle().bigText(text))
            .setAutoCancel(true)
        if (done && transfer.incoming && inDownloads) {
            builder.setContentIntent(activity(Intent(DownloadManager.ACTION_VIEW_DOWNLOADS)))
        }
        manager?.notify(transfer.id, RESULT_ID, builder.build())
    }

    companion object {
        const val SERVICE_ID = 4201
    }
}
