package com.ghostdesk.android.ui.cast

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Forward10
import androidx.compose.material.icons.filled.Pause
import androidx.compose.material.icons.filled.PlayArrow
import androidx.compose.material.icons.filled.Replay10
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Slider
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.cast.CastShown
import com.ghostdesk.android.theme.tvFocus

/** `m:ss`, or `h:mm:ss`. */
internal fun castTime(ms: Long): String {
    val s = maxOf(0, ms / 1000)
    val tail = "%02d".format(s % 60)
    return if (s < 3600) "${s / 60}:$tail" else "${s / 3600}:${"%02d".format(s / 60 % 60)}:$tail"
}

/** Over the picture: title, time and what moves the clock of the device that casts. */
@Composable
internal fun PlayerControls(
    cast: CastShown, pos: Long, title: String, onToggle: () -> Unit, onSeek: (Long) -> Unit, onJump: (Long) -> Unit,
    modifier: Modifier = Modifier
) {
    var dragged by remember { mutableStateOf<Float?>(null) }
    Column(modifier.fillMaxWidth().background(Color(0xB3000000)).navigationBarsPadding().padding(12.dp)) {
        Text(title, color = Color.White, style = MaterialTheme.typography.titleSmall, maxLines = 1)
        if (cast.kind == "image") return@Column
        if (!cast.live && cast.dur > 0) {
            Slider(
                value = dragged ?: pos.coerceIn(0, cast.dur).toFloat(),
                onValueChange = { dragged = it },
                onValueChangeFinished = {
                    dragged?.let { onSeek(it.toLong()) }
                    dragged = null
                },
                valueRange = 0f..cast.dur.toFloat(),
                modifier = Modifier.tvFocus()
            )
        }
        Row(Modifier.fillMaxWidth(), Arrangement.spacedBy(8.dp), Alignment.CenterVertically) {
            if (!cast.live) IconButton({ onJump(-10_000) }, Modifier.tvFocus()) { Icon(Icons.Filled.Replay10, "Back 10 seconds", tint = Color.White) }
            IconButton(onToggle, Modifier.tvFocus()) {
                if (cast.playing) Icon(Icons.Filled.Pause, "Pause", tint = Color.White)
                else Icon(Icons.Filled.PlayArrow, "Play", tint = Color.White)
            }
            if (!cast.live) {
                IconButton({ onJump(10_000) }, Modifier.tvFocus()) { Icon(Icons.Filled.Forward10, "Forward 10 seconds", tint = Color.White) }
                Text(
                    if (cast.dur > 0) "${castTime(pos)} / ${castTime(cast.dur)}" else castTime(pos),
                    color = Color.White, style = MaterialTheme.typography.bodyMedium
                )
            }
        }
    }
}
