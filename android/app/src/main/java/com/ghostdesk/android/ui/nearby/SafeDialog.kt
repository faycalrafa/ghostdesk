package com.ghostdesk.android.ui.nearby

import android.os.Build
import android.view.MotionEvent
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.ExperimentalComposeUiApi
import androidx.compose.ui.Modifier
import androidx.compose.ui.input.pointer.pointerInteropFilter
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.window.DialogWindowProvider
import com.ghostdesk.android.data.AppLog
import kotlinx.coroutines.delay

/** How long a dialog ignores taps, which were meant for what it covers. */
private const val SETTLE_MS = 700L

/** False at first and after every change of [keys], until people could see what they would tap. */
@Composable
internal fun rememberSettled(vararg keys: Any?): MutableState<Boolean> {
    val settled = remember(*keys) { mutableStateOf(false) }
    LaunchedEffect(settled) {
        delay(SETTLE_MS)
        settled.value = true
    }
    return settled
}

/** `FLAG_WINDOW_IS_PARTIALLY_OBSCURED`, which has a public name only since Android 10. */
private const val PARTLY_COVERED = 0x2

/**
 * Keeps other apps from lying over a dialog that must not be answered unseen. Android drops taps where one covers
 * the dialog, and [uncovered] those on a button while one covers any other part of it.
 */
internal class DialogCover {
    private var covered by mutableStateOf(false)

    /** Must be called inside the dialog, whose window it changes. Says why taps do nothing. */
    @Composable
    fun Notice() {
        val view = LocalView.current
        SideEffect {
            val window = (view.parent as? DialogWindowProvider)?.window ?: return@SideEffect
            window.decorView.filterTouchesWhenObscured = true
            if (Build.VERSION.SDK_INT >= 31) {
                try {
                    window.setHideOverlayWindows(true)
                } catch (e: SecurityException) {
                    AppLog.w("Nearby", "Other apps' windows cannot be hidden: $e")
                }
            }
        }
        if (covered) {
            Text(
                text = "Another app covers part of the screen. Close it, then try again.",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.error
            )
        }
    }

    @OptIn(ExperimentalComposeUiApi::class)
    fun uncovered(): Modifier = Modifier.pointerInteropFilter { touch ->
        val partly = touch.flags and (PARTLY_COVERED or MotionEvent.FLAG_WINDOW_IS_OBSCURED) != 0
        if (touch.actionMasked == MotionEvent.ACTION_DOWN) covered = partly
        partly // taken, so the button never sees it
    }
}
