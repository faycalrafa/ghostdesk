package com.ghostdesk.android.ui.remote

import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material.icons.automirrored.outlined.VolumeOff
import androidx.compose.material.icons.outlined.Add
import androidx.compose.material.icons.outlined.Home
import androidx.compose.material.icons.outlined.KeyboardArrowDown
import androidx.compose.material.icons.outlined.KeyboardArrowUp
import androidx.compose.material.icons.outlined.Menu
import androidx.compose.material.icons.outlined.PlayArrow
import androidx.compose.material.icons.outlined.Remove
import androidx.compose.material.icons.outlined.SkipNext
import androidx.compose.material.icons.outlined.SkipPrevious
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.onClick
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.remote.RemoteAction
import com.ghostdesk.android.remote.RemoteOutput
import com.ghostdesk.android.theme.hairlineBorder
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

private const val FIRST_REPEAT_MS = 400L
private const val NEXT_REPEAT_MS = 80L

private val REPEATS = setOf(
    RemoteAction.UP, RemoteAction.DOWN, RemoteAction.LEFT, RemoteAction.RIGHT,
    RemoteAction.VOLUME_UP, RemoteAction.VOLUME_DOWN
)

/** The keys of the remote that are down, on the screen or on the phone. Main thread. */
class RemotePresser(private val scope: CoroutineScope, private val output: RemoteOutput, private val buzz: () -> Unit) {
    private val pressed = mutableMapOf<RemoteAction, Job?>()

    fun press(a: RemoteAction) {
        if (a in pressed) return
        buzz()
        output.action(a, true)
        pressed[a] = if (a !in REPEATS) null else scope.launch {
            delay(FIRST_REPEAT_MS)
            while (true) {
                output.action(a, false)
                output.action(a, true)
                delay(NEXT_REPEAT_MS)
            }
        }
    }

    fun release(a: RemoteAction) {
        if (a !in pressed) return
        pressed.remove(a)?.cancel()
        output.action(a, false)
    }

    fun releaseAll() = pressed.keys.toList().forEach(::release)
}

/** Laid out like the remote of a TV. */
@Composable
fun RemotePad(presser: RemotePresser) {
    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(20.dp, Alignment.CenterVertically),
        horizontalAlignment = Alignment.CenterHorizontally
    ) {
        // Directions and the order of the tracks do not turn around with the language.
        CompositionLocalProvider(LocalLayoutDirection provides LayoutDirection.Ltr) {
            Surface(shape = CircleShape, color = MaterialTheme.colorScheme.surfaceContainer, border = hairlineBorder()) {
                Box(Modifier.size(232.dp).padding(8.dp)) {
                    Key(presser, RemoteAction.UP, "Up", Icons.Outlined.KeyboardArrowUp, Modifier.align(Alignment.TopCenter))
                    Key(presser, RemoteAction.DOWN, "Down", Icons.Outlined.KeyboardArrowDown, Modifier.align(Alignment.BottomCenter))
                    Key(presser, RemoteAction.LEFT, "Left", null, Modifier.align(Alignment.CenterStart), label = "◀")
                    Key(presser, RemoteAction.RIGHT, "Right", null, Modifier.align(Alignment.CenterEnd), label = "▶")
                    Key(presser, RemoteAction.OK, "OK", null, Modifier.align(Alignment.Center), label = "OK", size = 80.dp)
                }
            }
            Row(horizontalArrangement = Arrangement.spacedBy(24.dp)) {
                Key(presser, RemoteAction.BACK, "Back", Icons.AutoMirrored.Outlined.ArrowBack)
                Key(presser, RemoteAction.HOME, "Home", Icons.Outlined.Home)
                Key(presser, RemoteAction.MENU, "Menu", Icons.Outlined.Menu)
            }
            Row(horizontalArrangement = Arrangement.spacedBy(24.dp)) {
                Key(presser, RemoteAction.VOLUME_DOWN, "Volume down", Icons.Outlined.Remove)
                Key(presser, RemoteAction.MUTE, "Mute", Icons.AutoMirrored.Outlined.VolumeOff)
                Key(presser, RemoteAction.VOLUME_UP, "Volume up", Icons.Outlined.Add)
            }
            Row(horizontalArrangement = Arrangement.spacedBy(24.dp)) {
                Key(presser, RemoteAction.PREVIOUS, "Previous", Icons.Outlined.SkipPrevious)
                Key(presser, RemoteAction.PLAY_PAUSE, "Play or pause", Icons.Outlined.PlayArrow)
                Key(presser, RemoteAction.NEXT, "Next", Icons.Outlined.SkipNext)
            }
        }
    }
}

@Composable
private fun Key(
    presser: RemotePresser, action: RemoteAction, description: String, icon: ImageVector?,
    modifier: Modifier = Modifier, label: String = "", size: Dp = 60.dp
) {
    Surface(
        modifier = modifier
            .size(size)
            .pointerInput(presser, action) {
                detectTapGestures(onPress = {
                    presser.press(action)
                    try {
                        tryAwaitRelease()
                    } finally {
                        presser.release(action)
                    }
                })
            }
            .semantics(mergeDescendants = true) {
                role = Role.Button
                contentDescription = description
                onClick {
                    presser.press(action)
                    presser.release(action)
                    true
                }
            },
        shape = CircleShape,
        color = MaterialTheme.colorScheme.surfaceContainerHigh,
        border = hairlineBorder()
    ) {
        Box(contentAlignment = Alignment.Center) {
            if (icon != null) Icon(icon, contentDescription = null) else Text(label, style = MaterialTheme.typography.titleMedium)
        }
    }
}
