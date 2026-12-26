package com.ghostdesk.android.ui.shell

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.WindowInsetsSides
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.only
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.Chat
import androidx.compose.material.icons.automirrored.outlined.Chat
import androidx.compose.material.icons.filled.Devices
import androidx.compose.material.icons.filled.Folder
import androidx.compose.material.icons.filled.Settings
import androidx.compose.material.icons.outlined.Devices
import androidx.compose.material.icons.outlined.Folder
import androidx.compose.material.icons.outlined.Settings
import androidx.compose.material3.Badge
import androidx.compose.material3.BadgedBox
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.NavigationBarItemDefaults
import androidx.compose.material3.NavigationRail
import androidx.compose.material3.NavigationRailItem
import androidx.compose.material3.NavigationRailItemDefaults
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.VerticalDivider
import androidx.compose.runtime.Composable
import androidx.compose.runtime.saveable.rememberSaveableStateHolder
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.max
import androidx.compose.ui.unit.sp
import com.ghostdesk.android.MainTab
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.panelEdge

private const val WIDE_DP = 600

private fun MainTab.icon(chosen: Boolean): ImageVector = when (this) {
    MainTab.DEVICES -> if (chosen) Icons.Filled.Devices else Icons.Outlined.Devices
    MainTab.CHATS -> if (chosen) Icons.AutoMirrored.Filled.Chat else Icons.AutoMirrored.Outlined.Chat
    MainTab.FOLDERS -> if (chosen) Icons.Filled.Folder else Icons.Outlined.Folder
    MainTab.SETTINGS -> if (chosen) Icons.Filled.Settings else Icons.Outlined.Settings
}

/**
 * The four parts of the app: a bar below, or a rail at the left of a wide window. Each part keeps how it was left. Back goes
 * to the chats first. [onAir] marks the chats while a channel is open.
 */
@Composable
internal fun MainShell(tab: MainTab, unread: Int, onTab: (MainTab) -> Unit, onAir: Boolean = false, content: @Composable () -> Unit) {
    // Before the content, so that what the content does with Back comes first.
    BackHandler(enabled = tab != MainTab.CHATS) { onTab(MainTab.CHATS) }
    val parts = rememberSaveableStateHolder()
    BoxWithConstraints(Modifier.fillMaxSize()) {
        if (maxWidth >= WIDE_DP.dp) {
            Row {
                MainRail(tab, unread, onAir, onTab)
                val used = WindowInsets.safeDrawing.only(WindowInsetsSides.Start)
                Box(Modifier.weight(1f).fillMaxHeight().consumeWindowInsets(used)) { parts.SaveableStateProvider(tab, content) }
            }
        } else {
            Column {
                Box(Modifier.weight(1f).fillMaxWidth().consumeWindowInsets(WindowInsets.navigationBars)) {
                    parts.SaveableStateProvider(tab, content)
                }
                MainBar(tab, unread, onAir, onTab)
            }
        }
    }
}

@Composable
internal fun MainBar(tab: MainTab, unread: Int, onAir: Boolean, onTab: (MainTab) -> Unit) {
    val colors = MaterialTheme.colorScheme
    val high = max(64.dp, 44.dp + with(LocalDensity.current) { 16.sp.toDp() }) // more only for large type
    Surface(color = colors.surface, modifier = Modifier.panelEdge(atTop = true)) {
        Row(
            Modifier.fillMaxWidth().windowInsetsPadding(WindowInsets.navigationBars.only(BAR_SIDES)).height(high).selectableGroup(),
            verticalAlignment = Alignment.CenterVertically
        ) {
            for (entry in MainTab.entries) {
                NavigationBarItem(
                    selected = entry == tab, onClick = { onTab(entry) },
                    icon = { TabIcon(entry, entry == tab, unread, onAir) }, label = { TabLabel(entry) },
                    colors = NavigationBarItemDefaults.colors(
                        selectedIconColor = colors.onSurface, selectedTextColor = colors.onSurface, indicatorColor = colors.primaryContainer,
                        unselectedIconColor = colors.onSurfaceVariant, unselectedTextColor = colors.onSurfaceVariant
                    )
                )
            }
        }
    }
}

private val BAR_SIDES = WindowInsetsSides.Horizontal + WindowInsetsSides.Bottom

@Composable
private fun MainRail(tab: MainTab, unread: Int, onAir: Boolean, onTab: (MainTab) -> Unit) {
    val colors = MaterialTheme.colorScheme
    Row {
        NavigationRail(
            containerColor = colors.surface,
            windowInsets = WindowInsets.safeDrawing.only(WindowInsetsSides.Vertical + WindowInsetsSides.Start)
        ) {
            for (entry in MainTab.entries) {
                NavigationRailItem(
                    selected = entry == tab, onClick = { onTab(entry) },
                    icon = { TabIcon(entry, entry == tab, unread, onAir) }, label = { TabLabel(entry) },
                    colors = NavigationRailItemDefaults.colors(
                        selectedIconColor = colors.onSurface, selectedTextColor = colors.onSurface, indicatorColor = colors.primaryContainer,
                        unselectedIconColor = colors.onSurfaceVariant, unselectedTextColor = colors.onSurfaceVariant
                    )
                )
            }
        }
        VerticalDivider(color = LocalAppTokens.current.panelDivider)
    }
}

@Composable
private fun TabIcon(tab: MainTab, chosen: Boolean, unread: Int, onAir: Boolean) {
    val count = if (tab == MainTab.CHATS) unread else 0
    BadgedBox(badge = {
        if (count > 0) Badge(
            Modifier.semantics { contentDescription = "$count unread" }, containerColor = MaterialTheme.colorScheme.primary,
            contentColor = MaterialTheme.colorScheme.onPrimary
        ) { Text(if (count > 99) "99+" else "$count") }
        else if (tab == MainTab.CHATS && onAir) Badge(
            Modifier.semantics { contentDescription = "In a channel" }, containerColor = LocalAppTokens.current.warning
        )
    }) { Icon(tab.icon(chosen), contentDescription = null) }
}

@Composable
private fun TabLabel(tab: MainTab) = Text(tab.title, style = MaterialTheme.typography.labelMedium, maxLines = 1, softWrap = false)
