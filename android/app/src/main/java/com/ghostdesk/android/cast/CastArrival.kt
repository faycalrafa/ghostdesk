package com.ghostdesk.android.cast

import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.net.Uri
import androidx.core.app.NotificationCompat
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.remote.RemoteAccessibilityService
import com.ghostdesk.android.ui.cast.PlayerActivity

private const val CHANNEL = "cast"
private const val ARRIVAL_ID = 1

/** A cast that arrives opens the player where Android allows it, else it waits in a notification. */
internal class CastArrival(private val context: Context, private val onScreen: () -> Boolean) {
    private val manager = context.getSystemService(NotificationManager::class.java)

    /** The ready casts already handled. */
    private var arrived = emptySet<String>()

    fun update(shown: List<CastShown>) {
        val ready = shown.filter { it.ready }
        val ids = ready.map { it.channel }.toSet()
        (arrived - ids).forEach { manager?.cancel(it, ARRIVAL_ID) }
        ready.filter { it.channel !in arrived }.forEach(::open)
        arrived = ids
    }

    private fun open(cast: CastShown) {
        try {
            val play = Intent(context, PlayerActivity::class.java)
                .setData(Uri.fromParts("cast", cast.channel, null)) // keeps two intents apart
                .putExtra(PlayerActivity.CHANNEL, cast.channel)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
            // With the accessibility service on, Android lets the app start a screen from behind.
            if (onScreen() || RemoteAccessibilityService.hands() != null) context.startActivity(play)
            else notify(cast, play)
        } catch (e: Exception) {
            AppLog.w("Cast", "The player could not be opened: ${e.javaClass.simpleName}")
        }
    }

    private fun notify(cast: CastShown, play: Intent) {
        manager?.createNotificationChannel(NotificationChannel(CHANNEL, "Casts", NotificationManager.IMPORTANCE_HIGH))
        val start = PendingIntent.getActivity(context, 0, play, PendingIntent.FLAG_IMMUTABLE)
        val notification = NotificationCompat.Builder(context, CHANNEL)
            .setSmallIcon(android.R.drawable.ic_media_play)
            .setContentTitle("${nearbyPlain(cast.name)} casts ${nearbyPlain(cast.title)}")
            .setContentIntent(start)
            .addAction(0, "Play", start)
            .setPriority(NotificationCompat.PRIORITY_HIGH)
            .build()
        manager?.notify(cast.channel, ARRIVAL_ID, notification)
    }
}
