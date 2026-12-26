package com.ghostdesk.android.ui.chat

import android.Manifest
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Close
import androidx.compose.material.icons.outlined.Mic
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalWindowInfo
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.disabled
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.onClick
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LifecycleEventEffect
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.ui.walkie.TalkHold
import com.ghostdesk.android.ui.walkie.TalkKeyState
import com.ghostdesk.android.ui.walkie.talkKeyState
import com.ghostdesk.android.walkie.WalkieMic
import com.ghostdesk.android.walkie.WalkieState

/** What stands in the strip once the other side ended the talk. */
internal fun endedText(note: String, name: String): String = when (note) {
    "declined", "permission" -> "The request was not allowed."
    "off" -> "$name has live talk off"
    else -> "Ended"
}

/** A live talk with [contact] above the composer, and what became of it when the other side ended it. */
@Composable
internal fun TalkStrip(contact: String, name: String, online: Boolean) {
    val walkie = NearbyHub.walkie
    val state by walkie.state.collectAsState()
    val channel = state.channel?.takeIf { it.direct == contact }
    var ran by remember(contact) { mutableStateOf("") }
    var mine by remember(contact) { mutableStateOf("") } // the talk that was ended here
    if (channel != null && ran != channel.id) ran = channel.id
    if (channel == null) {
        if (ran.isNotEmpty() && ran != mine) TalkStripView(endedText(state.note, name), onClose = { ran = "" })
        return
    }
    LiveStrip(state, name, online) {
        mine = channel.id
        NearbyHub.inChat { walkie.leave() }
    }
}

@Composable
private fun LiveStrip(state: WalkieState, name: String, online: Boolean, onEnd: () -> Unit) {
    val walkie = NearbyHub.walkie
    val channel = state.channel ?: return
    var asked by remember { mutableStateOf(false) }
    val permission = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { asked = true }
    var problem by remember { mutableStateOf("") }
    val hold = remember { TalkHold { on -> if (on) problem = walkie.talk(true).orEmpty() else walkie.talk(false) } }
    fun press(source: String) {
        if (walkie.mic() == WalkieMic.ASK && !asked) permission.launch(Manifest.permission.RECORD_AUDIO) else hold.press(source)
    }
    // The talk ends with everything that could hide that it goes on.
    LifecycleEventEffect(Lifecycle.Event.ON_PAUSE) { hold.releaseAll() }
    val focused = LocalWindowInfo.current.isWindowFocused
    LaunchedEffect(focused) { if (!focused) hold.releaseAll() }
    DisposableEffect(Unit) { onDispose { hold.releaseAll() } }

    val key = talkKeyState(state, hold.held)
    val asking = channel.joining || channel.owner && channel.members.size < 2
    val words = when {
        !online -> "Offline"
        asking -> "Asking $name…"
        key == TalkKeyState.AIR -> "$name can hear you"
        key == TalkKeyState.RECEIVING || key == TalkKeyState.BUSY -> "$name is talking"
        else -> problem.ifEmpty { "Talk live" }
    }
    val sound = !asking && (key == TalkKeyState.AIR || key == TalkKeyState.RECEIVING || key == TalkKeyState.BUSY)
    TalkStripView(
        words, onAir = online && key == TalkKeyState.AIR, level = if (sound) channel.level else 0, onClose = onEnd,
        hold = HoldButton(
            online && !asking, hold.held, { press("pointer") }, { hold.release("pointer") },
            { if (hold.has("click")) hold.release("click") else press("click") }
        )
    )
}

internal class HoldButton(val enabled: Boolean, val held: Boolean, val down: () -> Unit, val up: () -> Unit, val toggle: () -> Unit)

/** State words, level, hold button and close, over the whole width with one divider at its top. */
@Composable
internal fun TalkStripView(words: String, onAir: Boolean = false, level: Int = 0, hold: HoldButton? = null, onClose: () -> Unit) {
    val colors = MaterialTheme.colorScheme
    Surface(color = colors.surface) {
        Column {
            HorizontalDivider(color = LocalAppTokens.current.panelDivider)
            Row(
                Modifier.fillMaxWidth().padding(start = 16.dp, end = 4.dp, top = 8.dp, bottom = 8.dp),
                verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    Text(
                        words, Modifier.semantics { liveRegion = LiveRegionMode.Polite }, style = MaterialTheme.typography.bodyMedium,
                        color = if (onAir) LocalAppTokens.current.warning else colors.onSurface
                    )
                    if (hold != null) LinearProgressIndicator(
                        { level.coerceIn(0, 100) / 100f }, Modifier.fillMaxWidth(), color = colors.onSurface,
                        trackColor = colors.primaryContainer, gapSize = 0.dp, drawStopIndicator = {}
                    )
                }
                if (hold != null) HoldKey(hold)
                IconButton(onClose, Modifier.tvFocus()) { Icon(Icons.Outlined.Close, contentDescription = "End") }
            }
        }
    }
}

/** Down while the finger is. A screen reader cannot hold, so its click starts the talk and the next one ends it. */
@Composable
private fun HoldKey(hold: HoldButton) {
    val colors = MaterialTheme.colorScheme
    val now by rememberUpdatedState(hold)
    Surface(
        Modifier.heightIn(min = 48.dp).tvFocus().pointerInput(hold.enabled) {
            if (!hold.enabled) return@pointerInput
            detectTapGestures(onPress = {
                now.down()
                try {
                    tryAwaitRelease()
                } finally {
                    now.up()
                }
            })
        }.semantics(mergeDescendants = true) {
            role = Role.Button
            if (!hold.enabled) disabled()
            onClick { if (now.enabled) now.toggle(); true }
        },
        shape = MaterialTheme.shapes.small, color = if (hold.held) colors.primaryContainer else colors.surfaceContainer,
        contentColor = if (hold.enabled) colors.onSurface else colors.onSurfaceVariant, border = BorderStroke(1.dp, colors.outline)
    ) {
        Row(
            Modifier.heightIn(min = 48.dp).padding(horizontal = 16.dp), verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            Icon(Icons.Outlined.Mic, contentDescription = null, Modifier.size(20.dp))
            Text("Hold to talk", style = MaterialTheme.typography.labelLarge)
        }
    }
}
