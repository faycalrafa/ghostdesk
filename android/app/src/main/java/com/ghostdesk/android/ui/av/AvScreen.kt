package com.ghostdesk.android.ui.av

import android.os.Build
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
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
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.VolumeUp
import androidx.compose.material.icons.outlined.Info
import androidx.compose.material.icons.outlined.Speaker
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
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
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.LineBreak
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.av.AvShown
import com.ghostdesk.android.av.ConsentActivity
import com.ghostdesk.android.av.avCanPlayThere
import com.ghostdesk.android.av.avSentence
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.appSwitchColors
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.theme.tvPadding
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState
import com.ghostdesk.android.ui.shell.PageBar

/**
 * "Sound & camera" for the device [id]. A phone cannot make virtual devices, so it can only play its own sound there;
 * what that device uses of this phone is listed with its "Stop".
 */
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

    val canPlay = avCanPlayThere(Build.VERSION.SDK_INT)
    val uses = shown.filter { !it.out && device != null && it.name == device.name }
    Scaffold(
        Modifier.tvPadding(), containerColor = MaterialTheme.colorScheme.background, topBar = { PageBar("Sound & camera", onBack) }
    ) { padding ->
        if (mine == null && uses.isEmpty() && (device == null || !canPlay)) {
            Box(Modifier.fillMaxSize().padding(padding), contentAlignment = Alignment.Center) {
                val space = Modifier.verticalScroll(rememberScrollState()).padding(24.dp)
                if (device == null) GhostState(GhostMood.SLEEP, "This device is offline", "Its sound and camera are here as soon as it is back.", space)
                else GhostState(GhostMood.CALM, "Not on this phone", "Playing this phone's sound there needs Android 10 or newer.", space)
            }
            return@Scaffold
        }
        Column(
            Modifier.fillMaxSize().padding(padding).verticalScroll(rememberScrollState()).padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            if (out != null && mine == null) AvCard {
                Text(avSentence(out), style = MaterialTheme.typography.titleMedium)
                Stop { NearbyHub.av.stop(out.id) }
            } else if (canPlay) AvCard {
                Speaker(name, mine != null, waiting, failed) { on ->
                    failed = false
                    if (on) context.startActivity(ConsentActivity.share(context, id))
                    else {
                        waited = false
                        mine?.let { NearbyHub.av.stop(it.id) }
                    }
                }
                if (mine != null && !waiting) Playing(mine)
            }
            for (line in uses) AvCard {
                Text(avSentence(line), style = MaterialTheme.typography.titleMedium)
                Stop { NearbyHub.av.stop(line.id) }
            }
            Row(Modifier.padding(horizontal = 4.dp), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                Icon(Icons.Outlined.Info, contentDescription = null, tint = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.size(20.dp))
                Hint("A phone can lend its microphone and camera, but cannot use another device's.")
            }
        }
    }
}

/** The one large button of the page, and below it what becomes of it. */
@Composable
internal fun Speaker(name: String, on: Boolean, waiting: Boolean, failed: Boolean, onChange: (Boolean) -> Unit) {
    val colors = MaterialTheme.colorScheme
    val title = "Play this phone's sound on $name"
    Column(
        Modifier.fillMaxWidth().padding(vertical = 12.dp), horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.spacedBy(16.dp)
    ) {
        Box(
            Modifier.size(120.dp).tvFocus(CircleShape).clip(CircleShape).background(if (on) colors.primary else colors.primaryContainer)
                .border(1.dp, colors.outline, CircleShape).toggleable(on, role = Role.Switch, onValueChange = onChange)
                .semantics { contentDescription = title },
            contentAlignment = Alignment.Center
        ) {
            Icon(
                if (on) Icons.AutoMirrored.Outlined.VolumeUp else Icons.Outlined.Speaker, contentDescription = null,
                tint = if (on) colors.onPrimary else colors.onSurface, modifier = Modifier.size(48.dp)
            )
        }
        Text(title, Modifier.clearAndSetSemantics {}, style = MaterialTheme.typography.titleMedium.copy(lineBreak = LineBreak.Heading),
            color = colors.onSurface, textAlign = TextAlign.Center)
        val (words, color) = when {
            waiting -> "Allow it on $name." to LocalAppTokens.current.warning
            on -> "Playing. Tap to stop." to LocalAppTokens.current.success
            failed -> "$name did not allow it, or it did not work." to LocalAppTokens.current.danger
            else -> "Tap to start" to colors.onSurfaceVariant
        }
        Text(
            words, Modifier.semantics { liveRegion = LiveRegionMode.Polite }, style = MaterialTheme.typography.bodyMedium, color = color,
            textAlign = TextAlign.Center
        )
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

@Composable
private fun Stop(onClick: () -> Unit) = OutlinedButton(
    onClick, Modifier.tvFocus().heightIn(min = 48.dp), shape = MaterialTheme.shapes.small, border = hairlineBorder(),
    colors = ButtonDefaults.outlinedButtonColors(contentColor = MaterialTheme.colorScheme.onSurface)
) { Text("Stop") }

@Composable
private fun SwitchRow(text: String, on: Boolean, change: (Boolean) -> Unit) {
    Row(
        Modifier.fillMaxWidth().tvFocus().heightIn(min = 48.dp).toggleable(on, role = Role.Switch, onValueChange = change),
        verticalAlignment = Alignment.CenterVertically
    ) {
        Text(text, Modifier.weight(1f), style = MaterialTheme.typography.titleMedium)
        Switch(checked = on, onCheckedChange = null, colors = appSwitchColors())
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
