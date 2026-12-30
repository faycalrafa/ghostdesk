package com.ghostdesk.android.ui.live

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.call.CallPhase
import com.ghostdesk.android.call.CallState
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.panelEdge
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.theme.tvPadding
import com.ghostdesk.android.ui.shell.Avatar
import com.ghostdesk.android.ui.shell.PageBar
import org.webrtc.EglBase
import org.webrtc.VideoTrack

/** Live screen viewer page wired to [NearbyHub.live]. Back leaves it open behind [LiveBar]; Stop ends it. */
@Composable
fun LiveScreen(onBack: () -> Unit) {
    val live = NearbyHub.live
    val state by live.state.collectAsState()
    val view by live.view.collectAsState()
    LiveScreenView(
        state = state,
        track = view.theirScreen.takeIf { state.theirs.screen },
        egl = live.eglContext,
        isPhone = live.isPhone(state.device),
        fps = view.fps, ms = view.ms, slow = view.slow,
        onBack = onBack,
        onControl = { on -> if (on) live.ask("control") else live.stopControl() },
        onStop = live::hangUp
    )
}

/** Pure view for [LiveScreen], also used in screen tests with made-up states. */
@Composable
internal fun LiveScreenView(
    state: CallState,
    track: VideoTrack?,
    egl: EglBase.Context?,
    isPhone: Boolean,
    fps: Int = 0,
    ms: Int = 0,
    slow: Boolean = false,
    onBack: () -> Unit,
    onControl: (Boolean) -> Unit,
    onStop: () -> Unit
) {
    val name = nearbyPlain(state.name)
    val windowOnly = state.theirs.what == "window"
    val stateLine = when {
        fps > 0 -> "$fps pictures/s · $ms ms"
        state.looking -> "Looking for $name…"
        state.phase != CallPhase.OPEN -> "Asking $name…"
        else -> null
    }
    Scaffold(
        modifier = Modifier.tvPadding(),
        containerColor = MaterialTheme.colorScheme.background,
        topBar = {
            PageBar(
                title = "$name's screen",
                onBack = onBack,
                lead = { Avatar(name, null, 36.dp, person = state.contact) },
                state = stateLine
            )
        },
        bottomBar = {
            Surface(Modifier.panelEdge(atTop = true), color = MaterialTheme.colorScheme.surface) {
                Column(Modifier.fillMaxWidth().navigationBarsPadding().padding(horizontal = 16.dp, vertical = 8.dp)) {
                    if (windowOnly) Text(
                        "Only one window is shown, so it cannot be controlled.",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.padding(bottom = 4.dp)
                    )
                    Row(
                        Modifier.fillMaxWidth().heightIn(min = 48.dp),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(12.dp)
                    ) {
                        Text(
                            "Control",
                            style = MaterialTheme.typography.bodyLarge,
                            color = if (windowOnly) MaterialTheme.colorScheme.onSurfaceVariant else MaterialTheme.colorScheme.onSurface
                        )
                        Switch(
                            checked = state.got && !windowOnly,
                            onCheckedChange = onControl,
                            enabled = !windowOnly && state.phase == CallPhase.OPEN,
                            modifier = Modifier.tvFocus().semantics { contentDescription = "Control $name's screen" }
                        )
                        Spacer(Modifier.weight(1f))
                        TextButton(
                            onClick = onStop,
                            modifier = Modifier.tvFocus().heightIn(min = 48.dp),
                            shape = MaterialTheme.shapes.small
                        ) {
                            Text("Stop", color = LocalAppTokens.current.danger)
                        }
                    }
                }
            }
        }
    ) { padding ->
        Column(Modifier.fillMaxSize().padding(padding)) {
            if (slow) Text(
                "Slow pictures until $name allows video",
                Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 8.dp),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
            Box(Modifier.fillMaxWidth().weight(1f), contentAlignment = Alignment.Center) {
                if (track != null && egl != null) SharedScreen(
                    track, egl, name, state.theirs.w, state.theirs.h,
                    state.got && !windowOnly, state.device, isPhone, Modifier.fillMaxSize()
                ) else Avatar(name, null, 96.dp, person = state.contact)
            }
        }
    }
}
