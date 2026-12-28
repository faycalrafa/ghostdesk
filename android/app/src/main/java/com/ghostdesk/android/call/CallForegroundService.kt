package com.ghostdesk.android.call

import android.Manifest
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.content.pm.ServiceInfo
import android.os.IBinder
import androidx.core.app.NotificationCompat
import androidx.core.app.ServiceCompat
import androidx.core.content.ContextCompat
import com.ghostdesk.android.MainActivity
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.face.faceShown
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain

private const val ONGOING = "ghostdesk_call_on"
private const val ONGOING_ID = 4213
private const val END = "com.ghostdesk.android.call.END"
private const val STOP_SHARE = "com.ghostdesk.android.call.STOP_SHARE"

/** `Decline` of the ringing notification. */
class CallDeclineReceiver : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        NearbyHub.settings(context)
        NearbyHub.calls.hangUp()
    }
}

/**
 * Runs while a call uses the microphone, and the camera while it is on. Android starts these types only from what is on
 * screen: from `Answer`, `Call` and the call's own screen. It stops itself.
 */
class CallForegroundService : Service() {
    private var lastStart = 0

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        lastStart = startId
        NearbyHub.settings(this)
        val calls = NearbyHub.calls
        if (intent?.action == END) calls.hangUp()
        if (intent?.action == STOP_SHARE) calls.stopShare()
        val state = calls.state.value
        val camera = calls.view.value.cam && granted(Manifest.permission.CAMERA)
        val projecting = calls.projecting
        var types = if (!state.screenMode && granted(Manifest.permission.RECORD_AUDIO)) ServiceInfo.FOREGROUND_SERVICE_TYPE_MICROPHONE else 0
        if (camera) types = types or ServiceInfo.FOREGROUND_SERVICE_TYPE_CAMERA
        if (projecting) types = types or ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION
        getSystemService(NotificationManager::class.java)
            ?.createNotificationChannel(NotificationChannel(ONGOING, "Ongoing call", NotificationManager.IMPORTANCE_LOW))
        val open = PendingIntent.getActivity(this, 0, Intent(this, MainActivity::class.java), PendingIntent.FLAG_IMMUTABLE)
        val end = PendingIntent.getService(
            this, 0, Intent(this, CallForegroundService::class.java).setAction(END), PendingIntent.FLAG_IMMUTABLE
        )
        val stopShare = PendingIntent.getService(
            this, 1, Intent(this, CallForegroundService::class.java).setAction(STOP_SHARE), PendingIntent.FLAG_IMMUTABLE
        )
        val looked = state.screenMode && state.incoming
        val name = nearbyPlain(state.name)
        val builder = NotificationCompat.Builder(this, ONGOING)
            .setSmallIcon(android.R.drawable.stat_sys_phone_call)
            .setContentTitle(if (looked) "$name sees this screen" else "In a call with $name")
            .setContentIntent(open)
            .setLargeIcon(faceShown.value?.bitmap(state.contact))
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setForegroundServiceBehavior(NotificationCompat.FOREGROUND_SERVICE_IMMEDIATE)
        if (projecting) builder.addAction(0, "Stop sharing", stopShare)
        val notification = builder.addAction(0, "End call", end).build()
        // Android demands the notification after every start, also when the call is already over.
        try {
            ServiceCompat.startForeground(this, ONGOING_ID, notification, types)
        } catch (e: Exception) {
            AppLog.w("Call", "Android refused the foreground service: ${e.javaClass.simpleName}")
            if (projecting) calls.projectionFailed()
            stopSelf()
            return START_NOT_STICKY
        }
        if (!state.live) end()
        else {
            running = this
            if (projecting) calls.projectionReady()
        }
        return START_NOT_STICKY
    }

    private fun end() {
        running = null
        if (stopSelfResult(lastStart)) ServiceCompat.stopForeground(this, ServiceCompat.STOP_FOREGROUND_REMOVE)
    }

    private fun granted(permission: String) = ContextCompat.checkSelfPermission(this, permission) == PackageManager.PERMISSION_GRANTED

    override fun onDestroy() {
        running = null
        super.onDestroy()
    }

    companion object {
        private var running: CallForegroundService? = null

        /** Also to change the types. Without the microphone there is no such service: the call runs on screen only. */
        fun start(context: Context) {
            NearbyHub.settings(context)
            val microphone = !NearbyHub.calls.state.value.screenMode &&
                ContextCompat.checkSelfPermission(context, Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED
            if (!microphone && !NearbyHub.calls.projecting) return
            try {
                ContextCompat.startForegroundService(context, Intent(context, CallForegroundService::class.java))
            } catch (e: Exception) {
                AppLog.w("Call", "The foreground service cannot start: ${e.javaClass.simpleName}")
            }
        }

        /** The call is over. Main thread. */
        fun stop() {
            running?.end()
        }
    }
}
