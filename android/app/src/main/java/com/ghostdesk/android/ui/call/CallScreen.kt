package com.ghostdesk.android.ui.call

import android.Manifest
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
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
import androidx.compose.material.icons.outlined.Videocam
import androidx.compose.material.icons.outlined.VideocamOff
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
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
    val picture = if (state.theirs.screen) view.theirScreen else view.theirCam.takeIf { state.theirs.cam }

    Scaffold(
        modifier = Modifier.tvPadding(),
        containerColor = MaterialTheme.colorScheme.background,
        topBar = { PageBar(name, onBack, lead = { Avatar(name, null, 36.dp) }, state = callTime(state)) },
        bottomBar = {
            Surface(Modifier.panelEdge(atTop = true), color = MaterialTheme.colorScheme.surface) {
                Row(
                    Modifier.fillMaxWidth().navigationBarsPadding().padding(12.dp),
                    horizontalArrangement = Arrangement.spacedBy(12.dp, Alignment.CenterHorizontally),
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    IconButton({ microphone { calls.toggleMic() } }, Modifier.tvFocus()) {
                        Icon(
                            if (view.mic) Icons.Outlined.Mic else Icons.Outlined.MicOff,
                            if (view.mic) "Turn the microphone off" else "Turn the microphone on"
                        )
                    }
                    if (!tv) {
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
        Box(Modifier.fillMaxSize().padding(padding), contentAlignment = Alignment.Center) {
            if (picture != null) VideoView(picture, calls.eglContext, name, Modifier.fillMaxSize())
            else Avatar(name, null, 96.dp)
            val own = view.own
            if (own != null) VideoView(
                own, calls.eglContext, "Your camera",
                Modifier.align(Alignment.BottomEnd).padding(12.dp).width(112.dp).aspectRatio(3f / 4f),
                mirror = true, above = true
            )
        }
    }
}
