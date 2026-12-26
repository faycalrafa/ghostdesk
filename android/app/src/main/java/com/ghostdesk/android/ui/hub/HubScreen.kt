package com.ghostdesk.android.ui.hub

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Add
import androidx.compose.material.icons.outlined.ChatBubbleOutline
import androidx.compose.material.icons.outlined.Close
import androidx.compose.material.icons.outlined.MoreVert
import androidx.compose.material.icons.outlined.Refresh
import androidx.compose.material.icons.outlined.Settings
import androidx.compose.material3.Badge
import androidx.compose.material3.BadgedBox
import androidx.compose.material3.Button
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.FloatingActionButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.runtime.key
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.data.MachineStatus
import com.ghostdesk.android.data.TransferStateStore
import com.ghostdesk.android.data.TransferUiState
import com.ghostdesk.android.nearby.NearbyTransfer
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.flatFabElevation
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.theme.panelEdge
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState
import com.ghostdesk.android.ui.nearby.NearbyEmpty
import com.ghostdesk.android.ui.nearby.NearbyTransferCard
import com.ghostdesk.android.ui.walkie.WalkieEntry
import com.ghostdesk.android.walkie.WalkieState

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun HubScreen(
    groups: List<HubGroup>,
    statuses: Map<String, MachineStatus>,
    transferState: TransferUiState,
    isRefreshing: Boolean,
    message: String?,
    onClearMessage: () -> Unit,
    /** The keys of the cards that wait to be let in. */
    waiting: Set<String>,
    actionsFor: (HubItem) -> HubActions,
    onCancelTransfer: () -> Unit,
    onAddByLink: () -> Unit,
    onRefresh: () -> Unit,
    onOpenSettings: () -> Unit,
    nearbyTransfers: List<NearbyTransfer>,
    ownCode: String,
    onCancelNearby: (String) -> Unit,
    onDismissNearby: (String) -> Unit,
    onOpenDownloads: () -> Unit,
    unreadChats: Int = 0,
    onOpenChats: () -> Unit = {},
    onOpenBluetooth: () -> Unit = {},
    walkie: WalkieState = WalkieState(),
    onOpenWalkie: () -> Unit = {},
    onScanWalkie: () -> Unit = {},
    /** What helps to find devices without a network; shown while none is nearby. */
    findNearby: @Composable () -> Unit = {},
    /** What this phone casts; empty while it casts nothing. */
    castBar: @Composable () -> Unit = {}
) {
    var menu by remember { mutableStateOf(false) }
    val snackbarHostState = remember { SnackbarHostState() }
    LaunchedEffect(message) {
        if (!message.isNullOrBlank()) {
            snackbarHostState.showSnackbar(message)
            onClearMessage()
        }
    }

    val listState = rememberLazyListState()
    val sending = nearbyTransfers.firstOrNull { !it.incoming && it.state == null }?.id
    LaunchedEffect(sending) {
        if (sending != null) listState.animateScrollToItem(0) // to its progress
    }

    Scaffold(
        containerColor = MaterialTheme.colorScheme.background,
        snackbarHost = { SnackbarHost(snackbarHostState) },
        topBar = {
            TopAppBar(
                modifier = Modifier.panelEdge(atTop = false),
                colors = TopAppBarDefaults.topAppBarColors(
                    containerColor = MaterialTheme.colorScheme.surface,
                    titleContentColor = MaterialTheme.colorScheme.onSurface
                ),
                title = {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Text(text = "GhostDesk", style = MaterialTheme.typography.titleLarge)
                        val count = groups.sumOf { it.items.size }
                        if (count > 0) {
                            Spacer(Modifier.width(8.dp))
                            Surface(
                                shape = MaterialTheme.shapes.small,
                                color = LocalAppTokens.current.codeBackground
                            ) {
                                Text(
                                    text = "$count",
                                    style = MaterialTheme.typography.labelSmall,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                    modifier = Modifier.padding(horizontal = 7.dp, vertical = 2.dp)
                                )
                            }
                        }
                    }
                },
                actions = {
                    IconButton(onClick = onOpenChats) {
                        BadgedBox(badge = { if (unreadChats > 0) Badge { Text(if (unreadChats > 99) "99+" else "$unreadChats") } }) {
                            Icon(
                                imageVector = Icons.Outlined.ChatBubbleOutline,
                                contentDescription = if (unreadChats > 0) "Chats, $unreadChats unread" else "Chats",
                                tint = MaterialTheme.colorScheme.onSurfaceVariant
                            )
                        }
                    }
                    IconButton(onClick = onRefresh, enabled = !isRefreshing) {
                        Icon(
                            imageVector = Icons.Outlined.Refresh,
                            contentDescription = "Refresh status",
                            tint = MaterialTheme.colorScheme.onSurfaceVariant
                        )
                    }
                    IconButton(onClick = onOpenSettings) {
                        Icon(
                            imageVector = Icons.Outlined.Settings,
                            contentDescription = "Settings",
                            tint = MaterialTheme.colorScheme.onSurfaceVariant
                        )
                    }
                    Box {
                        IconButton(onClick = { menu = true }) {
                            Icon(
                                imageVector = Icons.Outlined.MoreVert,
                                contentDescription = "More",
                                tint = MaterialTheme.colorScheme.onSurfaceVariant
                            )
                        }
                        DropdownMenu(expanded = menu, onDismissRequest = { menu = false }) {
                            DropdownMenuItem(
                                text = { Text("Bluetooth remote") },
                                onClick = {
                                    menu = false
                                    onOpenBluetooth()
                                }
                            )
                        }
                    }
                }
            )
        },
        floatingActionButton = {
            FloatingActionButton(
                onClick = onAddByLink,
                containerColor = MaterialTheme.colorScheme.primary,
                contentColor = MaterialTheme.colorScheme.onPrimary,
                elevation = flatFabElevation(),
                shape = MaterialTheme.shapes.medium
            ) {
                Icon(
                    imageVector = Icons.Outlined.Add,
                    contentDescription = "Add by link"
                )
            }
        }
    ) { padding ->
        val onAir = walkie.found.takeIf { walkie.on }.orEmpty().map { "d:${it.device}" }.toSet()
        LazyColumn(
            state = listState,
            modifier = Modifier
                .fillMaxSize()
                .padding(padding),
            contentPadding = PaddingValues(start = 16.dp, end = 16.dp, top = 16.dp, bottom = 96.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            // One item, or a new card would appear above the visible part of the list.
            item(key = "top") {
                Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                    castBar()
                    if (transferState.active) {
                        TransferProgressCard(
                            state = transferState,
                            onCancel = onCancelTransfer
                        )
                    }
                    for (transfer in nearbyTransfers) {
                        key(transfer.id) {
                            NearbyTransferCard(
                                transfer = transfer,
                                onCancel = { onCancelNearby(transfer.id) },
                                onDismiss = { onDismissNearby(transfer.id) },
                                onOpenDownloads = onOpenDownloads
                            )
                        }
                    }
                    if (ownCode.isNotEmpty()) {
                        Text(
                            text = "This phone's code: $ownCode",
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            modifier = Modifier.padding(horizontal = 4.dp)
                        )
                    }
                    WalkieEntry(walkie, onOpenWalkie, onScanWalkie)
                    if (groups.isEmpty()) {
                        EmptyHubState(
                            modifier = Modifier
                                .fillMaxWidth()
                                .padding(horizontal = 12.dp, vertical = 40.dp),
                            onAddByLink = onAddByLink
                        )
                    }
                }
            }
            for (group in groups) {
                item(key = "group:${group.title}:${group.items.first().key}") {
                    Text(
                        text = group.title,
                        style = MaterialTheme.typography.labelMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.padding(horizontal = 4.dp, vertical = 2.dp).semantics { heading() }
                    )
                }
                items(group.items, key = { it.key }) { item ->
                    DeviceCard(item, item.machine?.let { statuses[it.id] }, item.key in waiting, actionsFor(item), item.key in onAir)
                }
            }
            item(key = "empty-nearby") {
                if (groups.none { group -> group.items.any { it.device != null } }) {
                    Column(Modifier.padding(horizontal = 4.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                        NearbyEmpty()
                        findNearby()
                    }
                }
            }
        }
    }
}

