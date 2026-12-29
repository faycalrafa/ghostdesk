package com.ghostdesk.android.live

import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.IBinder
import androidx.core.app.NotificationCompat
import androidx.core.app.ServiceCompat
import androidx.core.content.ContextCompat
import com.ghostdesk.android.MainActivity
import com.ghostdesk.android.call.CallState
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.face.faceShown
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain

private const val ONGOING = "ghostdesk_live"
private const val ONGOING_ID = 4218
private const val STOP = "com.ghostdesk.android.live.STOP"

/**
 * Runs while a live screen session projects this phone's screen (mediaProjection type).
 * Stops itself once projection or the session ends.
 */
class LiveForegroundService : Service() {
    private var lastStart = 0

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        lastStart = startId
        NearbyHub.settings(this)
        val live = NearbyHub.live
        if (intent?.action == STOP) live.hangUp()
        val state = live.state.value
        val projecting = live.projecting
        val types = if (projecting) ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION else 0
        val notification = buildNotification(state)
        try {
            ServiceCompat.startForeground(this, ONGOING_ID, notification, types)
        } catch (e: Exception) {
            AppLog.w("Live", "Android refused the foreground service: ${e.javaClass.simpleName}")
            if (projecting) live.projectionFailed()
            stopSelf()
            return START_NOT_STICKY
        }
        if (!state.live || !projecting) end()
        else {
            running = this
            live.projectionReady()
        }
        return START_NOT_STICKY
    }

    private fun buildNotification(state: CallState) = run {
        getSystemService(NotificationManager::class.java)
            ?.createNotificationChannel(NotificationChannel(ONGOING, "Live screen", NotificationManager.IMPORTANCE_LOW))
        val open = PendingIntent.getActivity(this, 0, Intent(this, MainActivity::class.java), PendingIntent.FLAG_IMMUTABLE)
        val stop = PendingIntent.getService(
            this, 0, Intent(this, LiveForegroundService::class.java).setAction(STOP), PendingIntent.FLAG_IMMUTABLE
        )
        val name = nearbyPlain(state.name)
        val title = if (state.given) "$name controls this phone" else "$name sees this screen"
        NotificationCompat.Builder(this, ONGOING)
            .setSmallIcon(android.R.drawable.stat_sys_phone_call)
            .setContentTitle(title)
            .setContentIntent(open)
            .setLargeIcon(faceShown.value?.bitmap(state.contact))
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setForegroundServiceBehavior(NotificationCompat.FOREGROUND_SERVICE_IMMEDIATE)
            .addAction(0, "Stop", stop)
            .build()
    }

    private fun refresh(state: CallState) {
        getSystemService(NotificationManager::class.java)?.notify(ONGOING_ID, buildNotification(state))
    }

    private fun end() {
        running = null
        if (stopSelfResult(lastStart)) ServiceCompat.stopForeground(this, ServiceCompat.STOP_FOREGROUND_REMOVE)
    }

    override fun onDestroy() {
        running = null
        super.onDestroy()
    }

    companion object {
        private var running: LiveForegroundService? = null

        fun start(context: Context) {
            NearbyHub.settings(context)
            if (!NearbyHub.live.projecting) return
            try {
                ContextCompat.startForegroundService(context, Intent(context, LiveForegroundService::class.java))
            } catch (e: Exception) {
                AppLog.w("Live", "The foreground service cannot start: ${e.javaClass.simpleName}")
            }
        }

        internal fun update(state: CallState) {
            running?.refresh(state)
        }

        fun stop() {
            running?.end()
        }
    }
}
