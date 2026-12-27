package com.ghostdesk.android.ui.call

import android.Manifest
import android.content.pm.PackageManager
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.core.content.ContextCompat
import com.ghostdesk.android.call.CallPhase
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.call.CallState
import com.ghostdesk.android.theme.panelEdge
import com.ghostdesk.android.theme.tvFocus
import kotlinx.coroutines.delay
import org.webrtc.EglBase
import org.webrtc.RendererCommon
import org.webrtc.SurfaceViewRenderer
import org.webrtc.VideoTrack

/** `Ringing…`, or how long the call is open. */
@Composable
internal fun callTime(state: CallState): String {
    var now by remember { mutableLongStateOf(System.currentTimeMillis()) }
    LaunchedEffect(state.phase, state.since) {
        while (true) {
            now = System.currentTimeMillis()
            delay(500)
        }
    }
    if (state.looking) return "Looking for ${nearbyPlain(state.name)}…"
    if (state.phase != CallPhase.OPEN) return "Ringing…"
    val seconds = ((now - state.since) / 1000).coerceAtLeast(0)
    return "%02d:%02d".format(seconds / 60, seconds % 60)
}

/** A call that goes on, on every page but its own. */
@Composable
internal fun CallBar(name: String, time: String, onBack: () -> Unit) = Surface(
    Modifier.fillMaxWidth().panelEdge(atTop = false), color = MaterialTheme.colorScheme.primaryContainer
) {
    Row(
        Modifier.statusBarsPadding().tvFocus().clickable(onClick = onBack).heightIn(min = 56.dp).padding(horizontal = 16.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)
    ) {
        Text(
            "In a call with $name · $time", Modifier.weight(1f), style = MaterialTheme.typography.bodyMedium,
            maxLines = 1, overflow = TextOverflow.Ellipsis
        )
        TextButton(onBack, shape = MaterialTheme.shapes.small) { Text("Back to the call") }
    }
}

/** A picture of the call; [mirror] for the own front camera, [above] for the small one over the large one. */
@Composable
internal fun VideoView(
    track: VideoTrack, egl: EglBase.Context, label: String, modifier: Modifier = Modifier,
    mirror: Boolean = false, above: Boolean = false
) {
    var view by remember { mutableStateOf<SurfaceViewRenderer?>(null) }
    AndroidView(
        { context ->
            SurfaceViewRenderer(context).apply {
                init(egl, null)
                setScalingType(RendererCommon.ScalingType.SCALE_ASPECT_FIT)
                setZOrderMediaOverlay(above)
                view = this
            }
        },
        modifier.semantics { contentDescription = label },
        onRelease = { it.release() },
        update = { it.setMirror(mirror) }
    )
    DisposableEffect(track, view) {
        val sink = view
        // A track of a call that just ended is gone already.
        if (sink != null) runCatching { track.addSink(sink) }
        onDispose { if (sink != null) runCatching { track.removeSink(sink) } }
    }
}

/** Runs what is given to it once the permission was answered, whatever the answer. */
@Composable
internal fun askThen(permission: String = Manifest.permission.RECORD_AUDIO): (() -> Unit) -> Unit {
    val context = LocalContext.current
    var then by remember { mutableStateOf<(() -> Unit)?>(null) }
    val ask = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) {
        then?.invoke()
        then = null
    }
    return { action ->
        if (ContextCompat.checkSelfPermission(context, permission) == PackageManager.PERMISSION_GRANTED) action()
        else {
            then = action
            ask.launch(permission)
        }
    }
}
