package com.ghostdesk.android.ui.nearby

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.tooling.preview.Preview
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.data.NearbyWho
import com.ghostdesk.android.data.ThemeMode
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.GhostDeskTheme
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.hairlineBorder

/** From this size of type on, buttons go below the text beside which they would leave it no room. */
private const val LARGE_TYPE = 1.3f

/** Asks whether to remove a paired device. */
private const val REMOVAL_QUESTION = "Remove this device?"

/** A small button. [label] is what it says aloud, where [text] alone would not tell of what. */
@Composable
internal fun SmallButton(text: String, label: String = text, onClick: () -> Unit) {
    OutlinedButton(
        onClick = onClick,
        modifier = Modifier.widthIn(min = 64.dp).semantics { contentDescription = label },
        shape = MaterialTheme.shapes.small,
        border = hairlineBorder(),
        contentPadding = PaddingValues(horizontal = 12.dp)
    ) { Text(text) }
}

@Composable
private fun Heading(text: String) = Text(
    text = text,
    style = MaterialTheme.typography.labelMedium,
    color = MaterialTheme.colorScheme.onSurfaceVariant,
    modifier = Modifier.semantics { heading() }
)

/** Who may find this phone and send to it. */
@Composable
fun WhoChoice(who: NearbyWho, onChoose: (NearbyWho) -> Unit) {
    Column {
        Heading("Who can reach this phone")
        Column(modifier = Modifier.selectableGroup()) {
            for (choice in NearbyWho.entries) {
                val (title, meaning) = when (choice) {
                    NearbyWho.EVERYONE -> "Everyone nearby" to "Everyone nearby can ask to send files."
                    NearbyWho.PAIRED -> "Paired devices only" to "Others cannot ask, and do not see its name."
                    NearbyWho.NOBODY -> "Nobody" to "Nearby devices cannot find or reach it."
                }
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .selectable(selected = who == choice, role = Role.RadioButton, onClick = { onChoose(choice) })
                        .heightIn(min = 56.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(12.dp)
                ) {
                    Column(modifier = Modifier.weight(1f)) {
                        Text(title, style = MaterialTheme.typography.bodyLarge, color = MaterialTheme.colorScheme.onSurface)
                        Text(meaning, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                    }
                    RadioButton(selected = who == choice, onClick = null)
                }
            }
        }
    }
}

/** Every paired device, also the absent ones. Nothing is removed by one tap or by a double one. */
@Composable
fun PairedDevices(devices: List<NearbyPaired>, onRemove: (String) -> Unit) {
    var removing by remember { mutableStateOf<String?>(null) }
    // Buttons and rows move, and a tap must not reach what took another's place.
    val ready by rememberSettled(removing, devices.map { it.id })
    fun settled(action: () -> Unit) = { if (ready) action() }

    @Composable
    fun Removal(item: String, name: String, onConfirm: () -> Unit) {
        if (removing == item) {
            SmallButton("Remove", "Remove $name", settled { removing = null; onConfirm() })
            SmallButton("Keep", "Keep $name", settled { removing = null })
        } else {
            SmallButton("Remove", "Remove $name", settled { removing = item })
        }
    }

    Column(verticalArrangement = Arrangement.spacedBy(14.dp)) {
        HorizontalDivider(color = LocalAppTokens.current.hairline)
        Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
            Heading("My devices")
            if (devices.isEmpty()) {
                Text(
                    text = "None yet. Use the same account on them.",
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
            for (device in devices) {
                val name = nearbyPlain(device.name)
                val removed = removing == device.id
                ItemRow(name, if (removed) REMOVAL_QUESTION else device.code, removed, if (removed) null else CodeTextStyle) {
                    Removal(device.id, name) { onRemove(device.id) }
                }
            }
        }
    }
}

@Composable
private fun ItemRow(title: String, detail: String, asked: Boolean, detailStyle: TextStyle? = null, buttons: @Composable () -> Unit) {
    @Composable
    fun Texts(modifier: Modifier) = Column(modifier) {
        Text(
            text = title,
            style = MaterialTheme.typography.bodyLarge,
            color = MaterialTheme.colorScheme.onSurface,
            maxLines = 2,
            overflow = TextOverflow.Ellipsis
        )
        Text(
            text = detail,
            style = detailStyle ?: MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = if (asked) Modifier.semantics { liveRegion = LiveRegionMode.Polite } else Modifier
        )
    }
    if (LocalDensity.current.fontScale < LARGE_TYPE) {
        Row(
            modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            Texts(Modifier.weight(1f))
            buttons()
        }
    } else {
        Column(modifier = Modifier.fillMaxWidth()) {
            Texts(Modifier.fillMaxWidth())
            Row(modifier = Modifier.align(Alignment.End), horizontalArrangement = Arrangement.spacedBy(8.dp)) { buttons() }
        }
    }
}

@Composable
private fun PreviewContent(mode: ThemeMode) = GhostDeskTheme(mode) {
    Surface(color = MaterialTheme.colorScheme.surfaceContainer) {
        Column {
            WhoChoice(NearbyWho.PAIRED) {}
            PairedDevices(listOf(NearbyPaired("3f2a91bc44d0e857".repeat(2), "Living room PC", "desktop", 0))) {}
        }
    }
}

@Preview
@Composable
private fun DarkPreview() = PreviewContent(ThemeMode.DARK)

@Preview(fontScale = 2f)
@Composable
private fun LightPreview() = PreviewContent(ThemeMode.LIGHT)
