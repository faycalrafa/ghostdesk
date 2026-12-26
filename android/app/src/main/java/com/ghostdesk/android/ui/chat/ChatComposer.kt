package com.ghostdesk.android.ui.chat

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.Send
import androidx.compose.material.icons.outlined.Add
import androidx.compose.material.icons.outlined.Close
import androidx.compose.material.icons.outlined.Mic
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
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
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.chat.ChatMessage
import com.ghostdesk.android.chat.VoiceState
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.tvFieldExit
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.tv.LocalTv

private const val SLIDE_DP = 96
private const val HELD_MS = 500L

/** What the composer asks of the screen. */
internal class ComposerActions(
    val text: (String) -> Unit = {}, val send: () -> Unit = {}, val attach: () -> Unit = {}, val quoteEnd: () -> Unit = {},
    val record: () -> Unit = {}, val finish: (Boolean) -> Unit = {}
)

/**
 * One field with a hairline: attach inside at its start, at its end the microphone or, with text, send. While a voice
 * message is recorded the content is replaced by it. [full]: the other app knows photos, files and voice.
 */
@Composable
internal fun ChatComposer(
    draft: String, name: String, quote: ChatMessage?, enabled: Boolean, full: Boolean, recording: VoiceState?, actions: ComposerActions
) {
    val colors = MaterialTheme.colorScheme
    val media = full && !LocalTv.current // a TV has neither the pickers nor a microphone
    val sends = draft.isNotBlank() || !media
    Column(Modifier.fillMaxWidth().padding(start = 12.dp, end = 12.dp, bottom = 8.dp)) {
        if (quote != null && recording == null) Row(verticalAlignment = Alignment.CenterVertically) {
            Quote(quote, name, Modifier.weight(1f).padding(start = 4.dp))
            IconButton(actions.quoteEnd, Modifier.tvFocus()) { Icon(Icons.Outlined.Close, contentDescription = "Close") }
        }
        Surface(shape = RoundedCornerShape(24.dp), color = colors.surfaceContainer, border = BorderStroke(1.dp, colors.outline)) {
            Row(Modifier.heightIn(min = 52.dp).padding(2.dp), verticalAlignment = Alignment.Bottom) {
                if (recording != null) Row(
                    Modifier.weight(1f).heightIn(min = 48.dp).padding(start = 16.dp), verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(10.dp)
                ) {
                    Box(Modifier.size(10.dp).background(LocalAppTokens.current.danger, CircleShape))
                    Text(lengthText(recording.ms), style = MaterialTheme.typography.bodyMedium)
                    Text(
                        "Slide to cancel", style = MaterialTheme.typography.bodySmall, color = colors.onSurfaceVariant,
                        modifier = Modifier.weight(1f).tvFocus()
                            .clickable(onClickLabel = "Throw away", role = Role.Button) { actions.finish(false) }.padding(vertical = 14.dp)
                    )
                } else {
                    if (media) IconButton(actions.attach, Modifier.tvFocus(), enabled = enabled) {
                        Icon(Icons.Outlined.Add, contentDescription = "Attach")
                    }
                    BasicTextField(
                        draft, actions.text, Modifier.weight(1f).heightIn(min = 48.dp).tvFieldExit().tvFocus()
                            .semantics { contentDescription = "Message" },
                        enabled = enabled, maxLines = 5, textStyle = MaterialTheme.typography.bodyLarge.copy(color = colors.onSurface),
                        cursorBrush = SolidColor(colors.primary),
                        keyboardOptions = KeyboardOptions(capitalization = KeyboardCapitalization.Sentences)
                    ) { field ->
                        Box(Modifier.padding(start = if (media) 4.dp else 16.dp, end = 8.dp, top = 12.dp, bottom = 12.dp)) {
                            if (draft.isEmpty()) Text("Message", style = MaterialTheme.typography.bodyLarge, color = colors.onSurfaceVariant)
                            field()
                        }
                    }
                }
                EndButton(sends, enabled, recording != null, actions)
            }
        }
    }
}

/**
 * Send or the microphone. Holding the microphone records until it is let go, sliding left throws away; a tap records
 * until a second one, which a screen reader needs.
 */
@Composable
private fun EndButton(sends: Boolean, enabled: Boolean, recording: Boolean, actions: ComposerActions) {
    val colors = MaterialTheme.colorScheme
    val haptic = LocalHapticFeedback.current
    val now by rememberUpdatedState(actions)
    val records by rememberUpdatedState(recording)
    val microphone by rememberUpdatedState(!sends && enabled)
    var held by remember { mutableStateOf(false) }
    val mic = !recording && !sends || held
    val usable = recording || enabled
    Box(
        Modifier.size(48.dp).tvFocus(CircleShape)
            .clickable(enabled = usable, role = Role.Button) {
                if (records) now.finish(true) else if (!microphone) now.send() else now.record()
            }
            .pointerInput(Unit) {
                awaitEachGesture {
                    val down = awaitFirstDown()
                    if (records || !microphone) return@awaitEachGesture // a tap, which the click above takes
                    down.consume()
                    held = true
                    haptic.performHapticFeedback(HapticFeedbackType.LongPress)
                    now.record()
                    var at = down.uptimeMillis
                    var thrown = false
                    while (true) {
                        val change = awaitPointerEvent().changes.firstOrNull { it.id == down.id } ?: break
                        at = change.uptimeMillis
                        change.consume()
                        if (!thrown && down.position.x - change.position.x > SLIDE_DP.dp.toPx()) {
                            thrown = true
                            now.finish(false)
                        }
                        if (!change.pressed) break
                    }
                    held = false
                    if (!thrown && at - down.uptimeMillis >= HELD_MS) now.finish(true)
                }
            }
            .semantics { contentDescription = if (mic) "Record a voice message" else "Send" }
            .alpha(if (usable) 1f else 0.4f),
        contentAlignment = Alignment.Center
    ) {
        Box(
            Modifier.size(40.dp).background(if (mic && !held) androidx.compose.ui.graphics.Color.Transparent else colors.primary, CircleShape),
            contentAlignment = Alignment.Center
        ) {
            Icon(
                if (mic) Icons.Outlined.Mic else Icons.AutoMirrored.Outlined.Send, contentDescription = null, Modifier.size(20.dp),
                tint = if (mic && !held) colors.onSurfaceVariant else colors.onPrimary
            )
        }
    }
}