@Composable
private fun TransferProgressCard(
    state: TransferUiState,
    onCancel: () -> Unit
) {
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = MaterialTheme.shapes.medium,
        color = MaterialTheme.colorScheme.surfaceContainerHigh,
        border = hairlineBorder()
    ) {
        Column(modifier = Modifier.padding(horizontal = 14.dp, vertical = 12.dp)) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically
            ) {
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = "Sending to ${state.machineName}",
                        style = MaterialTheme.typography.titleSmall,
                        color = MaterialTheme.colorScheme.onSurface
                    )
                    Text(
                        text = state.statusText.ifBlank { state.currentFile },
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                }
                IconButton(onClick = onCancel) {
                    Icon(
                        imageVector = Icons.Outlined.Close,
                        contentDescription = "Cancel upload",
                        tint = MaterialTheme.colorScheme.onSurfaceVariant
                    )
                }
            }
            Spacer(Modifier.height(6.dp))
            val frac = state.progressFraction
            if (frac != null) {
                LinearProgressIndicator(
                    progress = { frac },
                    modifier = Modifier.fillMaxWidth()
                )
            } else {
                LinearProgressIndicator(modifier = Modifier.fillMaxWidth())
            }
            if (state.totalBytes > 0L) {
                Spacer(Modifier.height(4.dp))
                Text(
                    text = "${TransferStateStore.formatBytes(state.bytesSent)} / ${TransferStateStore.formatBytes(state.totalBytes)}",
                    style = CodeTextStyle,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
        }
    }
}

@Composable
private fun EmptyHubState(
    modifier: Modifier,
    onAddByLink: () -> Unit
) {
    GhostState(
        GhostMood.SEARCHING,
        "Looking for devices",
        "Open GhostDesk on another device in this network. It appears here by itself.",
        modifier
    ) {
        Button(onClick = onAddByLink, shape = MaterialTheme.shapes.small) {
            Icon(Icons.Outlined.Add, contentDescription = null, modifier = Modifier.size(18.dp))
            Spacer(Modifier.width(8.dp))
            Text("Add by link")
        }
    }
}
