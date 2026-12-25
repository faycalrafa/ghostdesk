package com.ghostdesk.android.ui.remote

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.platform.LocalSoftwareKeyboardController
import androidx.compose.ui.text.TextRange
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.input.TextFieldValue
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.remote.RemoteOutput
import com.ghostdesk.android.theme.hairlineBorder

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

private fun RemoteOutput.tap(code: String) {
    key(code, 0, true)
    key(code, 0, false)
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

@Composable
fun TypingPane(output: RemoteOutput) {
    var field by remember { mutableStateOf(fieldOf("")) }
    val focus = remember { FocusRequester() }
    val keyboard = LocalSoftwareKeyboardController.current
    LaunchedEffect(Unit) { focus.requestFocus() }

    Column(
        Modifier.fillMaxSize().padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp),
        horizontalAlignment = Alignment.CenterHorizontally
    ) {
        Surface(
            modifier = Modifier.weight(1f).fillMaxWidth().clickable(onClickLabel = "Show the keyboard") {
                focus.requestFocus()
                keyboard?.show()
            },
            shape = MaterialTheme.shapes.medium,
            color = MaterialTheme.colorScheme.surfaceContainer,
            border = hairlineBorder()
        ) {
            Box(contentAlignment = Alignment.Center) {
                Text("Tap to type", style = MaterialTheme.typography.titleMedium)
                BasicTextField(
                    value = field,
                    onValueChange = { next ->
                        val (backspaces, inserted) = typedChange(field.text, next.text)
                        output.typed(backspaces, inserted)
                        field = when {
                            !next.text.startsWith(TYPING_GUARD) -> fieldOf(next.text.replace(TYPING_GUARD, ""))
                            next.text.length > FIELD_MAX && next.composition == null -> fieldOf("")
                            else -> next
                        }
                    },
                    keyboardOptions = KeyboardOptions(capitalization = KeyboardCapitalization.None, autoCorrectEnabled = false),
                    modifier = Modifier.size(1.dp).alpha(0f).focusRequester(focus)
                )
            }
        }
        Text(
            "What you type goes to the other device.", style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant, textAlign = TextAlign.Center
        )
    }
}
