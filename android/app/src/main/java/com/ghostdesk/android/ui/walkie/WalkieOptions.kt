package com.ghostdesk.android.ui.walkie

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.selection.toggleable
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.theme.appSwitchColors
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.ui.settings.SettingSwitchRow
import com.ghostdesk.android.ui.shell.AppSheet

/** What is set once: the volume key, the name others hear of, and whether new channels are told. */
@Composable
internal fun WalkieOptions(
    callsign: String, volume: Boolean, onVolume: (Boolean) -> Unit, news: Boolean, onNews: (Boolean) -> Unit, onDismiss: () -> Unit
) {
    val colors = MaterialTheme.colorScheme
    AppSheet(onDismiss) {
        Text("Options", Modifier.padding(bottom = 8.dp).semantics { heading() }, style = MaterialTheme.typography.titleLarge)
        Row(
            Modifier.fillMaxWidth().tvFocus().heightIn(min = 64.dp).toggleable(volume, role = Role.Switch, onValueChange = onVolume)
                .padding(vertical = 12.dp),
            verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(16.dp)
        ) {
            Column(Modifier.weight(1f)) {
                Text("Volume key talks", style = MaterialTheme.typography.titleMedium)
                Text(
                    "Hold volume down to talk while this screen is open.", style = MaterialTheme.typography.bodySmall, color = colors.onSurfaceVariant
                )
            }
            Switch(volume, null, colors = appSwitchColors())
        }
        HorizontalDivider(color = colors.outline)
        Column(Modifier.fillMaxWidth().heightIn(min = 64.dp).padding(vertical = 12.dp).semantics(mergeDescendants = true) {}, verticalArrangement = Arrangement.Center) {
            Text("Your callsign", style = MaterialTheme.typography.bodySmall, color = colors.onSurfaceVariant)
            Text(nearbyPlain(callsign), style = MaterialTheme.typography.titleMedium)
        }
        HorizontalDivider(color = colors.outline)
        SettingSwitchRow("Tell me about new channels nearby", checked = news, onCheckedChange = onNews)
    }
}
