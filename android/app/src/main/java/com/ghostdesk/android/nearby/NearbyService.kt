package com.ghostdesk.android.nearby

import android.Manifest
import androidx.core.app.RemoteInput
import android.app.Service
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.content.pm.ServiceInfo
import android.net.Uri
import android.os.IBinder
import android.os.PowerManager
import androidx.core.app.ServiceCompat
import androidx.core.content.ContextCompat
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.data.lendFiles
import java.util.concurrent.TimeUnit
import kotlinx.coroutines.MainScope
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.launch

private const val KNOCK_AWAKE_MS = 20_000L

/**
 * Keeps [NearbyHub] running without the app: always while "Receive in the background" is on, otherwise
 * until the running transfers and open service channels end. Only the service stops itself. Android ends the whole app when a
 * service is stopped between its start and its notification.
 */
class NearbyService : Service() {
    internal enum class Role { READY, TRANSFER, LINK, WALKIE, NONE }

    private val scope = MainScope()
    private var lastStart = 0
    private var shown: Triple<Role, String, Boolean>? = null
    private var activeFgsType = 0
    private var watching = false

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        lastStart = startId
        val settings = NearbyHub.settings(this).settings
        val busy = NearbyHub.services.busy
        val walkie = NearbyHub.walkie.state
        val channel = walkie.value.channel?.name
        val talking = walkie.value.channel?.talking == true
        val role = role(settings.value.receiveInBackground, NearbyHub.transfers.value, busy.value, channel)
        // Shown even when there is nothing left to do: Android demands it after every start.
        if (!show(role, channel.orEmpty(), talking)) return START_NOT_STICKY
        if (role == Role.NONE) {
            end()
        } else if (!watching) {
            watching = true
            NearbyHub.serviceStarted(this)
            scope.launch {
                combine(settings, NearbyHub.transfers, busy, walkie) { now, transfers, open, talk ->
                    Triple(
                        role(now.receiveInBackground, transfers, open, talk.channel?.name),
                        talk.channel?.name.orEmpty(),
                        talk.channel?.talking == true
                    )
                }
                    .distinctUntilChanged()
                    .collect { if (it.first == Role.NONE) end() else if (it != shown) change(it.first, it.second, it.third) }
            }
        }
        return if (settings.value.receiveInBackground) START_STICKY else START_NOT_STICKY
    }

    override fun onTaskRemoved(rootIntent: Intent?) {
        // Keep the background listener alive when "Ready to receive" is enabled.
        if (!NearbyHub.settings(this).settings.value.receiveInBackground) super.onTaskRemoved(rootIntent)
    }

    private fun desiredFgsType(role: Role): Int {
        val base = ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE
        val hasMic = ContextCompat.checkSelfPermission(this, Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED
        return if (role == Role.WALKIE && hasMic) base or ServiceInfo.FOREGROUND_SERVICE_TYPE_MICROPHONE else base
    }

    private fun notification(role: Role, walkie: String, talking: Boolean) =
        NearbyNotifications(this).service(role, walkie, talking)

    private fun show(role: Role, walkie: String, talking: Boolean): Boolean {
        val notif = notification(role, walkie, talking)
        val want = desiredFgsType(role)
        return try {
            ServiceCompat.startForeground(this, NearbyNotifications.SERVICE_ID, notif, want)
            activeFgsType = want
            shown = Triple(role, walkie, talking)
            true
        } catch (e: Exception) {
            val fallback = ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE
            if (want != fallback) {
                try {
                    ServiceCompat.startForeground(this, NearbyNotifications.SERVICE_ID, notif, fallback)
                    activeFgsType = fallback
                    shown = Triple(role, walkie, talking)
                    return true
                } catch (inner: Exception) {
                    AppLog.w("Nearby", "Foreground service fallback failed: $inner")
                }
            }
            NearbyHub.serviceRefused(this, e)
            stopSelf()
            false
        }
    }

    /** Upgrades FGS type only when permitted and safe; otherwise updates notification content in place. */
    private fun change(role: Role, walkie: String, talking: Boolean) {
        val notif = notification(role, walkie, talking)
        val want = desiredFgsType(role)
        shown = Triple(role, walkie, talking)
        if (want != activeFgsType) {
            try {
                ServiceCompat.startForeground(this, NearbyNotifications.SERVICE_ID, notif, want)
                activeFgsType = want
                return
            } catch (e: Exception) {
                AppLog.w("Nearby", "Could not switch foreground service type ($want): $e")
            }
        }
        NearbyNotifications(this).changeService(notif)
    }

    /** Does nothing when another start is on its way; that one decides again. */
    private fun end() {
        if (stopSelfResult(lastStart)) ServiceCompat.stopForeground(this, ServiceCompat.STOP_FOREGROUND_REMOVE)
    }

    override fun onDestroy() {
        scope.cancel()
        NearbyHub.serviceStopped()
        super.onDestroy()
    }

    companion object {
        internal fun role(background: Boolean, transfers: List<NearbyTransfer>, channel: Boolean, walkie: String?) = when {
            walkie != null -> Role.WALKIE
            background -> Role.READY
            transfers.any { it.running } -> Role.TRANSFER
            channel -> Role.LINK
            else -> Role.NONE
        }

        /** A knock came: the phone stays awake long enough to meet, at most 20 s. */
        internal fun awake(context: Context) {
            runCatching {
                context.getSystemService(PowerManager::class.java)
                    .newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "lightsout:knock")
                    .apply { setReferenceCounted(false) }.acquire(KNOCK_AWAKE_MS)
            }.onFailure { AppLog.w("Nearby", "The phone cannot be kept awake: ${it.javaClass.simpleName}") }
        }

        fun start(context: Context) {
            try {
                ContextCompat.startForegroundService(context, Intent(context, NearbyService::class.java))
            } catch (e: Exception) {
                NearbyHub.serviceRefused(context, e)
            }
        }

        /** Lets the app read [uris] while the service runs, even after the screen that received them closes. */
        internal fun lend(context: Context, uris: List<Uri>) {
            try {
                ContextCompat.startForegroundService(context, Intent(context, NearbyService::class.java).apply { lendFiles(uris) })
            } catch (e: Exception) {
                AppLog.w("Nearby", "The files can be read only while the app is open: $e")
            }
        }
    }
}

