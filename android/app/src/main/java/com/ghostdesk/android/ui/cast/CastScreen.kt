package com.ghostdesk.android.ui.cast

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.CheckCircle
import androidx.compose.material.icons.filled.Close
import androidx.compose.material.icons.filled.Forward10
import androidx.compose.material.icons.filled.Pause
import androidx.compose.material.icons.filled.PlayArrow
import androidx.compose.material.icons.filled.Replay10
import androidx.compose.material.icons.outlined.Check
import androidx.compose.material.icons.outlined.Link
import androidx.compose.material.icons.outlined.PermMedia
import androidx.compose.material3.Button
import androidx.compose.material3.FilledIconButton
import androidx.compose.material3.FilterChip
import androidx.compose.material3.FilterChipDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.cast.CAST_RECEIVERS
import com.ghostdesk.android.cast.CastPhase
import com.ghostdesk.android.cast.CastState
import com.ghostdesk.android.cast.CastWhat
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.nearby.sharedName
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.theme.tvFieldExit
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.theme.tvPadding
import com.ghostdesk.android.ui.hub.deviceIcon
import com.ghostdesk.android.ui.shell.IconTile
import com.ghostdesk.android.ui.shell.PageBar
import com.ghostdesk.android.ui.shell.PageRow
import com.ghostdesk.android.ui.shell.RowLine

/** Casting from this phone: what and where, then the controls. [id] is the device switched on at first. */
@Composable
fun CastScreen(id: String, onBack: () -> Unit) {
    val state by NearbyHub.cast.state.collectAsState()
    Scaffold(
        Modifier.tvPadding(), containerColor = MaterialTheme.colorScheme.background, topBar = { PageBar("Cast", onBack) }
    ) { padding ->
        val space = Modifier.fillMaxSize().padding(padding).consumeWindowInsets(padding).imePadding()
        if (state.active) Column(space.verticalScroll(rememberScrollState()).padding(16.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            Casting(state)
        } else Choose(id, listOf(state.error).filter { it.isNotEmpty() } + state.receivers.map { it.error }.filter { it.isNotEmpty() }, space)
    }
}

@Composable
private fun Choose(id: String, errors: List<String>, modifier: Modifier) {
    val context = LocalContext.current
    val devices by NearbyHub.devices.collectAsState()
    val paired by NearbyHub.pairedDevices.collectAsState()
    val friends by NearbyHub.friends.collectAsState()
    val targets = devices.filter { d -> !d.removed && !d.mismatch && (paired.any { it.id == d.id } || friends.any { it.id == d.id }) }
    var on by rememberSaveable(id) { mutableStateOf(listOf(id).filter { it.isNotEmpty() }) }
    var uri by rememberSaveable { mutableStateOf("") }
    var name by rememberSaveable { mutableStateOf("") }
    var link by rememberSaveable { mutableStateOf("") }
    var problem by remember { mutableStateOf<String?>(null) }
    val picker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { picked ->
        if (picked != null) {
            uri = picked.toString()
            name = sharedName(context, picked)
            link = ""
        }
    }
    CastChoice(
        file = if (uri.isEmpty()) "" else nearbyPlain(name), link = link, targets = targets.map { Triple(it.id, nearbyPlain(it.name), it.type) }, on = on,
        problems = errors + listOfNotNull(problem),
        onFile = { runCatching { picker.launch(arrayOf("video/*", "audio/*", "image/*")) }.onFailure { problem = "No app can choose a file." } },
        onLink = { link = it; uri = "" },
        onTarget = { target ->
            problem = null
            when {
                target in on -> on = on - target
                on.count { id -> targets.any { it.id == id } } < CAST_RECEIVERS -> on = on + target
                else -> problem = "Five devices at most."
            }
        },
        onCast = {
            val what = if (uri.isNotEmpty()) CastWhat.Content(android.net.Uri.parse(uri), name)
            else CastWhat.Address(link.trim())
            problem = NearbyHub.cast.start(targets.filter { it.id in on }, what)
        },
        modifier
    )
}

/** What to cast and where to. The button stays below, above the phone's keyboard. [targets] are id, name and type. */
@Composable
internal fun CastChoice(
    file: String, link: String, targets: List<Triple<String, String, String>>, on: List<String>, problems: List<String>, onFile: () -> Unit,
    onLink: (String) -> Unit, onTarget: (String) -> Unit, onCast: () -> Unit, modifier: Modifier = Modifier
) {
    var pasting by rememberSaveable { mutableStateOf(false) }
    val chosen: @Composable () -> Unit = { Icon(Icons.Filled.CheckCircle, "Chosen", tint = LocalAppTokens.current.success) }
    Column(modifier) {
        Column(
            Modifier.weight(1f).verticalScroll(rememberScrollState()).padding(16.dp), verticalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            for (text in problems) Note(text)
            PageRow(Icons.Outlined.PermMedia, "Choose a file", { pasting = false; onFile() }, trailing = if (file.isEmpty()) null else chosen) {
                RowLine(file.ifEmpty { "A video, sound or picture of this phone" })
            }
            if (!pasting && link.isEmpty()) PageRow(Icons.Outlined.Link, "Paste a link", { pasting = true }, trailing = null) {
                RowLine("To a video, sound or picture")
            } else CastCard {
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(14.dp)) {
                    IconTile(Icons.Outlined.Link)
                    Text("Paste a link", Modifier.weight(1f), style = MaterialTheme.typography.titleMedium)
                    if (link.isNotBlank()) chosen()
                }
                val field = remember { FocusRequester() }
                LaunchedEffect(pasting) { if (pasting) field.requestFocus() }
                OutlinedTextField(
                    link, onLink, Modifier.fillMaxWidth().focusRequester(field).tvFieldExit(), label = { Text("Link") }, singleLine = true,
                    shape = MaterialTheme.shapes.small, keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri)
                )
            }
            Text(
                "Cast to", Modifier.padding(start = 4.dp, top = 8.dp).semantics { heading() }, style = MaterialTheme.typography.labelMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
            if (targets.isEmpty()) Hint("None of your devices or friends is nearby.")
            FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                for ((id, name, type) in targets) FilterChip(
                    id in on, { onTarget(id) }, { Text(name, style = MaterialTheme.typography.labelLarge) }, Modifier.tvFocus().heightIn(min = 48.dp),
                    leadingIcon = {
                        Icon(if (id in on) Icons.Outlined.Check else deviceIcon(type), contentDescription = null, modifier = Modifier.size(18.dp))
                    },
                    shape = MaterialTheme.shapes.small,
                    colors = FilterChipDefaults.filterChipColors(labelColor = MaterialTheme.colorScheme.onSurface)
                )
            }
        }
        Button(
            onCast, Modifier.fillMaxWidth().padding(16.dp).tvFocus().heightIn(min = 52.dp), shape = MaterialTheme.shapes.medium,
            enabled = targets.any { it.first in on } && (file.isNotEmpty() || link.isNotBlank())
        ) { Text("Cast", style = MaterialTheme.typography.titleMedium) }
    }
}

