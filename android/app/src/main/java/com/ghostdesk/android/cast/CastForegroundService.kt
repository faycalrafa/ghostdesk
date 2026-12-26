package com.ghostdesk.android.cast

import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder
import androidx.core.app.NotificationCompat
import androidx.core.app.ServiceCompat
import androidx.core.content.ContextCompat
import com.ghostdesk.android.MainActivity
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.launch

private const val CHANNEL = "casting"
private const val NOTICE_ID = 7_201
private const val STOP = "com.ghostdesk.android.cast.STOP"

/** Keeps the phone serving while it casts, with "Stop" in its notice. */
class CastForegroundService : Service() {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main)
    private var watching = false

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        NearbyHub.settings(this)
        if (intent?.action == STOP) NearbyHub.cast.stop()
        try {
            val type = if (Build.VERSION.SDK_INT >= 29) ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK else 0
            ServiceCompat.startForeground(this, NOTICE_ID, notice(NearbyHub.cast.state.value.title), type)
        } catch (e: Exception) {
            AppLog.w("Cast", "Android refused the foreground service: ${e.javaClass.simpleName}")
            stopSelf()
            return START_NOT_STICKY
        }
        if (!watching) {
            watching = true
            scope.launch {
                NearbyHub.cast.state.map { it.active to it.title }.distinctUntilChanged().collect { (active, title) ->
                    if (active) {
                        getSystemService(NotificationManager::class.java)?.notify(NOTICE_ID, notice(title))
                    } else {
                        ServiceCompat.stopForeground(this@CastForegroundService, ServiceCompat.STOP_FOREGROUND_REMOVE)
                        stopSelf()
                    }
                }
            }
        }
        return START_NOT_STICKY
    }

    override fun onDestroy() {
        scope.cancel()
        super.onDestroy()
    }

    private fun notice(title: String) = run {
        getSystemService(NotificationManager::class.java)
            ?.createNotificationChannel(NotificationChannel(CHANNEL, "Casting", NotificationManager.IMPORTANCE_LOW))
        val open = PendingIntent.getActivity(this, 0, Intent(this, MainActivity::class.java), PendingIntent.FLAG_IMMUTABLE)
        val stop = PendingIntent.getService(
            this, 0, Intent(this, CastForegroundService::class.java).setAction(STOP), PendingIntent.FLAG_IMMUTABLE
        )
        NotificationCompat.Builder(this, CHANNEL)
            .setSmallIcon(android.R.drawable.ic_media_play)
            .setContentTitle(if (title.isEmpty()) "Casting" else "Casting ${nearbyPlain(title)}")
            .setContentIntent(open)
            .addAction(0, "Stop", stop)
            .setOngoing(true)
            .build()
    }

    companion object {
        fun start(context: Context) {
            try {
                ContextCompat.startForegroundService(context, Intent(context, CastForegroundService::class.java))
            } catch (e: Exception) {
                AppLog.w("Cast", "The foreground service cannot start: ${e.javaClass.simpleName}")
            }
        }
    }
}
