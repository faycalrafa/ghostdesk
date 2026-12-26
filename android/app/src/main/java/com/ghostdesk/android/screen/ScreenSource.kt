package com.ghostdesk.android.screen

import android.app.KeyguardManager
import android.content.Context
import android.graphics.Bitmap
import android.hardware.display.DisplayManager
import android.os.Build
import android.os.PowerManager
import android.view.Display
import com.ghostdesk.android.remote.RemoteAccessibilityService
import java.io.ByteArrayOutputStream
import java.util.concurrent.CompletableFuture
import java.util.concurrent.TimeUnit

/** A picture of a screen, as PNG. It lives in memory only. */
class ScreenPicture(val png: ByteArray, val width: Int, val height: Int) {
    fun wipe() = png.fill(0)
}

/** Where pictures of this device's own screen come from. Not for the main thread. */
interface ScreenSource {
    /** Why there can be no picture now, in the words of C10, or null. */
    fun problem(): String?

    /** True while GhostDesk itself, or settings that name it, are on the screen. No friend may see those. */
    fun guarded(): Boolean

    /** Null when Android gives none within [waitMs]. */
    fun take(waitMs: Long): ScreenPicture?
}

/** With the accessibility service, which the owner switches on themselves. */
internal class AccessibilityScreen(
    private val context: Context, private val service: () -> RemoteAccessibilityService? = RemoteAccessibilityService::screen
) : ScreenSource {
    override fun problem(): String? = when {
        Build.VERSION.SDK_INT < 30 -> "unavailable"
        service() == null -> "permission"
        !lit() || context.getSystemService(KeyguardManager::class.java)?.isKeyguardLocked != false -> "unavailable"
        else -> null
    }

    private fun lit(): Boolean = context.getSystemService(PowerManager::class.java)?.isInteractive == true &&
        context.getSystemService(DisplayManager::class.java)?.getDisplay(Display.DEFAULT_DISPLAY)?.state == Display.STATE_ON

    override fun guarded(): Boolean = service()?.guarded() ?: true

    override fun take(waitMs: Long): ScreenPicture? {
        if (Build.VERSION.SDK_INT < 30) return null
        val coming = CompletableFuture<Bitmap?>()
        // One that comes too late is nobody's.
        service()?.picture { if (!coming.complete(it)) it?.forget() } ?: return null
        val bitmap = try {
            coming.get(waitMs, TimeUnit.MILLISECONDS)
        } catch (_: Exception) {
            if (coming.cancel(false)) null else runCatching { coming.get() }.getOrNull()
        } ?: return null
        try {
            val out = ByteArrayOutputStream(1 shl 20)
            bitmap.setHasAlpha(false)
            return if (bitmap.compress(Bitmap.CompressFormat.PNG, 100, out)) ScreenPicture(out.toByteArray(), bitmap.width, bitmap.height) else null
        } finally {
            bitmap.forget()
        }
    }

    private fun Bitmap.forget() {
        eraseColor(0)
        recycle()
    }
}