/** After the phone starts, or the app is updated. */
class NearbyBootReceiver : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        if (intent.action != Intent.ACTION_BOOT_COMPLETED && intent.action != Intent.ACTION_MY_PACKAGE_REPLACED) return
        if (NearbyHub.settings(context).settings.value.receiveInBackground) NearbyService.start(context)
    }
}

/** The buttons of the notifications. */
class NearbyActionReceiver : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        val id = intent.data?.schemeSpecificPart.orEmpty()
        when (intent.action) {
            TURN_OFF -> NearbyHub.settings(context).update { it.copy(receiveInBackground = false) }
            WALKIE_REPLY -> {
                NearbyHub.settings(context)
                val problem = NearbyHub.walkie.toggleNotificationReply()
                if (problem != null) AppLog.w("Walkie", "Notification reply failed: $problem")
            }
            WALKIE_LEAVE -> {
                NearbyHub.settings(context)
                NearbyHub.walkie.leave()
            }
            WALKIE_OFF -> {
                NearbyHub.settings(context)
                NearbyHub.walkie.leave()
                NearbyHub.walkie.setOn(false)
            }
            ACCEPT, REFUSE -> {
                NearbyHub.answer(id, intent.action == ACCEPT)
                NearbyNotifications(context).removeRequest(id) // also when its request is long gone
            }
            FRIEND_ACCEPT, FRIEND_REFUSE -> {
                NearbyHub.settings(context) // a request outlives the process
                val done = if (intent.action == FRIEND_ACCEPT) NearbyHub.acceptFriend(id) else NearbyHub.refuseFriend(id)
                runCatching { done.get(2, TimeUnit.SECONDS) } // saved before Android may end the process
                NearbyNotifications(context).removeFriendRequest(id)
            }
            REPLY -> reply(context, id, RemoteInput.getResultsFromIntent(intent)?.getCharSequence(NEARBY_REPLY_TEXT))
            CANCEL -> NearbyHub.cancel(id)
            PAUSE -> {
                NearbyHub.settings(context)
                NearbyHub.sends.pause(id)
            }
            UNPAIR -> {
                NearbyHub.settings(context)
                NearbyHub.unpair(id)
            }
        }
    }

    /** Sent before this returns: Android may end the process right after. */
    private fun reply(context: Context, id: String, text: CharSequence?) {
        NearbyHub.settings(context)
        val problem = NearbyHub.chat.send(id, text?.toString().orEmpty())
        if (problem != null) AppLog.w("Chat", "A reply was not sent: $problem")
        NearbyHub.chat.read(id)
        // Shown again, with the reply, or the field would keep waiting.
        NearbyNotifications(context).showChat(NearbyHub.chat.threadOf(id))
    }

    internal companion object {
        const val REPLY = "com.ghostdesk.android.nearby.REPLY"
        const val TURN_OFF = "com.ghostdesk.android.nearby.TURN_OFF"
        const val ACCEPT = "com.ghostdesk.android.nearby.ACCEPT"
        const val REFUSE = "com.ghostdesk.android.nearby.REFUSE"
        const val FRIEND_ACCEPT = "com.ghostdesk.android.nearby.FRIEND_ACCEPT"
        const val FRIEND_REFUSE = "com.ghostdesk.android.nearby.FRIEND_REFUSE"
        const val CANCEL = "com.ghostdesk.android.nearby.CANCEL"
        const val PAUSE = "com.ghostdesk.android.nearby.PAUSE"
        const val UNPAIR = "com.ghostdesk.android.nearby.UNPAIR"
        const val WALKIE_REPLY = "com.ghostdesk.android.nearby.WALKIE_REPLY"
        const val WALKIE_LEAVE = "com.ghostdesk.android.nearby.WALKIE_LEAVE"
        const val WALKIE_OFF = "com.ghostdesk.android.nearby.WALKIE_OFF"
    }
}
