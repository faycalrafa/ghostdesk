package com.ghostdesk.android.ui.nearby

import android.os.Build
import android.view.MotionEvent
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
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
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.DialogProperties
import androidx.compose.ui.window.DialogWindowProvider
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.nearby.NearbyTransfer
import com.ghostdesk.android.nearby.nearbyCode
import com.ghostdesk.android.nearby.nearbyFileLines
import com.ghostdesk.android.nearby.NEARBY_OWN_USER_WARNING
import com.ghostdesk.android.nearby.nearbyRequestSummary
import com.ghostdesk.android.nearby.nearbySize
import com.ghostdesk.android.nearby.nearbyVia
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.dialogHairline
import com.ghostdesk.android.theme.hairlineBorder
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

/** A stranger's request. It leaves only through its buttons, or when it ends by itself. */
@Composable
fun NearbyRequestDialog(request: NearbyTransfer, onAnswer: (accept: Boolean) -> Unit) {
    // Also after an answer, so that the second tap of two never reaches the next request.
    var ready by rememberSettled(request.id)
    val cover = remember { DialogCover() }
    fun answer(accept: Boolean) {
        ready = false
        onAnswer(accept)
    }
    AlertDialog(
        modifier = Modifier.dialogHairline(),
        containerColor = MaterialTheme.colorScheme.surfaceContainer,
        tonalElevation = 0.dp,
        shape = MaterialTheme.shapes.extraLarge,
        properties = DialogProperties(dismissOnBackPress = false, dismissOnClickOutside = false),
        onDismissRequest = {},
        title = {
            Text(
                text = nearbyRequestSummary(request),
                style = MaterialTheme.typography.titleLarge
            )
        },
        text = {
            Column(
                modifier = Modifier.verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(12.dp)
            ) {
                Column {
                    Text(
                        text = "Code ${nearbyCode(request.peerId).orEmpty()}${nearbyVia(request.overTailnet)}",
                        style = CodeTextStyle,
                        color = MaterialTheme.colorScheme.onSurface
                    )
                    Text(
                        text = "The code must match the one on the sending device. Anyone can use any name.",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant
                    )
                }
                cover.Notice()
                if (request.claimsOwnUser) {
                    Text(
                        text = NEARBY_OWN_USER_WARNING,
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.error
                    )
                }
                // Above the names, which a small screen may cut off.
                Text(
                    text = "Total ${nearbySize(request.total)}",
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurface
                )
                FileLines(nearbyFileLines(request.files))
            }
        },
        dismissButton = {
            OutlinedButton(
                onClick = { answer(false) },
                enabled = ready,
                modifier = Modifier.heightIn(min = 48.dp),
                shape = MaterialTheme.shapes.small,
                border = hairlineBorder()
            ) { Text("Refuse") }
        },
        confirmButton = {
            Button(
                onClick = { answer(true) },
                enabled = ready,
                modifier = cover.uncovered().heightIn(min = 48.dp),
                shape = MaterialTheme.shapes.small
            ) { Text("Accept") }
        }
    )
}
