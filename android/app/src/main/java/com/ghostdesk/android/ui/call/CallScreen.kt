package com.ghostdesk.android.ui.call

import android.Manifest
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.CallEnd
import androidx.compose.material.icons.outlined.Cameraswitch
import androidx.compose.material.icons.outlined.Mic
import androidx.compose.material.icons.outlined.MicOff
import androidx.compose.material.icons.outlined.MoreVert
import androidx.compose.material.icons.outlined.Videocam
import androidx.compose.material.icons.outlined.VideocamOff
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.call.CallPhase
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.panelEdge
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.theme.tvPadding
import com.ghostdesk.android.tv.LocalTv
import com.ghostdesk.android.ui.shell.Avatar
import com.ghostdesk.android.ui.shell.PageBar

/** The call itself: the other's screen or camera, the own camera in a corner, and what can be switched. */
@Composable
fun CallScreen(onBack: () -> Unit) {
    val calls = NearbyHub.calls
    val state by calls.state.collectAsState()
    val view by calls.view.collectAsState()
    val name = nearbyPlain(state.name)
    val tv = LocalTv.current
    val camera = askThen(Manifest.permission.CAMERA)
    val microphone = askThen()
    val shared = view.theirScreen.takeIf { state.theirs.screen }
    val picture = shared ?: view.theirCam.takeIf { state.theirs.cam }
    val talk = !state.screenMode // a look at an own device has no sound and no camera
    val projection = rememberProjection { data -> if (data != null) calls.share(data) }
    var menu by remember { mutableStateOf(false) }

    Scaffold(
        modifier = Modifier.tvPadding(),
        containerColor = MaterialTheme.colorScheme.background,
        topBar = {
            PageBar(name, onBack, lead = { Avatar(name, null, 36.dp, person = state.contact) }, state = callTime(state)) {
                if (state.phase == CallPhase.OPEN && !tv && (talk || !state.incoming)) {
                    IconButton({ menu = true }, Modifier.tvFocus()) { Icon(Icons.Outlined.MoreVert, "Options for this call") }
                    DropdownMenu(menu, onDismissRequest = { menu = false }) {
                        @Composable
                        fun item(words: String, run: () -> Unit) = DropdownMenuItem({ Text(words) }, { menu = false; run() }, Modifier.tvFocus())
                        if (talk) item(if (view.screen) "Stop sharing" else "Share my screen") {
                            if (view.screen) calls.stopShare() else projection()
                        }
                        if (shared == null) item("Ask to see $name's screen") { calls.ask("screen") }
                        if (!state.got) item("Ask to control $name's screen") { calls.ask("control") }
                    }
                }
            }
        },
        bottomBar = {
            Surface(Modifier.panelEdge(atTop = true), color = MaterialTheme.colorScheme.surface) {
                Row(
                    Modifier.fillMaxWidth().navigationBarsPadding().padding(12.dp),
                    horizontalArrangement = Arrangement.spacedBy(12.dp, Alignment.CenterHorizontally),
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    if (talk) IconButton({ microphone { calls.toggleMic() } }, Modifier.tvFocus()) {
                        Icon(
                            if (view.mic) Icons.Outlined.Mic else Icons.Outlined.MicOff,
                            if (view.mic) "Turn the microphone off" else "Turn the microphone on"
                        )
                    }
                    if (talk && !tv) {
                        IconButton({ camera { calls.toggleCam() } }, Modifier.tvFocus()) {
                            Icon(
                                if (view.cam) Icons.Outlined.Videocam else Icons.Outlined.VideocamOff,
                                if (view.cam) "Turn the camera off" else "Turn the camera on"
                            )
                        }
                        if (view.cam) IconButton(calls::switchCamera, Modifier.tvFocus()) {
                            Icon(Icons.Outlined.Cameraswitch, "Switch camera")
                        }
                    }
                    val danger = LocalAppTokens.current.danger
                    Button(
                        calls::hangUp, Modifier.tvFocus(), shape = MaterialTheme.shapes.small,
                        colors = ButtonDefaults.buttonColors(containerColor = danger, contentColor = MaterialTheme.colorScheme.background)
                    ) {
                        Icon(Icons.Outlined.CallEnd, null)
                        Text("End call", Modifier.padding(start = 8.dp))
                    }
                }
            }
        }
    ) { padding ->
        Column(Modifier.fillMaxSize().padding(padding)) {
        if (state.got || state.given) Row(
            Modifier.fillMaxWidth().padding(horizontal = 16.dp), verticalAlignment = Alignment.CenterVertically
        ) {
            Text(
                if (state.given) "$name controls this screen" else "You control $name's screen", Modifier.weight(1f),
                style = MaterialTheme.typography.bodyMedium
            )
            TextButton({ calls.stopControl() }, Modifier.tvFocus(), shape = MaterialTheme.shapes.small) { Text("Stop") }
        }
        Box(Modifier.fillMaxWidth().weight(1f), contentAlignment = Alignment.Center) {
            if (shared != null) SharedScreen(
                shared, calls.eglContext, name, state.theirs.w, state.theirs.h, state.got, state.device,
                calls.isPhone(state.device), Modifier.fillMaxSize()
            ) else if (picture != null) VideoView(picture, calls.eglContext, name, Modifier.fillMaxSize())
            else Avatar(name, null, 96.dp, person = state.contact)
            val own = view.own
            if (own != null) VideoView(
                own, calls.eglContext, "Your camera",
                Modifier.align(Alignment.BottomEnd).padding(12.dp).width(112.dp).aspectRatio(3f / 4f),
                mirror = true, above = true
            )
        }
        }
    }
}
