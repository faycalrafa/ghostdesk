package com.ghostdesk.android.ui.folders

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Folder
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.folders.FolderShare
import com.ghostdesk.android.folders.ShareLevel
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.ui.shell.AppSheet
import com.ghostdesk.android.ui.shell.IconTile
import com.ghostdesk.android.ui.shell.RowLine

/** Who sees one shared folder and what they may do. The end of sharing is asked about once. */
@Composable
internal fun ShareSheet(
    item: FolderShare, devices: List<Pair<String, String>>, problem: String?, onLevel: (ShareLevel) -> Unit, onDevices: (List<String>) -> Unit,
    onStop: () -> Unit, onDismiss: () -> Unit
) {
    val share = item.share
    val name = shownText(share.name)
    var ending by remember { mutableStateOf(false) }
    AppSheet(onDismiss) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            IconTile(Icons.Outlined.Folder)
            Spacer(Modifier.width(14.dp))
            Column(Modifier.weight(1f)) {
                Text(name, Modifier.semantics { heading() }, style = MaterialTheme.typography.titleLarge)
                RowLine(sharePlace(share))
            }
        }
        if (!item.available) RowLine("Not available any more", LocalAppTokens.current.danger)
        if (problem != null) RowLine(problem, MaterialTheme.colorScheme.error)
        Spacer(Modifier.height(20.dp))
        DeviceSwitches(devices, share.devices, onDevices)
        Spacer(Modifier.height(20.dp))
        LevelChoice(share.level, onLevel)
        HorizontalDivider(Modifier.padding(vertical = 12.dp), color = LocalAppTokens.current.hairline)
        TextButton(
            { ending = true }, Modifier.fillMaxWidth().tvFocus().heightIn(min = 48.dp), shape = MaterialTheme.shapes.small,
            colors = ButtonDefaults.textButtonColors(contentColor = LocalAppTokens.current.danger)
        ) { Text("Stop sharing") }
    }
    if (ending) FolderDialog(
        "Stop sharing $name?", "Stop sharing", true, onStop, { ending = false }, danger = true
    ) { Text("Nobody can open it any more. The files stay where they are.") }
}
