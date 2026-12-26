package com.ghostdesk.android.ui.cast

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material.icons.filled.Close
import androidx.compose.material.icons.filled.Forward10
import androidx.compose.material.icons.filled.Pause
import androidx.compose.material.icons.filled.PlayArrow
import androidx.compose.material.icons.filled.Replay10
import androidx.compose.material3.Button
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.cast.CAST_RECEIVERS
import com.ghostdesk.android.cast.CastPhase
import com.ghostdesk.android.cast.CastState
import com.ghostdesk.android.cast.CastWhat
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.nearby.sharedName
import com.ghostdesk.android.theme.hairlineBorder

/** Casting from this phone: what and where, then the controls. [id] is the device switched on at first. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun CastScreen(id: String, onBack: () -> Unit) {
    val state by NearbyHub.cast.state.collectAsState()
    Scaffold(
        containerColor = MaterialTheme.colorScheme.surface,
        topBar = {
            TopAppBar(
                title = { Text("Cast", Modifier.semantics { heading() }) },
                navigationIcon = {
                    IconButton(onClick = onBack) { Icon(Icons.AutoMirrored.Outlined.ArrowBack, "Back") }
                },
                colors = TopAppBarDefaults.topAppBarColors(containerColor = MaterialTheme.colorScheme.surface)
            )
        }
    ) { padding ->
        Column(
            Modifier.fillMaxSize().padding(padding).verticalScroll(rememberScrollState()).padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            if (state.active) Casting(state)
            else {
                if (state.error.isNotEmpty()) Note(state.error)
                state.receivers.filter { it.error.isNotEmpty() }.forEach { Note(it.error) }
                Choose(id)
            }
        }
    }
}

@Composable
private fun Choose(id: String) {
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

    OutlinedButton(onClick = { runCatching { picker.launch(arrayOf("video/*", "audio/*", "image/*")) } }) { Text("Choose a file") }
    if (uri.isNotEmpty()) Text(nearbyPlain(name))
    OutlinedTextField(
        link, { link = it; uri = "" }, Modifier.fillMaxWidth(), label = { Text("Link to a video, sound or picture") },
        singleLine = true
    )
    if (targets.isEmpty()) Hint("None of your devices or friends is nearby.")
    for (device in targets) {
        val checked = device.id in on
        Row(
            Modifier.fillMaxWidth().heightIn(min = 48.dp).toggleable(checked, role = Role.Switch) { next ->
                problem = null
                when {
                    !next -> on = on - device.id
                    on.size < CAST_RECEIVERS -> on = on + device.id
                    else -> problem = "Five devices at most."
                }
            },
            verticalAlignment = Alignment.CenterVertically
        ) {
            Text(nearbyPlain(device.name), Modifier.weight(1f), style = MaterialTheme.typography.titleMedium)
            Switch(checked = checked, onCheckedChange = null)
        }
    }
    problem?.let { Note(it) }
    val chosen = targets.filter { it.id in on }
    Button(
        enabled = chosen.isNotEmpty() && (uri.isNotEmpty() || link.isNotBlank()),
        onClick = {
            val what = if (uri.isNotEmpty()) CastWhat.Content(android.net.Uri.parse(uri), name)
            else CastWhat.Address(link.trim())
            problem = NearbyHub.cast.start(chosen, what)
        }
    ) { Text("Cast") }
}

@Composable
private fun Casting(state: CastState) {
    var dragged by remember { mutableStateOf<Float?>(null) }
    CastCard {
        if (state.phase == CastPhase.OPENING) {
            Note("Opening…")
            if (state.total > 0 && state.copied < state.total) {
                Hint("Copying the file first")
                LinearProgressIndicator({ state.copied.toFloat() / state.total }, Modifier.fillMaxWidth())
            }
        } else {
            Text(nearbyPlain(state.title), style = MaterialTheme.typography.titleMedium)
            if (state.kind != "image") {
                if (!state.live && state.dur > 0) {
                    Slider(
                        value = dragged ?: state.pos.coerceIn(0, state.dur).toFloat(),
                        onValueChange = { dragged = it },
                        onValueChangeFinished = {
                            dragged?.let { NearbyHub.cast.command("seek", it.toLong()) }
                            dragged = null
                        },
                        valueRange = 0f..state.dur.toFloat()
                    )
                }
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                    if (!state.live) IconButton({ NearbyHub.cast.command("seek", maxOf(0, state.pos - 10_000)) }) {
                        Icon(Icons.Filled.Replay10, "Back 10 seconds")
                    }
                    IconButton({ NearbyHub.cast.command(if (state.playing) "pause" else "play") }) {
                        if (state.playing) Icon(Icons.Filled.Pause, "Pause") else Icon(Icons.Filled.PlayArrow, "Play")
                    }
                    if (!state.live) {
                        IconButton({ NearbyHub.cast.command("seek", state.pos + 10_000) }) {
                            Icon(Icons.Filled.Forward10, "Forward 10 seconds")
                        }
                        Text(if (state.dur > 0) "${castTime(state.pos)} / ${castTime(state.dur)}" else castTime(state.pos))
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
                    Hint(receiver.state)
                    if (receiver.error.isNotEmpty()) Note(receiver.error)
                }
                if (receiver.state != "closed") IconButton({ NearbyHub.cast.drop(receiver.id) }) {
                    Icon(Icons.Filled.Close, "Stop casting to ${nearbyPlain(receiver.name)}")
                }
            }
        }
    }
    Button(onClick = { NearbyHub.cast.stop() }) { Text("Stop") }
}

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
private fun Note(text: String) = Text(text, Modifier.semantics { liveRegion = LiveRegionMode.Polite })
