package com.ghostdesk.android.ui.remote

import androidx.compose.animation.animateColorAsState
import androidx.compose.animation.core.tween
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material.icons.outlined.Bluetooth
import androidx.compose.material.icons.outlined.Check
import androidx.compose.material.icons.outlined.Gamepad
import androidx.compose.material.icons.outlined.Info
import androidx.compose.material.icons.outlined.Keyboard
import androidx.compose.material.icons.outlined.SettingsRemote
import androidx.compose.material.icons.outlined.TouchApp
import androidx.compose.material.icons.outlined.Wifi
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LocalContentColor
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.theme.panelEdge

private const val LARGE_TYPE = 1.3f
private const val NARROW_DP = 340 // the words no longer fit beside the icons

internal enum class RemoteTab(val title: String, val icon: ImageVector) {
    REMOTE("Remote", Icons.Outlined.SettingsRemote),
    TRACKPAD("Trackpad", Icons.Outlined.TouchApp),
    KEYBOARD("Keyboard", Icons.Outlined.Keyboard),
    GAMEPAD("Gamepad", Icons.Outlined.Gamepad)
}

/** The device and how it is doing. [way] is the button beside it. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun RemoteTopBar(name: String, status: String, dot: Color, onBack: () -> Unit, way: @Composable () -> Unit) {
    TopAppBar(
        expandedHeight = 56.dp,
        colors = TopAppBarDefaults.topAppBarColors(containerColor = MaterialTheme.colorScheme.surface),
        title = {
            Column {
                Text(name, style = MaterialTheme.typography.titleMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Box(Modifier.size(6.dp).clip(CircleShape).background(dot))
                    Spacer(Modifier.width(6.dp))
                    Text(
                        status, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = 1, overflow = TextOverflow.Ellipsis
                    )
                }
            }
        },
        navigationIcon = {
            IconButton(onClick = onBack) { Icon(Icons.AutoMirrored.Outlined.ArrowBack, contentDescription = "Back") }
        },
        actions = { way() }
    )
}

/** Shows how the device is reached and changes it. */
@Composable
internal fun WayButton(bluetooth: Boolean, onChoose: (Boolean) -> Unit) {
    var open by remember { mutableStateOf(false) }
    fun icon(overBluetooth: Boolean) = if (overBluetooth) Icons.Outlined.Bluetooth else Icons.Outlined.Wifi
    fun word(overBluetooth: Boolean) = if (overBluetooth) "Bluetooth" else "Wi-Fi"
    Box {
        IconButton(onClick = { open = true }) {
            Icon(icon(bluetooth), "Connected over ${word(bluetooth)}. Change", tint = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        DropdownMenu(
            expanded = open, onDismissRequest = { open = false }, containerColor = MaterialTheme.colorScheme.surfaceContainerHigh,
            border = hairlineBorder()
        ) {
            for (choice in listOf(false, true)) {
                DropdownMenuItem(
                    text = { Text(word(choice)) },
                    leadingIcon = { Icon(icon(choice), contentDescription = null) },
                    trailingIcon = {
                        if (choice == bluetooth) Icon(Icons.Outlined.Check, contentDescription = "Chosen", Modifier.size(20.dp))
                    },
                    onClick = {
                        open = false
                        onChoose(choice)
                    }
                )
            }
        }
    }
}

/** The four kinds of control in one row of 48 dp. */
@Composable
internal fun ModeRow(tab: RemoteTab, onTab: (RemoteTab) -> Unit) {
    val words = LocalDensity.current.fontScale < LARGE_TYPE && LocalConfiguration.current.screenWidthDp >= NARROW_DP
    Surface(color = MaterialTheme.colorScheme.surface, modifier = Modifier.panelEdge(atTop = false)) {
        Row(Modifier.fillMaxWidth().height(48.dp).padding(horizontal = 8.dp).selectableGroup()) {
            for (entry in RemoteTab.entries) {
                val chosen = entry == tab
                val fill by animateColorAsState(
                    if (chosen) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surface, tween(160), label = "tab"
                )
                val ink = if (chosen) MaterialTheme.colorScheme.onSurface else MaterialTheme.colorScheme.onSurfaceVariant
                Box(
                    Modifier.weight(1f).height(48.dp)
                        .clip(MaterialTheme.shapes.small)
                        .selectable(chosen, role = Role.Tab) { onTab(entry) }
                        .semantics { if (!words) contentDescription = entry.title }
                        .padding(horizontal = 2.dp, vertical = 5.dp)
                ) {
                    Surface(Modifier.fillMaxSize(), shape = MaterialTheme.shapes.small, color = fill) {
                        CompositionLocalProvider(LocalContentColor provides ink) {
                            Row(
                                horizontalArrangement = Arrangement.spacedBy(5.dp, Alignment.CenterHorizontally),
                                verticalAlignment = Alignment.CenterVertically
                            ) {
                                Icon(entry.icon, contentDescription = null, Modifier.size(20.dp))
                                if (words) Text(entry.title, style = MaterialTheme.typography.labelMedium, maxLines = 1, softWrap = false)
                            }
                        }
                    }
                }
            }
        }
    }
}

/** Something the user should know, in one line above the controls. */
@Composable
internal fun RemoteNote(text: String, warning: Boolean) {
    val color = if (warning) LocalAppTokens.current.warning else MaterialTheme.colorScheme.onSurfaceVariant
    Row(
        Modifier.fillMaxWidth().padding(start = 16.dp, end = 16.dp, top = 10.dp),
        horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically
    ) {
        Icon(Icons.Outlined.Info, contentDescription = null, tint = color, modifier = Modifier.size(16.dp))
        Text(text, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
}
