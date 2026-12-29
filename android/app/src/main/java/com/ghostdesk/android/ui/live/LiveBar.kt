package com.ghostdesk.android.ui.live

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
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.panelEdge
import com.ghostdesk.android.theme.tvFocus

/** A live screen session that goes on, on every page but its own; [shown] when this phone is the one shared. */
@Composable
internal fun LiveBar(
    name: String,
    shown: Boolean = false,
    top: Boolean = true,
    onBack: () -> Unit,
    onStop: () -> Unit
) = Surface(
    Modifier.fillMaxWidth().panelEdge(atTop = false),
    color = MaterialTheme.colorScheme.primaryContainer
) {
    val bar = if (top) Modifier.statusBarsPadding() else Modifier
    val row = if (shown) bar else bar.tvFocus().clickable(onClick = onBack)
    Row(
        row.heightIn(min = 56.dp).padding(horizontal = 16.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp)
    ) {
        Text(
            if (shown) "$name sees this screen" else "$name's screen is open",
            Modifier.weight(1f),
            style = MaterialTheme.typography.bodyMedium,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis
        )
        if (!shown) TextButton(onBack, Modifier.tvFocus(), shape = MaterialTheme.shapes.small) {
            Text("Back to the screen")
        }
        TextButton(onStop, Modifier.tvFocus(), shape = MaterialTheme.shapes.small) {
            Text("Stop", color = LocalAppTokens.current.danger)
        }
    }
}
