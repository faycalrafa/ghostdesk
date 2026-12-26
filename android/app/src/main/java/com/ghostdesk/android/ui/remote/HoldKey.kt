package com.ghostdesk.android.ui.remote

import androidx.compose.animation.animateColorAsState
import androidx.compose.animation.core.snap
import androidx.compose.animation.core.tween
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.material3.LocalContentColor
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.onClick
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.semantics
import com.ghostdesk.android.theme.hairlineBorder

private const val FADE_MS = 160

/**
 * A key of the other device: [onHold] gets true when a finger goes down and false when it leaves, also when the key goes
 * off the screen meanwhile. A screen reader presses it shortly. It lights up at once and fades when let go. [modifier]
 * is what a finger can hit; [visual] may draw less.
 */
@Composable
internal fun HoldKey(
    description: String, onHold: (Boolean) -> Unit, modifier: Modifier, visual: Modifier = Modifier.fillMaxSize(), shape: Shape,
    color: Color = MaterialTheme.colorScheme.surfaceContainerHigh,
    pressed: Color = MaterialTheme.colorScheme.primary.copy(alpha = 0.28f),
    ink: Color = MaterialTheme.colorScheme.onSurface,
    border: BorderStroke? = hairlineBorder(),
    content: @Composable () -> Unit
) {
    var held by remember { mutableStateOf(false) }
    val hold by rememberUpdatedState(onHold)
    val fill by animateColorAsState(if (held) pressed else color, if (held) snap() else tween(FADE_MS), label = "key")
    Box(
        modifier
            .pointerInput(Unit) {
                detectTapGestures(onPress = {
                    held = true
                    hold(true)
                    try {
                        tryAwaitRelease()
                    } finally {
                        held = false
                        hold(false)
                    }
                })
            }
            .semantics(mergeDescendants = true) {
                role = Role.Button
                contentDescription = description
                onClick {
                    hold(true)
                    hold(false)
                    true
                }
            },
        contentAlignment = Alignment.Center
    ) {
        Surface(visual, shape = shape, color = fill, border = border) {
            Box(contentAlignment = Alignment.Center) {
                CompositionLocalProvider(LocalContentColor provides ink, content = content)
            }
        }
    }
}
