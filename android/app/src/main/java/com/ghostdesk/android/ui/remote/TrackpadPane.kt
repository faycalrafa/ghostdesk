package com.ghostdesk.android.ui.remote

import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.input.pointer.positionChange
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.remote.RemoteOutput
import com.ghostdesk.android.theme.hairlineBorder
import kotlin.math.hypot
import kotlin.math.max

/* The rules of the trackpad of the web page (web/hub/remote-pad.js), with dp for its pixels. */

private const val SLOW = 4f
private const val FAST_AT = 24f
private const val FAST = 2.5f
private const val TAP_MS = 250L
private const val TAP_REACH = 8f
private const val DOUBLE_MS = 300L
private const val SCROLL_PER_DP = 3f // 120 is one notch

/** Speed 1.0 below 4 and up to 2.5 above 24 in one event. */
internal fun trackpadSpeed(distance: Float): Float =
    1f + ((distance - SLOW) / (FAST_AT - SLOW)).coerceIn(0f, 1f) * (FAST - 1f)

/** Keeps what is left of a fraction, so that slow movements are not lost. */
private class Whole {
    private var x = 0f
    private var y = 0f
    fun add(dx: Float, dy: Float, send: (Int, Int) -> Unit) {
        x += dx
        y += dy
        val stepX = x.toInt()
        val stepY = y.toInt()
        x -= stepX
        y -= stepY
        if (stepX != 0 || stepY != 0) send(stepX, stepY)
    }
}

@Composable
fun TrackpadPane(output: RemoteOutput) {
    Column(Modifier.fillMaxSize().padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Surface(
            modifier = Modifier.weight(1f).fillMaxWidth()
                .semantics { contentDescription = "Trackpad" }
                .pointerInput(output) {
                    val moved = Whole()
                    val scrolled = Whole()
                    var tapAt = -DOUBLE_MS
                    fun click(i: Int) {
                        output.button(i, true)
                        output.button(i, false)
                    }
                    awaitEachGesture {
                        val start = awaitFirstDown(requireUnconsumed = false).uptimeMillis
                        var travel = 0f
                        var most = 1
                        var end = start
                        // Tap, then hold: the left button stays down.
                        val dragging = start - tapAt < DOUBLE_MS
                        if (dragging) output.button(0, true)
                        try {
                            while (true) {
                                val changes = awaitPointerEvent().changes
                                val down = changes.count { it.pressed }
                                most = max(most, down)
                                for (change in changes) {
                                    if (!change.pressed || !change.previousPressed) continue
                                    val delta = change.positionChange()
                                    val dx = delta.x.toDp().value
                                    val dy = delta.y.toDp().value
                                    val distance = hypot(dx, dy)
                                    travel += distance
                                    if (most == 1) {
                                        val speed = trackpadSpeed(distance)
                                        moved.add(dx * speed, dy * speed, output::move)
                                    } else if (down > 1) {
                                        // Fingers up show what is below, as on a touch screen.
                                        scrolled.add(-dx * SCROLL_PER_DP / down, -dy * SCROLL_PER_DP / down, output::scroll)
                                    }
                                }
                                changes.forEach { it.consume() }
                                end = changes.firstOrNull()?.uptimeMillis ?: end
                                if (down == 0) break
                            }
                            val tap = end - start < TAP_MS && travel < TAP_REACH * most
                            if (dragging) {
                                tapAt = -DOUBLE_MS
                            } else if (tap && most == 1) {
                                click(0)
                                tapAt = end
                            } else if (tap && most == 2) {
                                click(2)
                            }
                        } finally {
                            if (dragging) output.button(0, false)
                        }
                    }
                },
            shape = MaterialTheme.shapes.medium,
            color = MaterialTheme.colorScheme.surfaceContainer,
            border = hairlineBorder()
        ) { Box(Modifier.fillMaxSize()) }
        Text(
            "Tap to click, two fingers to right-click or scroll, tap then hold to drag.",
            style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
            textAlign = TextAlign.Center, modifier = Modifier.fillMaxWidth()
        )
    }
}
