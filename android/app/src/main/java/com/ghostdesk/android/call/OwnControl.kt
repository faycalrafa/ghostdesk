package com.ghostdesk.android.call

import android.app.AppOpsManager
import android.content.Context
import android.os.Build
import android.os.Process
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.remote.RemoteAccessibilityService

/* A look from an own device (contract R11): how it is taken without a question, and what of the screen is in the call. */

/** By video that Android allows by itself, by pictures of the accessibility service, or by asking. */
internal enum class Way { VIDEO, PICTURES, ASK }

internal object OwnControl {
    /** [hands]: the accessibility service is on. [projectMedia]: Android asks nothing before the screen is shared. */
    fun decide(own: Boolean, ownControl: Boolean, hands: Boolean, sdk: Int, projectMedia: Boolean): Way = when {
        own && ownControl && hands && projectMedia -> Way.VIDEO
        own && ownControl && hands && sdk >= 30 -> Way.PICTURES
        else -> Way.ASK
    }
}

/** The way of a ringing look; [Way.ASK] for anything else. */
internal fun ownWay(context: Context, state: CallState): Way {
    if (state.phase != CallPhase.RINGING_IN || !state.screenMode || !state.own) return Way.ASK
    return OwnControl.decide(
        true, NearbyHub.settings(context).settings.value.ownControl, RemoteAccessibilityService.hands() != null,
        Build.VERSION.SDK_INT, projectsWithoutAsking(context)
    )
}

/** Whether `appops set … PROJECT_MEDIA allow` was run for this app. */
@Suppress("DEPRECATION")
internal fun projectsWithoutAsking(context: Context): Boolean = Build.VERSION.SDK_INT >= 29 && runCatching {
    context.getSystemService(AppOpsManager::class.java)
        .unsafeCheckOpNoThrow("android:project_media", Process.myUid(), context.packageName) == AppOpsManager.MODE_ALLOWED
}.getOrDefault(false)

/** A screen shared as single pictures; video may take its place. */
internal interface Pictures : ScreenTrack

/** The screen line of a call. [put] hands the new source to the connection, [later] closes one it has let go of. */
internal class ScreenLine(private val put: (ScreenTrack?) -> Unit, private val later: (() -> Unit) -> Unit) {
    var current: ScreenTrack? = null
        private set

    /** Video may be shared now. */
    val free: Boolean get() = current.let { it == null || it is Pictures }

    fun share(next: ScreenTrack) {
        val old = current
        current = next
        put(next)
        if (old != null) later { old.close() }
    }

    /** False when nothing was shared. */
    fun stop(): Boolean {
        val old = current ?: return false
        current = null
        put(null)
        later { old.close() }
        return true
    }

    /** The call is over: the caller closes what was there, after the connection. */
    fun release(): ScreenTrack? = current.also { current = null }
}

private const val PICTURE_MS = 350L
private const val PICTURE_SLOW_MS = 1_000L
private const val PICTURE_FAILURES = 3

/** When the next picture is asked for. */
internal class PicturePace {
    private var wait = PICTURE_MS
    private var failed = 0

    /** After an answer: how long to wait, or null to give up. [tooSoon] is Android's limit, and keeps the slow pace. */
    fun next(came: Boolean, tooSoon: Boolean): Long? {
        when {
            came -> failed = 0
            tooSoon -> wait = PICTURE_SLOW_MS
            else -> failed++
        }
        return wait.takeIf { failed < PICTURE_FAILURES }
    }
}