@Composable
internal fun Casting(state: CastState) {
    var dragged by remember { mutableStateOf<Float?>(null) }
    CastCard {
        if (state.phase == CastPhase.OPENING) {
            Text("Opening…", Modifier.semantics { liveRegion = LiveRegionMode.Polite }, style = MaterialTheme.typography.titleMedium)
            if (state.total > 0 && state.copied < state.total) {
                Hint("Copying the file first")
                LinearProgressIndicator({ state.copied.toFloat() / state.total }, Modifier.fillMaxWidth())
            }
        } else {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(14.dp)) {
                IconTile(Icons.Outlined.PermMedia)
                Text(nearbyPlain(state.title), Modifier.weight(1f), style = MaterialTheme.typography.titleMedium, maxLines = 2, overflow = TextOverflow.Ellipsis)
            }
            if (state.kind != "image") {
                if (!state.live) {
                    val at = dragged ?: state.pos.coerceIn(0, maxOf(0, state.dur)).toFloat()
                    if (state.dur > 0) Slider(
                        value = at,
                        onValueChange = { dragged = it },
                        onValueChangeFinished = {
                            dragged?.let { NearbyHub.cast.command("seek", it.toLong()) }
                            dragged = null
                        },
                        valueRange = 0f..state.dur.toFloat(), modifier = Modifier.semantics { contentDescription = "Position" }
                    )
                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
                        Hint(castTime(if (state.dur > 0) at.toLong() else state.pos))
                        if (state.dur > 0) Hint(castTime(state.dur))
                    }
                }
                Row(
                    Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(20.dp, Alignment.CenterHorizontally)
                ) {
                    if (!state.live) PlayerKey(Icons.Filled.Replay10, "Back 10 seconds") {
                        NearbyHub.cast.command("seek", maxOf(0, state.pos - 10_000))
                    }
                    FilledIconButton(
                        { NearbyHub.cast.command(if (state.playing) "pause" else "play") }, Modifier.size(64.dp).tvFocus(CircleShape), shape = CircleShape
                    ) {
                        if (state.playing) Icon(Icons.Filled.Pause, "Pause", Modifier.size(32.dp))
                        else Icon(Icons.Filled.PlayArrow, "Play", Modifier.size(32.dp))
                    }
                    if (!state.live) PlayerKey(Icons.Filled.Forward10, "Forward 10 seconds") {
                        NearbyHub.cast.command("seek", state.pos + 10_000)
                    }
                }
            }
        }
    }
    for (receiver in state.receivers) {
        CastCard {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text(nearbyPlain(receiver.name), style = MaterialTheme.typography.titleSmall)
                    Hint(receiver.state.replaceFirstChar(Char::uppercase))
                    if (receiver.error.isNotEmpty()) Note(receiver.error)
                }
                if (receiver.state != "closed") IconButton({ NearbyHub.cast.drop(receiver.id) }) {
                    Icon(Icons.Filled.Close, "Stop casting to ${nearbyPlain(receiver.name)}")
                }
            }
        }
    }
    Button({ NearbyHub.cast.stop() }, Modifier.fillMaxWidth().tvFocus().heightIn(min = 52.dp), shape = MaterialTheme.shapes.medium) {
        Text("Stop", style = MaterialTheme.typography.titleMedium)
    }
}

@Composable
private fun PlayerKey(icon: ImageVector, words: String, onClick: () -> Unit) =
    IconButton(onClick, Modifier.size(56.dp).tvFocus(CircleShape)) { Icon(icon, words, Modifier.size(28.dp)) }

@Composable
private fun CastCard(content: @Composable ColumnScope.() -> Unit) {
    Surface(
        Modifier.fillMaxWidth(), shape = MaterialTheme.shapes.medium,
        color = MaterialTheme.colorScheme.surfaceContainer, border = hairlineBorder()
    ) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp), content = content)
    }
}

@Composable
private fun Hint(text: String) =
    Text(text, style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)

/** Said once when it appears. */
@Composable
private fun Note(text: String) =
    Text(text, Modifier.semantics { liveRegion = LiveRegionMode.Polite }, color = LocalAppTokens.current.warning)
