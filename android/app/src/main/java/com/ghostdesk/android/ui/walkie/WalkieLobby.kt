package com.ghostdesk.android.ui.walkie

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Lock
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.theme.tvFieldExit
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.ui.ghost.GhostCanvas
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.settings.SettingSwitchRow
import com.ghostdesk.android.walkie.WalkieFound
import com.ghostdesk.android.walkie.WalkieState

internal const val CHANNEL_NAME_MAX = 24

/** Outside a channel: those in reach, and the button that opens one. [note] says why the last thing did not work. */
@Composable
internal fun LobbyView(
    state: WalkieState, note: String, onJoin: (WalkieFound) -> Unit, onOpen: (String, Boolean) -> Unit,
    modifier: Modifier = Modifier
) {
    val colors = MaterialTheme.colorScheme
    var naming by rememberSaveable { mutableStateOf(false) }
    Column(modifier.fillMaxSize().padding(16.dp), horizontalAlignment = Alignment.CenterHorizontally) {
        if (note.isNotEmpty()) Said(note, colors.onSurface, Modifier.padding(bottom = 12.dp))
        when {
            state.found.isEmpty() -> Quiet(
                GhostMood.SEARCHING, "No channel in reach", "Open one and invite your devices, or wait until one appears here.", Modifier.weight(1f)
            )
            else -> LazyColumn(Modifier.weight(1f).widthIn(max = WIDEST), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                item {
                    Text(
                        "Channels in reach", Modifier.fillMaxWidth().padding(bottom = 2.dp).semantics { heading() },
                        color = colors.onSurfaceVariant, style = MaterialTheme.typography.labelLarge
                    )
                }
                items(state.found, key = { "${it.device}/${it.channel}" }) { found -> ChannelCard(found) { onJoin(found) } }
            }
        }
        BigButton("Open a channel", Modifier.widthIn(max = WIDEST).fillMaxWidth().padding(top = 12.dp)) { naming = true }
    }
    if (naming) NewChannelDialog(onDismiss = { naming = false }) { name, locked ->
        naming = false
        onOpen(name, locked)
    }
}

/** A ghost and two lines in the middle of what is free; scrolls where large type needs more. */
@Composable
internal fun Quiet(mood: GhostMood, title: String, text: String, modifier: Modifier = Modifier) {
    val colors = MaterialTheme.colorScheme
    Box(modifier.fillMaxWidth(), contentAlignment = Alignment.Center) {
        Column(
            Modifier.verticalScroll(rememberScrollState()).padding(horizontal = 12.dp).semantics(mergeDescendants = true) {},
            horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            GhostCanvas(mood, Modifier.padding(top = 24.dp, bottom = 16.dp).size(112.dp))
            Text(title, style = MaterialTheme.typography.titleLarge, textAlign = TextAlign.Center)
            Said(text, colors.onSurfaceVariant)
        }
    }
}

@Composable
private fun ChannelCard(found: WalkieFound, onJoin: () -> Unit) {
    val colors = MaterialTheme.colorScheme
    val name = nearbyPlain(found.name)
    Surface(
        Modifier.fillMaxWidth(), shape = MaterialTheme.shapes.medium, color = colors.surfaceContainer, contentColor = colors.onSurface,
        border = BorderStroke(1.dp, colors.outline)
    ) {
        Row(
            Modifier.heightIn(min = 72.dp).padding(start = 16.dp, end = 12.dp, top = 10.dp, bottom = 10.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Column(Modifier.weight(1f).padding(end = 12.dp)) {
                Row(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
                    if (found.locked) Icon(Icons.Outlined.Lock, contentDescription = "Locked", modifier = Modifier.size(20.dp))
                    Text(name, style = MaterialTheme.typography.titleMedium, maxLines = 2, overflow = TextOverflow.Ellipsis)
                }
                Text(
                    "${nearbyPlain(found.owner)} · ${found.count} in the channel", style = MaterialTheme.typography.bodySmall, color = colors.onSurfaceVariant,
                    maxLines = 2, overflow = TextOverflow.Ellipsis
                )
            }
            Button(
                onJoin, Modifier.tvFocus().heightIn(min = 48.dp).semantics { contentDescription = if (found.locked) "Ask to join $name" else "Join $name" },
                shape = MaterialTheme.shapes.small, colors = ButtonDefaults.buttonColors()
            ) { Text(if (found.locked) "Ask to join" else "Join") }
        }
    }
}

/** A dialog moves above the keyboard by itself. */
@Composable
internal fun NewChannelDialog(onDismiss: () -> Unit, onOpen: (String, Boolean) -> Unit) {
    val colors = MaterialTheme.colorScheme
    var name by rememberSaveable { mutableStateOf("") }
    var locked by rememberSaveable { mutableStateOf(false) }
    val field = remember { FocusRequester() }
    fun open() {
        if (name.isNotBlank()) onOpen(name.trim(), locked)
    }
    LaunchedEffect(Unit) { field.requestFocus() }
    AlertDialog(
        onDismissRequest = onDismiss,
        modifier = Modifier.border(1.dp, colors.outline, MaterialTheme.shapes.extraLarge),
        containerColor = colors.surfaceContainer, titleContentColor = colors.onSurface, textContentColor = colors.onSurfaceVariant, tonalElevation = 0.dp,
        shape = MaterialTheme.shapes.extraLarge,
        title = { Text("Open a channel", style = MaterialTheme.typography.titleLarge) },
        text = {
            Column(Modifier.verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(12.dp)) {
                Text("Everyone nearby can see its name.")
                OutlinedTextField(
                    name, { name = it.take(CHANNEL_NAME_MAX) }, Modifier.fillMaxWidth().focusRequester(field).tvFieldExit(),
                    label = { Text("Channel name") }, singleLine = true, shape = MaterialTheme.shapes.small,
                    keyboardOptions = KeyboardOptions(capitalization = KeyboardCapitalization.Sentences, imeAction = ImeAction.Done),
                    keyboardActions = KeyboardActions(onDone = { open() })
                )
                SettingSwitchRow("Ask me before someone joins", checked = locked) { locked = it }
            }
        },
        dismissButton = {
            TextButton(onDismiss, Modifier.tvFocus().heightIn(min = 48.dp), colors = ButtonDefaults.textButtonColors(contentColor = colors.onSurface)) {
                Text("Cancel")
            }
        },
        confirmButton = {
            Button(
                ::open, Modifier.tvFocus().heightIn(min = 48.dp), enabled = name.isNotBlank(), shape = MaterialTheme.shapes.small,
                colors = ButtonDefaults.buttonColors()
            ) { Text("Open") }
        }
    )
}
