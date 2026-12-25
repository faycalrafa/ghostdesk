package com.ghostdesk.android.ui.remote

import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.onClick
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.theme.hairlineBorder

/** Where a part stands in its third of the pad, in units of [u]. */
internal fun Modifier.place(u: Dp, x: Int, y: Int, w: Int, h: Int = w): Modifier =
    offset(u * x, u * y).size(u * w, u * h)

/**
 * Follows the finger that first touches this part until it leaves the glass. Other parts follow
 * their own fingers at the same time. [at] gets -1..1 from the middle.
 */
@Composable
private fun Modifier.finger(at: (Offset) -> Unit, up: () -> Unit): Modifier {
    val moved by rememberUpdatedState(at)
    val lifted by rememberUpdatedState(up)
    return pointerInput(Unit) {
        fun middle(p: Offset) = Offset(p.x / size.width * 2 - 1, p.y / size.height * 2 - 1)
        awaitEachGesture {
            val first = awaitFirstDown(requireUnconsumed = false)
            first.consume()
            try {
                moved(middle(first.position))
                while (true) {
                    val change = awaitPointerEvent().changes.firstOrNull { it.id == first.id } ?: break
                    change.consume()
                    if (!change.pressed) break
                    moved(middle(change.position))
                }
            } finally {
                lifted()
            }
        }
    }
}

@Composable
private fun Part(modifier: Modifier, shape: Shape, held: Boolean, content: @Composable () -> Unit) {
    Surface(
        modifier = modifier,
        shape = shape,
        color = if (held) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surfaceContainerHigh,
        border = hairlineBorder()
    ) { Box(contentAlignment = Alignment.Center) { content() } }
}

/** [press] is called with true when the button goes down and false when it is let go. */
@Composable
internal fun PadButton(
    label: String, description: String, modifier: Modifier, shape: Shape = CircleShape, press: (Boolean) -> Unit
) {
    var held by remember { mutableStateOf(false) }
    fun set(down: Boolean) {
        if (down != held) {
            held = down
            press(down)
        }
    }
    Part(
        modifier
            .finger({ set(true) }, { set(false) })
            .semantics(mergeDescendants = true) {
                role = Role.Button
                contentDescription = description
                onClick {
                    press(true)
                    press(false)
                    true
                }
            },
        shape, held
    ) { Text(label, style = MaterialTheme.typography.titleSmall, maxLines = 1) }
}

/** A trigger is pulled all the way or not at all. */
@Composable
internal fun Trigger(label: String, modifier: Modifier, press: (Boolean) -> Unit) =
    PadButton(label, label, modifier, MaterialTheme.shapes.medium, press)

/** One finger slides over all directions. */
@Composable
internal fun DPad(modifier: Modifier, move: (Float, Float) -> Unit) {
    var held by remember { mutableStateOf(false) }
    Part(
        modifier
            .finger({ held = true; move(it.x, it.y) }, { held = false; move(0f, 0f) })
            .semantics { contentDescription = "Directional pad" },
        MaterialTheme.shapes.large, held
    ) {
        Box(Modifier.fillMaxSize()) {
            Text("▲", Modifier.align(Alignment.TopCenter))
            Text("▼", Modifier.align(Alignment.BottomCenter))
            Text("◀", Modifier.align(Alignment.CenterStart))
            Text("▶", Modifier.align(Alignment.CenterEnd))
        }
    }
}

/** The knob follows the finger; the edge of the circle is all the way. */
@Composable
internal fun Stick(description: String, u: Dp, modifier: Modifier, move: (Float, Float) -> Unit) {
    var knob by remember { mutableStateOf(Offset.Zero) }
    var held by remember { mutableStateOf(false) }
    Surface(
        modifier = modifier
            .finger(
                {
                    val length = it.getDistance()
                    knob = if (length > 1f) it / length else it
                    held = true
                    move(knob.x, knob.y)
                },
                { knob = Offset.Zero; held = false; move(0f, 0f) }
            )
            .semantics { contentDescription = description },
        shape = CircleShape,
        color = MaterialTheme.colorScheme.surfaceContainer,
        border = hairlineBorder()
    ) {
        Box(contentAlignment = Alignment.Center) {
            Part(Modifier.offset(u * (knob.x * 40f), u * (knob.y * 40f)).size(u * 60, u * 60), CircleShape, held) {
                Box(Modifier.size(1.dp))
            }
        }
    }
}
