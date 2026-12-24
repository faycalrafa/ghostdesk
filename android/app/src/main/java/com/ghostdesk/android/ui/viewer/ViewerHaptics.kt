package com.ghostdesk.android.ui.viewer

import android.content.Context
import android.os.VibrationEffect
import android.os.Vibrator

class ViewerHaptics(private val context: Context) {
    fun vibrate(ms: Int) {
        try {
            val vibrator = context.getSystemService(Context.VIBRATOR_SERVICE) as? Vibrator ?: return
            vibrator.vibrate(
                VibrationEffect.createOneShot(clampMs(ms), VibrationEffect.DEFAULT_AMPLITUDE)
            )
        } catch (_: RuntimeException) {
        }
    }

    companion object {
        fun clampMs(ms: Int): Long = ms.coerceIn(1, 50).toLong()
    }
}
