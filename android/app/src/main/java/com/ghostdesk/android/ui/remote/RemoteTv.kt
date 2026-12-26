package com.ghostdesk.android.ui.remote

import android.view.KeyEvent
import androidx.compose.foundation.focusable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.input.key.onKeyEvent
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.ghostdesk.android.remote.RemoteAction

private const val HELD_BACK_MS = 500L

/** The remote of this TV is the remote of the other device. A short Back leaves; a held one goes there. */
@Composable
internal fun TvRemote(presser: RemotePresser, name: String, onLeave: () -> Unit) {
    val focus = remember { FocusRequester() }
    var back by remember { mutableStateOf(false) } // the held Back went to the device
    LaunchedEffect(Unit) { runCatching { focus.requestFocus() } }
    Box(
        Modifier.fillMaxSize().focusRequester(focus)
            .onKeyEvent { event ->
                val native = event.nativeKeyEvent
                val down = native.action == KeyEvent.ACTION_DOWN
                if (native.keyCode == KeyEvent.KEYCODE_BACK) {
                    if (down && !back && native.eventTime - native.downTime >= HELD_BACK_MS) {
                        back = true
                        presser.press(RemoteAction.BACK)
                    } else if (!down) {
                        if (back) presser.release(RemoteAction.BACK) else onLeave()
                        back = false
                    }
                    return@onKeyEvent true
                }
                val action = tvAction(native.keyCode) ?: return@onKeyEvent false
                if (!down) presser.release(action) else if (native.repeatCount == 0) presser.press(action)
                true
            }
            .focusable(),
        contentAlignment = Alignment.Center
    ) {
        Text(
            "Your remote controls $name. Hold Back to go back there; press Back to leave.",
            fontSize = 18.sp, color = MaterialTheme.colorScheme.onSurface, modifier = Modifier.padding(32.dp)
        )
    }
}

private fun tvAction(code: Int): RemoteAction? = when (code) {
    KeyEvent.KEYCODE_DPAD_UP -> RemoteAction.UP
    KeyEvent.KEYCODE_DPAD_DOWN -> RemoteAction.DOWN
    KeyEvent.KEYCODE_DPAD_LEFT -> RemoteAction.LEFT
    KeyEvent.KEYCODE_DPAD_RIGHT -> RemoteAction.RIGHT
    KeyEvent.KEYCODE_DPAD_CENTER, KeyEvent.KEYCODE_ENTER -> RemoteAction.OK
    KeyEvent.KEYCODE_MENU -> RemoteAction.MENU
    KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE, KeyEvent.KEYCODE_MEDIA_PLAY, KeyEvent.KEYCODE_MEDIA_PAUSE -> RemoteAction.PLAY_PAUSE
    KeyEvent.KEYCODE_MEDIA_NEXT -> RemoteAction.NEXT
    KeyEvent.KEYCODE_MEDIA_PREVIOUS -> RemoteAction.PREVIOUS
    KeyEvent.KEYCODE_MEDIA_STOP -> RemoteAction.STOP
    KeyEvent.KEYCODE_MEDIA_FAST_FORWARD -> RemoteAction.FORWARD
    KeyEvent.KEYCODE_MEDIA_REWIND -> RemoteAction.REWIND
    else -> null
}
