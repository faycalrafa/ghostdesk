package com.ghostdesk.android.ui.remote

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material.icons.automirrored.outlined.VolumeDown
import androidx.compose.material.icons.automirrored.outlined.VolumeOff
import androidx.compose.material.icons.automirrored.outlined.VolumeUp
import androidx.compose.material.icons.outlined.Home
import androidx.compose.material.icons.outlined.KeyboardArrowDown
import androidx.compose.material.icons.outlined.KeyboardArrowUp
import androidx.compose.material.icons.outlined.Menu
import androidx.compose.material.icons.outlined.PlayArrow
import androidx.compose.material.icons.outlined.SkipNext
import androidx.compose.material.icons.outlined.SkipPrevious
import androidx.compose.material.icons.automirrored.outlined.KeyboardArrowLeft
import androidx.compose.material.icons.automirrored.outlined.KeyboardArrowRight
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.coerceIn
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.min
import com.ghostdesk.android.remote.RemoteAction
import com.ghostdesk.android.remote.RemoteOutput
import com.ghostdesk.android.theme.hairlineBorder
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

internal const val FIRST_REPEAT_MS = 400L
internal const val NEXT_REPEAT_MS = 80L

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

    fun hold(a: RemoteAction, down: Boolean) = if (down) press(a) else release(a)

    fun releaseAll() = pressed.keys.toList().forEach(::release)
}

/** The keys below the ring, in the rows of a TV remote. */
private val ROWS = listOf(
    listOf(
        Triple(RemoteAction.BACK, "Back", Icons.AutoMirrored.Outlined.ArrowBack),
        Triple(RemoteAction.HOME, "Home", Icons.Outlined.Home),
        Triple(RemoteAction.MENU, "Menu", Icons.Outlined.Menu)
    ),
    listOf(
        Triple(RemoteAction.VOLUME_DOWN, "Volume down", Icons.AutoMirrored.Outlined.VolumeDown),
        Triple(RemoteAction.MUTE, "Mute", Icons.AutoMirrored.Outlined.VolumeOff),
        Triple(RemoteAction.VOLUME_UP, "Volume up", Icons.AutoMirrored.Outlined.VolumeUp)
    ),
    listOf(
        Triple(RemoteAction.PREVIOUS, "Previous", Icons.Outlined.SkipPrevious),
        Triple(RemoteAction.PLAY_PAUSE, "Play or pause", Icons.Outlined.PlayArrow),
        Triple(RemoteAction.NEXT, "Next", Icons.Outlined.SkipNext)
    )
)

/** Laid out like the remote of a TV and sized to the room there is, so that nothing has to be scrolled. */
@Composable
fun RemotePad(presser: RemotePresser) {
    // Directions and the order of the tracks do not turn around with the language.
    CompositionLocalProvider(LocalLayoutDirection provides LayoutDirection.Ltr) {
        BoxWithConstraints(Modifier.fillMaxSize().padding(16.dp), contentAlignment = Alignment.Center) {
            val wide = maxWidth
            val high = maxHeight
            if (wide > high) {
                // On its side: the ring at the left, the keys at the right.
                val ring = min(high, wide * 0.44f).coerceIn(144.dp, 300.dp)
                Row(horizontalArrangement = Arrangement.spacedBy(48.dp), verticalAlignment = Alignment.CenterVertically) {
                    Ring(presser, ring)
                    Keys(presser, min(high / 3 - 8.dp, 72.dp), Modifier.width(ring.coerceIn(208.dp, 280.dp)).fillMaxHeight())
                }
            } else {
                val ring = min(wide * 0.72f, high * 0.44f).coerceIn(200.dp, 300.dp)
                Column(
                    Modifier.fillMaxHeight(), verticalArrangement = Arrangement.spacedBy(16.dp),
                    horizontalAlignment = Alignment.CenterHorizontally
                ) {
                    Ring(presser, ring)
                    Keys(presser, (ring * 0.27f).coerceIn(52.dp, 76.dp), Modifier.width(ring.coerceIn(224.dp, 280.dp)).weight(1f))
                }
            }
        }
    }
}

@Composable
private fun Ring(presser: RemotePresser, size: Dp) {
    val arrow = size * 0.3f
    Surface(shape = CircleShape, color = MaterialTheme.colorScheme.surfaceContainer, border = hairlineBorder()) {
        Box(Modifier.size(size).padding(6.dp)) {
            for ((action, name, icon, place) in listOf(
                Direction(RemoteAction.UP, "Up", Icons.Outlined.KeyboardArrowUp, Alignment.TopCenter),
                Direction(RemoteAction.DOWN, "Down", Icons.Outlined.KeyboardArrowDown, Alignment.BottomCenter),
                Direction(RemoteAction.LEFT, "Left", Icons.AutoMirrored.Outlined.KeyboardArrowLeft, Alignment.CenterStart),
                Direction(RemoteAction.RIGHT, "Right", Icons.AutoMirrored.Outlined.KeyboardArrowRight, Alignment.CenterEnd)
            )) {
                HoldKey(
                    name, { presser.hold(action, it) }, Modifier.align(place).size(arrow), shape = CircleShape,
                    color = Color.Transparent, border = null
                ) { Icon(icon, contentDescription = null, Modifier.size(arrow * 0.5f)) }
            }
            HoldKey(
                "OK", { presser.hold(RemoteAction.OK, it) }, Modifier.align(Alignment.Center).size(size * 0.34f), shape = CircleShape,
                color = MaterialTheme.colorScheme.primary, pressed = MaterialTheme.colorScheme.primary.copy(alpha = 0.6f),
                ink = MaterialTheme.colorScheme.onPrimary, border = null
            ) { Text("OK", style = MaterialTheme.typography.titleMedium) }
        }
    }
}

private data class Direction(val action: RemoteAction, val name: String, val icon: ImageVector, val place: Alignment)

/** The rows share the height of [modifier] among them. */
@Composable
private fun Keys(presser: RemotePresser, size: Dp, modifier: Modifier) {
    Column(modifier, verticalArrangement = Arrangement.SpaceEvenly) {
        for (row in ROWS) Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
            for ((action, name, icon) in row) {
                HoldKey(name, { presser.hold(action, it) }, Modifier.size(size), shape = CircleShape) {
                    Icon(icon, contentDescription = null, Modifier.size(24.dp))
                }
            }
        }
    }
}
