package com.ghostdesk.android.call

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.media.AudioAttributes
import android.media.AudioDeviceInfo
import android.media.AudioManager
import android.media.RingtoneManager
import android.os.Build
import android.os.PowerManager
import androidx.core.app.NotificationCompat
import androidx.core.graphics.drawable.IconCompat
import androidx.core.app.Person
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.face.faceShown
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.tv.isTv
import com.ghostdesk.android.ui.call.CallRingActivity

private const val CALLS = "ghostdesk_calls"
private const val RING_ID = 4214

/** Where the sound of a call goes, and the screen at the ear. Main thread. */
internal class CallSound(private val context: Context) {
    private var audioMode: Int? = null
    private var proximity: PowerManager.WakeLock? = null

    private fun audio() = context.getSystemService(AudioManager::class.java)

    fun start(cam: Boolean, theirs: CallMedia) {
        val manager = audio() ?: return
        audioMode = manager.mode
        manager.mode = AudioManager.MODE_IN_COMMUNICATION
        route(cam, theirs)
    }

    /** The speaker when a picture is shown, else the earpiece; then the screen goes dark at the ear. */
    fun route(cam: Boolean, theirs: CallMedia) {
        val manager = audio() ?: return
        if (audioMode == null) return
        val speaker = cam || theirs.cam || theirs.screen || isTv(context)
        if (Build.VERSION.SDK_INT >= 31) {
            val type = if (speaker) AudioDeviceInfo.TYPE_BUILTIN_SPEAKER else AudioDeviceInfo.TYPE_BUILTIN_EARPIECE
            // A headset that is connected keeps the sound.
            val headset = manager.availableCommunicationDevices.any {
                it.type != AudioDeviceInfo.TYPE_BUILTIN_SPEAKER && it.type != AudioDeviceInfo.TYPE_BUILTIN_EARPIECE
            }
            if (!headset) manager.availableCommunicationDevices.find { it.type == type }?.let(manager::setCommunicationDevice)
        } else {
            @Suppress("DEPRECATION")
            manager.isSpeakerphoneOn = speaker && !manager.isWiredHeadsetOn
        }
        dark(!speaker)
    }

    private fun dark(wanted: Boolean) {
        val power = context.getSystemService(PowerManager::class.java) ?: return
        if (wanted && proximity == null && power.isWakeLockLevelSupported(PowerManager.PROXIMITY_SCREEN_OFF_WAKE_LOCK)) {
            proximity = power.newWakeLock(PowerManager.PROXIMITY_SCREEN_OFF_WAKE_LOCK, "lightsout:call").apply { acquire(4 * 3_600_000L) }
        } else if (!wanted) {
            proximity?.let { if (it.isHeld) it.release() }
            proximity = null
        }
    }

    fun end() {
        dark(false)
        val manager = audio() ?: return
        val mode = audioMode ?: return
        audioMode = null
        if (Build.VERSION.SDK_INT >= 31) manager.clearCommunicationDevice()
        else @Suppress("DEPRECATION") run { manager.isSpeakerphoneOn = false }
        manager.mode = mode
    }
}

/** The notification of a ringing call. On a TV the app asks on screen instead. Main thread. */
internal class CallRinger(private val context: Context) {
    private var ringing = false

    fun show(state: CallState) {
        val manager = context.getSystemService(NotificationManager::class.java) ?: return
        val wanted = state.phase == CallPhase.RINGING_IN && !state.screenMode && !isTv(context)
        if (wanted == ringing) return
        ringing = wanted
        if (!wanted) return manager.cancel(RING_ID)
        try {
            manager.createNotificationChannel(NotificationChannel(CALLS, "Calls", NotificationManager.IMPORTANCE_HIGH).apply {
                setSound(
                    RingtoneManager.getDefaultUri(RingtoneManager.TYPE_RINGTONE),
                    AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_NOTIFICATION_RINGTONE).build()
                )
                enableVibration(true)
            })
            val name = nearbyPlain(state.name).ifEmpty { "Lightsout" }
            fun screen(request: Int, answer: Boolean) = PendingIntent.getActivity(
                context, request, CallRingActivity.intent(context, answer),
                PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
            )
            val open = screen(0, false)
            val answer = screen(1, true)
            val decline = PendingIntent.getBroadcast(
                context, 0, Intent(context, CallDeclineReceiver::class.java), PendingIntent.FLAG_IMMUTABLE
            )
            val builder = NotificationCompat.Builder(context, CALLS)
                .setSmallIcon(android.R.drawable.stat_sys_phone_call)
                .setContentTitle("$name is calling")
                .setLargeIcon(faceShown.value?.bitmap(state.contact))
                .setContentIntent(open)
                .setFullScreenIntent(open, true)
                .setPriority(NotificationCompat.PRIORITY_MAX)
                .setCategory(NotificationCompat.CATEGORY_CALL)
                .setOngoing(true)
            if (Build.VERSION.SDK_INT >= 31) {
                builder.setStyle(NotificationCompat.CallStyle.forIncomingCall(Person.Builder().setName(name).setIcon(
                    faceShown.value?.bitmap(state.contact)?.let(IconCompat::createWithBitmap)
                ).build(), decline, answer))
            } else builder.addAction(0, "Decline", decline).addAction(0, "Answer", answer)
            manager.notify(RING_ID, builder.build().apply { flags = flags or Notification.FLAG_INSISTENT })
        } catch (e: Exception) {
            AppLog.w("Call", "The call cannot ring: ${e.javaClass.simpleName}")
        }
    }
}
