package com.ghostdesk.android.ui.av

import android.os.Build
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.av.AvShown
import com.ghostdesk.android.av.ConsentActivity
import com.ghostdesk.android.av.avCanPlayThere
import com.ghostdesk.android.av.avSentence
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.ui.ghost.GhostCanvas
import com.ghostdesk.android.ui.ghost.GhostMood

/**
 * "Sound & camera" for the device [id]. A phone cannot make virtual devices, so it can only play its own sound there;
 * what that device uses of this phone is listed with its "Stop".
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun AvScreen(id: String, onBack: () -> Unit) {
    val context = LocalContext.current
    val devices by NearbyHub.devices.collectAsState()
    val shown by NearbyHub.av.shown.collectAsState()
    val device = devices.find { it.id == id }
    val name = device?.let { nearbyPlain(it.name) }.orEmpty()
    // This phone's sound goes to one device at a time. While asking, the line carries the device's id.
    val out = shown.find { it.out }
    val mine = out?.takeIf { it.id == id || device != null && it.name == device.name }
    val waiting = mine?.id == id
    var waited by rememberSaveable(id) { mutableStateOf(false) }
    var failed by rememberSaveable(id) { mutableStateOf(false) }
    LaunchedEffect(mine?.id) {
        if (mine == null) failed = waited
        waited = waiting
        if (mine != null) failed = false
    }

    Scaffold(
        containerColor = MaterialTheme.colorScheme.surface,
        topBar = {
            TopAppBar(
                title = { Text("Sound & camera", Modifier.semantics { heading() }) },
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
            if (device == null && mine == null) Hint("This device is offline.")
            else if (avCanPlayThere(Build.VERSION.SDK_INT)) AvCard {
                when {
                    out != null && mine == null -> {
                        Text(avSentence(out))
                        Stop { NearbyHub.av.stop(out.id) }
                    }
                    else -> {
                        SwitchRow("Use as speaker", mine != null) { on ->
                            failed = false
                            if (on) context.startActivity(ConsentActivity.share(context, id))
                            else {
                                waited = false
                                mine?.let { NearbyHub.av.stop(it.id) }
                            }
                        }
                        Hint("Play this phone's sound there.")
                        if (waiting) Waiting(name)
                        else if (mine != null) Playing(mine)
                        else if (failed) Note("$name did not allow it, or it did not work.")
                    }
                }
            } else Hint("Playing this phone's sound there needs Android 10 or newer.")
            shown.filter { !it.out && device != null && it.name == device.name }.forEach { line ->
                AvCard {
                    Text(avSentence(line))
                    Stop { NearbyHub.av.stop(line.id) }
                }
            }
            Hint("A phone can lend its microphone and camera, but cannot use another device's.")
        }
    }
}

@Composable
private fun AvCard(content: @Composable ColumnScope.() -> Unit) {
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

@Composable
private fun Stop(onClick: () -> Unit) = OutlinedButton(onClick = onClick) { Text("Stop") }

@Composable
private fun SwitchRow(text: String, on: Boolean, change: (Boolean) -> Unit) {
    Row(
        Modifier.fillMaxWidth().heightIn(min = 48.dp).toggleable(on, role = Role.Switch, onValueChange = change),
        verticalAlignment = Alignment.CenterVertically
    ) {
        Text(text, Modifier.weight(1f), style = MaterialTheme.typography.titleMedium)
        Switch(checked = on, onCheckedChange = null)
    }
}

@Composable
private fun Waiting(name: String) {
    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(16.dp)) {
        GhostCanvas(GhostMood.LISTENING, Modifier.size(56.dp))
        Note("Allow it on $name.")
    }
}

/** Mute, volume and "Only there", while this phone's sound plays on the other device. */
@Composable
private fun Playing(line: AvShown) {
    var level by remember(line.id, line.volume) { mutableFloatStateOf(line.volume.toFloat()) }
    SwitchRow("Mute", line.muted) { NearbyHub.av.setMuted(line.id, it) }
    Slider(
        value = level, onValueChange = { level = it }, valueRange = 0f..100f,
        onValueChangeFinished = { NearbyHub.av.setVolume(line.id, level.toInt()) },
        modifier = Modifier.semantics { contentDescription = "Volume" }
    )
    SwitchRow("Only there", line.onlyThere, NearbyHub.av::setOnlyThere)
}
