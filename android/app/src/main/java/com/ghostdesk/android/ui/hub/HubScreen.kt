package com.ghostdesk.android.ui.hub

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Add
import androidx.compose.material.icons.outlined.Bluetooth
import androidx.compose.material.icons.outlined.ContentPaste
import androidx.compose.material.icons.outlined.Link
import androidx.compose.material.icons.outlined.MoreVert
import androidx.compose.material.icons.outlined.PersonSearch
import androidx.compose.material.icons.outlined.QrCode2
import androidx.compose.material.icons.outlined.QrCodeScanner
import androidx.compose.material.icons.outlined.Refresh
import androidx.compose.material.icons.outlined.Share
import androidx.compose.material.icons.outlined.SwapVert
import androidx.compose.material3.Badge
import androidx.compose.material3.BadgedBox
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.material3.pulltorefresh.PullToRefreshBox
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.semantics.CustomAccessibilityAction
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.customActions
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.data.MachineStatus
import com.ghostdesk.android.data.TransferUiState
import com.ghostdesk.android.nearby.NearbyTransfer
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.theme.panelEdge
import com.ghostdesk.android.ui.nearby.NearbyEmpty
import com.ghostdesk.android.ui.nearby.NearbyTransferCard
import com.ghostdesk.android.walkie.WalkieState
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.first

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
    nearbyTransfers: List<NearbyTransfer>,
    ownCode: String,
    onCancelNearby: (String) -> Unit,
    onDismissNearby: (String) -> Unit,
    onOpenDownloads: () -> Unit,
    onOpenTransfers: () -> Unit = {},
    onOpenBluetooth: () -> Unit = {},
    onScanNearby: () -> Unit = {},
    walkie: WalkieState = WalkieState(),
    onScanWalkie: () -> Unit = {},
    /** What helps to find devices without a network; shown while none is nearby. */
    findNearby: @Composable () -> Unit = {},
    /** What this phone casts; empty while it casts nothing. */
    castBar: @Composable () -> Unit = {},
    personActionsFor: (HubPerson) -> PersonActions = { PersonActions() },
    onScanQr: () -> Unit = {},
    onShowQr: () -> Unit = {},
    onAddByUsername: () -> Unit = {},
    onPasteCode: () -> Unit = {},
    onShareLink: () -> Unit = {},
    relayNotice: String? = null
) {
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
                        Text(text = "Lightsout", style = MaterialTheme.typography.titleLarge)
                        val count = groups.sumOf { it.entries.size }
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
                    val moving = nearbyTransfers.count { !it.finished }
                    IconButton(onOpenTransfers, Modifier.semantics { if (moving > 0) stateDescription = "$moving running" }) {
                        BadgedBox({ if (moving > 0) Badge { Text("$moving", Modifier.clearAndSetSemantics {}) } }) {
                            Icon(Icons.Outlined.SwapVert, contentDescription = "Transfers", tint = MaterialTheme.colorScheme.onSurfaceVariant)
                        }
                    }
                    ActionMenu(
                        Icons.Outlined.Add, "Add", listOf(
                            Triple("Scan or load a QR code", Icons.Outlined.QrCodeScanner, onScanQr),
                            Triple("Paste a code", Icons.Outlined.ContentPaste, onPasteCode),
                            Triple("My code", Icons.Outlined.QrCode2, onShowQr),
                            Triple("Add by username", Icons.Outlined.PersonSearch, onAddByUsername),
                            Triple("Add by link", Icons.Outlined.Link, onAddByLink)
                        )
                    )
                    ActionMenu(
                        Icons.Outlined.MoreVert, "More", listOf(
                            Triple("Bluetooth remote", Icons.Outlined.Bluetooth, onOpenBluetooth),
                            Triple("Share a control link", Icons.Outlined.Share, onShareLink)
                        )
                    )
                }
            )
        }
    ) { padding ->
        val onAir = walkie.found.takeIf { walkie.on }.orEmpty().map { "d:${it.device}" }.toSet()
        val large = groups.sumOf { it.entries.size } <= LARGE_CARDS_MAX
        // Only a pull shows the sign of one: the app also looks by itself.
        var pulled by remember { mutableStateOf(false) }
        val refreshing by rememberUpdatedState(isRefreshing)
        fun refresh() {
            pulled = true
            onRefresh()
            onScanNearby()
        }
        LaunchedEffect(pulled) {
            if (!pulled) return@LaunchedEffect
            delay(PULL_SHOWN_MS)
            snapshotFlow { refreshing }.first { !it }
            pulled = false
        }
        PullToRefreshBox(pulled, ::refresh, Modifier.fillMaxSize().padding(padding)) { LazyColumn(
            state = listState,
            modifier = Modifier.fillMaxSize().semantics {
                customActions = listOf(CustomAccessibilityAction("Refresh") { refresh(); true })
            },
            contentPadding = PaddingValues(start = 16.dp, top = 6.dp, end = 16.dp, bottom = 16.dp), // the first item is often empty
            verticalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            // One item, or a new card would appear above the visible part of the list.
            item(key = "top") {
                Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                    castBar()
                    if (!relayNotice.isNullOrBlank()) {
                        Surface(
                            modifier = Modifier.fillMaxWidth().semantics { liveRegion = LiveRegionMode.Polite },
                            shape = MaterialTheme.shapes.medium,
                            color = MaterialTheme.colorScheme.surfaceContainer,
                            border = hairlineBorder()
                        ) {
                            Text(
                                text = relayNotice,
                                style = MaterialTheme.typography.bodyMedium,
                                color = MaterialTheme.colorScheme.onSurface,
                                modifier = Modifier.padding(horizontal = 16.dp, vertical = 12.dp)
                            )
                        }
                    }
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
                                onOpen = onOpenTransfers,
                                onCancel = { onCancelNearby(transfer.id) },
                                onDismiss = { onDismissNearby(transfer.id) },
                                onOpenDownloads = onOpenDownloads
                            )
                        }
                    }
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
                item(key = "group:${group.title}") {
                    Text(
                        text = group.title,
                        style = MaterialTheme.typography.labelMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.padding(horizontal = 4.dp, vertical = 2.dp).semantics { heading() }
                    )
                }
                items(group.entries, key = { if (it is HubPerson) "p:${it.key}" else it.key }) { item ->
                    if (item !is HubItem) {
                        PersonCard(item as HubPerson, statuses, waiting, actionsFor, personActionsFor(item), item.items.any { it.key in onAir })
                        return@items
                    }
                    val status = item.machine?.let { statuses[it.id] }
                    if (large && !item.removed) LargeDeviceCard(item, status, item.key in waiting, actionsFor(item), item.key in onAir)
                    else DeviceCard(item, status, item.key in waiting, actionsFor(item), item.key in onAir)
                }
            }
            item(key = "empty-nearby") {
                val hasNearby = groups.any { group -> group.items.any { it.device != null } }
                Column(Modifier.padding(horizontal = 4.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                    if (groups.isNotEmpty() && !hasNearby) NearbyEmpty(Modifier.padding(top = 8.dp))
                    OutlinedButton(
                        onClick = onScanNearby,
                        shape = MaterialTheme.shapes.small,
                        border = hairlineBorder()
                    ) {
                        Icon(Icons.Outlined.Refresh, contentDescription = null, modifier = Modifier.size(18.dp))
                        Spacer(Modifier.width(8.dp))
                        Text("Scan nearby")
                    }
                    findNearby()
                }
            }
            if (ownCode.isNotEmpty()) item(key = "own-code") { OwnCode(ownCode) }
        } }
    }
}

private const val PULL_SHOWN_MS = 600L

/** An icon of the bar that opens a few choices. */
@Composable
private fun ActionMenu(icon: ImageVector, label: String, entries: List<Triple<String, ImageVector, () -> Unit>>) {
    var open by remember { mutableStateOf(false) }
    Box {
        IconButton(onClick = { open = true }) {
            Icon(icon, contentDescription = label, tint = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        DropdownMenu(
            expanded = open, onDismissRequest = { open = false }, containerColor = MaterialTheme.colorScheme.surfaceContainerHigh,
            border = hairlineBorder()
        ) {
            for ((text, icon, action) in entries) {
                DropdownMenuItem(
                    text = { Text(text) }, leadingIcon = { Icon(icon, contentDescription = null) },
                    onClick = {
                        open = false
                        action()
                    }
                )
            }
        }
    }
}
