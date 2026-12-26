package com.ghostdesk.android.theme

import androidx.compose.foundation.border
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusDirection
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.key
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.tv.LocalTv

/** On a TV an edge in the action colour while the remote is on the element; nothing elsewhere. */
@Composable
fun Modifier.tvFocus(shape: Shape = MaterialTheme.shapes.small): Modifier {
    if (!LocalTv.current) return this
    var focused by remember { mutableStateOf(false) }
    val edge = if (focused) border(3.dp, MaterialTheme.colorScheme.primary, shape) else this
    return edge.onFocusChanged { focused = it.hasFocus }
}

/** The 5 % of a TV picture that may lie beyond the screen. */
@Composable
fun Modifier.tvPadding(): Modifier {
    if (!LocalTv.current) return this
    val screen = LocalConfiguration.current
    return padding(horizontal = (screen.screenWidthDp * 0.05f).dp, vertical = (screen.screenHeightDp * 0.05f).dp)
}

/** A text field must not keep the remote: up and down leave it. */
@Composable
fun Modifier.tvFieldExit(): Modifier {
    if (!LocalTv.current) return this
    val focus = LocalFocusManager.current
    return onPreviewKeyEvent { event ->
        val direction = when (event.key) {
            Key.DirectionUp -> FocusDirection.Up
            Key.DirectionDown -> FocusDirection.Down
            else -> return@onPreviewKeyEvent false
        }
        if (event.type == KeyEventType.KeyDown) focus.moveFocus(direction)
        true
    }
}
