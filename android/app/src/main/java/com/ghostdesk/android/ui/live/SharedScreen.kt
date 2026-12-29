package com.ghostdesk.android.ui.live

import androidx.compose.foundation.border
import androidx.compose.foundation.focusable
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.onKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.input.key.utf16CodePoint
import androidx.compose.ui.input.pointer.PointerEventType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.remote.RemoteAction
import com.ghostdesk.android.remote.RemoteNetworkOutput
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.ui.call.VideoView
import kotlin.math.roundToInt
import org.webrtc.EglBase
import org.webrtc.VideoTrack

/** Where ([x], [y]) of a box is on the contained picture, as parts of 65 535; null on the letter boxes. */
internal fun pictureAt(boxW: Float, boxH: Float, picW: Int, picH: Int, x: Float, y: Float): Pair<Int, Int>? {
    if (boxW <= 0 || boxH <= 0 || picW <= 0 || picH <= 0) return null
    val scale = minOf(boxW / picW, boxH / picH)
    val w = picW * scale
    val h = picH * scale
    val px = (x - (boxW - w) / 2) / w
    val py = (y - (boxH - h) / 2) / h
    if (px < 0 || px > 1 || py < 0 || py > 1) return null
    return (px * 65535).roundToInt() to (py * 65535).roundToInt()
}

private val KEY_CODES = mapOf(
    android.view.KeyEvent.KEYCODE_ENTER to "Enter", android.view.KeyEvent.KEYCODE_DEL to "Backspace",
    android.view.KeyEvent.KEYCODE_FORWARD_DEL to "Delete", android.view.KeyEvent.KEYCODE_TAB to "Tab",
    android.view.KeyEvent.KEYCODE_ESCAPE to "Escape", android.view.KeyEvent.KEYCODE_DPAD_LEFT to "ArrowLeft",
    android.view.KeyEvent.KEYCODE_DPAD_RIGHT to "ArrowRight", android.view.KeyEvent.KEYCODE_DPAD_UP to "ArrowUp",
    android.view.KeyEvent.KEYCODE_DPAD_DOWN to "ArrowDown"
)

/**
 * The other side's screen, [width] by [height]. With [control], touch, a mouse and a keyboard go to [device] over
 * `remote`, and a phone gets its three buttons below.
 */
@Composable
internal fun SharedScreen(
    track: VideoTrack, egl: EglBase.Context, label: String, width: Int, height: Int,
    control: Boolean, device: String, phone: Boolean, modifier: Modifier = Modifier
) {
    var output by remember { mutableStateOf<RemoteNetworkOutput?>(null) }
    val known = NearbyHub.devices.collectAsState().value.find { it.id == device }
    DisposableEffect(control, device, known != null) {
        val made = known?.takeIf { control }?.let { RemoteNetworkOutput(NearbyHub.services, it) }
        output = made
        onDispose {
            made?.close()
            output = null
        }
    }
    val accent = MaterialTheme.colorScheme.primary
    Column(if (control) modifier.border(2.dp, accent).padding(2.dp) else modifier) {
        Box(Modifier.weight(1f).fillMaxWidth(), contentAlignment = Alignment.Center) {
            val shape = if (width > 0 && height > 0) Modifier.aspectRatio(width.toFloat() / height) else Modifier.fillMaxSize()
            VideoView(track, egl, label, shape)
            val to = output
            if (control && to != null) Box(Modifier.fillMaxSize().touches(to, width, height, label))
        }
        val to = output
        if (control && phone && to != null) Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.Center) {
            for ((words, action) in listOf("Back" to RemoteAction.BACK, "Home" to RemoteAction.HOME, "Recent apps" to RemoteAction.RECENT)) {
                TextButton({
                    to.action(action, true)
                    to.action(action, false)
                }, Modifier.tvFocus(), shape = MaterialTheme.shapes.small) { Text(words) }
            }
        }
    }
}

@Composable
private fun Modifier.touches(to: RemoteNetworkOutput, width: Int, height: Int, label: String): Modifier {
    val focus = remember { FocusRequester() }
    return this
        .semantics { contentDescription = "$label: the other screen" }
        .focusRequester(focus)
        .onKeyEvent { event ->
            val down = event.type == KeyEventType.KeyDown
            val code = KEY_CODES[event.nativeKeyEvent.keyCode]
            val typed = event.utf16CodePoint
            when {
                code != null -> to.key(code, 0, down)
                typed >= 32 -> if (down) to.text(String(Character.toChars(typed)))
                else -> return@onKeyEvent false
            }
            true
        }
        .focusable()
        .pointerInput(to, width, height) {
            fun at(x: Float, y: Float) = pictureAt(size.width.toFloat(), size.height.toFloat(), width, height, x, y)
            awaitEachGesture {
                val down = awaitFirstDown()
                runCatching { focus.requestFocus() }
                var last = at(down.position.x, down.position.y) ?: return@awaitEachGesture
                to.point(1, last.first, last.second)
                down.consume()
                try {
                    while (true) {
                        val change = awaitPointerEvent().changes.firstOrNull { it.id == down.id } ?: break
                        change.consume()
                        at(change.position.x, change.position.y)?.let { last = it }
                        if (!change.pressed) break
                        to.point(0, last.first, last.second)
                    }
                } finally {
                    to.point(2, last.first, last.second)
                }
            }
        }
        .pointerInput(to) { // a mouse wheel
            awaitPointerEventScope {
                while (true) {
                    val event = awaitPointerEvent()
                    if (event.type != PointerEventType.Scroll) continue
                    val by = event.changes.firstOrNull()?.scrollDelta ?: continue
                    to.scroll((by.x * 120).roundToInt(), (by.y * 120).roundToInt())
                }
            }
        }
}
