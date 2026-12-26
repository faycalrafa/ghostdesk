package com.ghostdesk.android.ui.remote

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.isImeVisible
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Keyboard
import androidx.compose.material.icons.outlined.KeyboardHide
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalSoftwareKeyboardController
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextRange
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.input.TextFieldValue
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.remote.RemoteOutput
import com.ghostdesk.android.remote.RemoteWire
import com.ghostdesk.android.remote.StickyKeys
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState

/** Stays at the start of the field, so that a Backspace with nothing typed is seen too. */
internal const val TYPING_GUARD = "\u200B"

private const val FIELD_MAX = 500

/** What turns [before] into [after] at the end of a text: how many Backspaces, then what to insert. */
internal fun typedChange(before: String, after: String): Pair<Int, String> {
    val old = before.replace(TYPING_GUARD, "")
    val new = after.replace(TYPING_GUARD, "")
    if (old.isEmpty() && new.isEmpty()) return (if (TYPING_GUARD in before && TYPING_GUARD !in after) 1 else 0) to ""
    var same = 0
    while (same < old.length && same < new.length && old[same] == new[same]) same++
    if (same > 0 && old[same - 1].isHighSurrogate()) same--
    return old.codePointCount(same, old.length) to new.substring(same)
}

/**
 * The key for [inserted] when the modifiers [mods] ask for a shortcut, with its modifiers. Null when it is text: more than
 * one character, one without a key of its own, or nothing but Shift is held.
 */
internal fun shortcut(inserted: String, mods: Int): Pair<String, Int>? {
    if (mods and RemoteWire.SHIFT.inv() == 0) return null
    val char = inserted.singleOrNull() ?: return null
    return when (char) {
        in 'a'..'z' -> "Key${char.uppercaseChar()}" to mods
        in 'A'..'Z' -> "Key$char" to (mods or RemoteWire.SHIFT)
        in '0'..'9' -> "Digit$char" to mods
        '\n' -> "Enter" to mods
        ' ' -> "Space" to mods
        else -> null
    }
}

private fun RemoteOutput.tap(code: String, mods: Int = 0) {
    key(code, mods, true)
    key(code, mods, false)
}

private fun RemoteOutput.typed(backspaces: Int, inserted: String) {
    repeat(backspaces) { tap("Backspace") }
    var from = 0
    for ((at, char) in inserted.withIndex()) {
        if (char != '\n' && char != '\t') continue
        text(inserted.substring(from, at))
        tap(if (char == '\n') "Enter" else "Tab")
        from = at + 1
    }
    text(inserted.substring(from))
}

private fun fieldOf(text: String) = TextFieldValue(TYPING_GUARD + text, TextRange(text.length + 1))

/** Below this height the trackpad and the keys stand side by side. */
private val LOW = 300.dp

/** A trackpad, the keys that a phone's keyboard lacks, and the phone's keyboard below them. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun TypingPane(output: RemoteOutput, pointer: Boolean = true) {
    val sticky = remember(output) { StickyKeys() }
    val focus = remember { FocusRequester() }
    val keyboard = LocalSoftwareKeyboardController.current
    val shown = WindowInsets.isImeVisible
    val upright = LocalConfiguration.current.run { screenHeightDp > screenWidthDp }
    fun show() {
        focus.requestFocus()
        keyboard?.show()
    }
    // On its side the phone's keyboard would hide nearly everything, so it waits to be asked for.
    LaunchedEffect(Unit) { if (upright) show() }

    val toggle = @Composable {
        IconButton(onClick = { if (shown) keyboard?.hide() else show() }) {
            Icon(
                if (shown) Icons.Outlined.KeyboardHide else Icons.Outlined.Keyboard,
                if (shown) "Hide the keyboard" else "Show the keyboard", tint = MaterialTheme.colorScheme.onSurfaceVariant
            )
        }
    }
    // Kept here, because the parts are put together anew when the screen turns or the keyboard comes up.
    var mode by rememberSaveable { mutableStateOf(KeyMode.NORMAL) }
    val keys: @Composable (Modifier) -> Unit = { KeyRows(output, sticky, mode, { mode = it }, it) }
    BoxWithConstraints(Modifier.fillMaxSize().padding(horizontal = 8.dp, vertical = 6.dp)) {
        val tall = maxHeight >= 440.dp // room for the ghost
        TypingField(output, sticky, Modifier.focusRequester(focus))
        when {
            !pointer -> Column(Modifier.fillMaxSize(), horizontalAlignment = Alignment.CenterHorizontally) {
                Box(Modifier.weight(1f), contentAlignment = Alignment.Center) {
                    if (tall) GhostState(GhostMood.PEEK_KEYBOARD, "Type away", "What you type goes to the other device.")
                }
                toggle()
                keys(Modifier)
            }
            // Hardly more than the keys fits above the phone's keyboard.
            maxHeight < 150.dp -> Row(Modifier.align(Alignment.BottomCenter), verticalAlignment = Alignment.CenterVertically) {
                keys(Modifier.weight(1f))
                toggle()
            }
            maxHeight < LOW && maxWidth > maxHeight * 1.6f -> Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                Trackpad(output, Modifier.weight(1f).fillMaxHeight())
                Column(Modifier.weight(1f).fillMaxHeight(), verticalArrangement = Arrangement.spacedBy(8.dp, Alignment.Bottom)) {
                    ClickRow(output, trailing = toggle)
                    keys(Modifier)
                }
            }
            else -> Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                Trackpad(output, Modifier.weight(1f).fillMaxWidth())
                ClickRow(output, trailing = toggle)
                keys(Modifier)
            }
        }
    }
}

/** Takes what the phone's keyboard types. It is there only for that and cannot be seen. */
@Composable
private fun TypingField(output: RemoteOutput, sticky: StickyKeys, modifier: Modifier) {
    var field by remember { mutableStateOf(fieldOf("")) }
    BasicTextField(
        value = field,
        onValueChange = { next ->
            val (backspaces, inserted) = typedChange(field.text, next.text)
            val key = if (backspaces == 0) shortcut(inserted, sticky.mods) else null
            if (key != null) {
                output.tap(key.first, key.second)
                sticky.used()
            } else {
                output.typed(backspaces, inserted)
            }
            field = when {
                // The letter was never text, so the phone's keyboard must not take it for part of a word.
                key != null -> fieldOf("")
                !next.text.startsWith(TYPING_GUARD) -> fieldOf(next.text.replace(TYPING_GUARD, ""))
                next.text.length > FIELD_MAX && next.composition == null -> fieldOf("")
                else -> next
            }
        },
        keyboardOptions = KeyboardOptions(capitalization = KeyboardCapitalization.None, autoCorrectEnabled = false),
        modifier = modifier.size(1.dp).alpha(0f).semantics { contentDescription = "What you type goes to the other device" }
    )
}
