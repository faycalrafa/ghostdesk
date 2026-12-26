package com.ghostdesk.android.ui.cast

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Pause
import androidx.compose.material.icons.filled.PlayArrow
import androidx.compose.material.icons.filled.Stop
import androidx.compose.material.icons.outlined.Cast
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.cast.CastPhase
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.theme.hairlineBorder

/** While this phone casts: title, play or pause and stop, from the hub. A tap opens the cast. */
@Composable
fun CastBar(onOpen: () -> Unit) {
    val state by NearbyHub.cast.state.collectAsState()
    if (state.phase != CastPhase.CASTING) return
    Surface(
        Modifier.fillMaxWidth().clickable(onClickLabel = "Open the cast", onClick = onOpen),
        shape = MaterialTheme.shapes.medium,
        color = MaterialTheme.colorScheme.surfaceContainerHigh, border = hairlineBorder()
    ) {
        Row(Modifier.padding(start = 16.dp, end = 4.dp, top = 4.dp, bottom = 4.dp), verticalAlignment = Alignment.CenterVertically) {
            Icon(Icons.Outlined.Cast, contentDescription = null)
            Text(
                nearbyPlain(state.title), Modifier.weight(1f).padding(horizontal = 12.dp),
                style = MaterialTheme.typography.titleSmall, maxLines = 1, overflow = TextOverflow.Ellipsis
            )
            IconButton({ NearbyHub.cast.command(if (state.playing) "pause" else "play") }) {
                if (state.playing) Icon(Icons.Filled.Pause, "Pause") else Icon(Icons.Filled.PlayArrow, "Play")
            }
            IconButton({ NearbyHub.cast.stop() }) { Icon(Icons.Filled.Stop, "Stop casting") }
        }
    }
}
