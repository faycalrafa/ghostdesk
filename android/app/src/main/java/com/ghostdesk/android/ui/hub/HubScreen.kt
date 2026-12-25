package com.ghostdesk.android.ui.hub

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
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
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Add
import androidx.compose.material.icons.outlined.Close
import androidx.compose.material.icons.outlined.Computer
import androidx.compose.material.icons.outlined.ContentPaste
import androidx.compose.material.icons.outlined.DeleteOutline
import androidx.compose.material.icons.outlined.Edit
import androidx.compose.material.icons.outlined.Link
import androidx.compose.material.icons.outlined.MoreVert
import androidx.compose.material.icons.outlined.QrCodeScanner
import androidx.compose.material.icons.outlined.Refresh
import androidx.compose.material.icons.outlined.Settings
import androidx.compose.material.icons.outlined.UploadFile
import androidx.compose.material3.Button
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.FloatingActionButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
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
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.data.MachineStatus
import com.ghostdesk.android.data.SavedMachine
import com.ghostdesk.android.data.TransferStateStore
import com.ghostdesk.android.data.TransferUiState
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyTransfer
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.flatFabElevation
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.theme.ltr
import com.ghostdesk.android.theme.panelEdge
import com.ghostdesk.android.ui.nearby.NearbySection
import com.ghostdesk.android.ui.nearby.NearbyTransferCard

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun HubScreen(
    machines: List<SavedMachine>,
    statuses: Map<String, MachineStatus>,
    transferState: TransferUiState,
    isRefreshing: Boolean,
    message: String?,
    onClearMessage: () -> Unit,
    onConnect: (SavedMachine) -> Unit,
    onShareFile: (SavedMachine) -> Unit,
    onPasteClipboard: (SavedMachine) -> Unit,
    onCancelTransfer: () -> Unit,
    onScanQr: () -> Unit,
    onAddManual: () -> Unit,
    onEdit: (SavedMachine) -> Unit,
    onDelete: (SavedMachine) -> Unit,
    onRefresh: () -> Unit,
    onOpenSettings: () -> Unit,
    nearbyDevices: List<NearbyDevice>,
    nearbyTransfers: List<NearbyTransfer>,
    ownCode: String,
    onSendNearby: (NearbyDevice) -> Unit,
    onPairNearby: (NearbyDevice) -> Unit,
    /** Saved computers that are nearby and not paired. They have no row of their own in that section. */
    pairable: Map<String, NearbyDevice>,
    onCancelNearby: (String) -> Unit,
    onDismissNearby: (String) -> Unit,
    onOpenDownloads: () -> Unit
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
                        Text(text = "GhostDesk", style = MaterialTheme.typography.titleLarge)
                        if (machines.isNotEmpty()) {
                            Spacer(Modifier.width(8.dp))
                            Surface(
                                shape = MaterialTheme.shapes.small,
                                color = LocalAppTokens.current.codeBackground
                            ) {
                                Text(
                                    text = "${machines.size}",
                                    style = MaterialTheme.typography.labelSmall,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                    modifier = Modifier.padding(horizontal = 7.dp, vertical = 2.dp)
                                )
                            }
                        }
                    }
                },
                actions = {
                    IconButton(onClick = onRefresh, enabled = !isRefreshing) {
                        Icon(
                            imageVector = Icons.Outlined.Refresh,
                            contentDescription = "Refresh status",
                            tint = MaterialTheme.colorScheme.onSurfaceVariant
                        )
                    }
                    IconButton(onClick = onAddManual) {
                        Icon(
                            imageVector = Icons.Outlined.Add,
                            contentDescription = "Add manually",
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
                }
            )
        },
        floatingActionButton = {
            FloatingActionButton(
                onClick = onScanQr,
                containerColor = MaterialTheme.colorScheme.primary,
                contentColor = MaterialTheme.colorScheme.onPrimary,
                elevation = flatFabElevation(),
                shape = MaterialTheme.shapes.medium
            ) {
                Icon(
                    imageVector = Icons.Outlined.QrCodeScanner,
                    contentDescription = "Scan QR code"
                )
            }
        }
    ) { padding ->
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
                    if (machines.isEmpty()) {
                        EmptyHubState(
                            modifier = Modifier
                                .fillMaxWidth()
                                .padding(horizontal = 12.dp, vertical = 40.dp),
                            onScanQr = onScanQr,
                            onAddManual = onAddManual
                        )
                    } else {
                        Text(
                            text = "SAVED COMPUTERS",
                            style = MaterialTheme.typography.labelSmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            modifier = Modifier.padding(horizontal = 4.dp, vertical = 2.dp)
                        )
                    }
                }
            }
            items(machines, key = { it.id }) { machine ->
                MachineCard(
                    machine = machine,
                    status = statuses[machine.id] ?: MachineStatus.Unknown,
                    onClick = { onConnect(machine) },
                    onShareFile = { onShareFile(machine) },
                    onPasteClipboard = { onPasteClipboard(machine) },
                    onPair = pairable[machine.id]?.let { device -> { onPairNearby(device) } },
                    onEdit = { onEdit(machine) },
                    onDelete = { onDelete(machine) }
                )
            }
            item(key = "nearby") {
                NearbySection(devices = nearbyDevices, ownCode = ownCode, onPair = onPairNearby, onSend = onSendNearby)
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
    onScanQr: () -> Unit,
    onAddManual: () -> Unit
) {
    Column(
        modifier = modifier,
        verticalArrangement = Arrangement.Center,
        horizontalAlignment = Alignment.CenterHorizontally
    ) {
        Surface(
            modifier = Modifier.size(64.dp),
            shape = MaterialTheme.shapes.medium,
            color = MaterialTheme.colorScheme.surfaceContainer,
            border = hairlineBorder()
        ) {
            Box(contentAlignment = Alignment.Center) {
                Icon(
                    imageVector = Icons.Outlined.Computer,
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.size(28.dp)
                )
            }
        }
        Spacer(Modifier.height(20.dp))
        Text("No computers yet", style = MaterialTheme.typography.headlineSmall, color = MaterialTheme.colorScheme.onBackground)
        Spacer(Modifier.height(8.dp))
        Text(
            text = "Scan the QR code on your computer to pair it, or enter its address manually. Saved hosts reconnect in one tap.",
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant
        )
        Spacer(Modifier.height(24.dp))
        Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
            Button(onClick = onScanQr, shape = MaterialTheme.shapes.small) {
                Icon(Icons.Outlined.QrCodeScanner, contentDescription = null, modifier = Modifier.size(18.dp))
                Spacer(Modifier.width(8.dp))
                Text("Scan QR")
            }
            OutlinedButton(onClick = onAddManual, shape = MaterialTheme.shapes.small, border = hairlineBorder()) {
                Text("Add manually")
            }
        }
    }
}

@Composable
private fun MachineCard(
    machine: SavedMachine,
    status: MachineStatus,
    onClick: () -> Unit,
    onShareFile: () -> Unit,
    onPasteClipboard: () -> Unit,
    onPair: (() -> Unit)?,
    onEdit: () -> Unit,
    onDelete: () -> Unit
) {
    val tokens = LocalAppTokens.current
    var menuExpanded by remember { mutableStateOf(false) }

    val (dotColor, statusText) = when (status) {
        is MachineStatus.Online -> tokens.success to "Online · ${status.rttMs} ms"
        is MachineStatus.AuthRequired -> tokens.warning to "Token needed · ${status.rttMs} ms"
        is MachineStatus.Offline -> tokens.danger to "Offline"
        MachineStatus.Checking -> MaterialTheme.colorScheme.onSurfaceVariant to "Checking…"
        MachineStatus.Unknown -> MaterialTheme.colorScheme.onSurfaceVariant to "Tap to connect"
    }

    Surface(
        modifier = Modifier
            .fillMaxWidth()
            .clip(MaterialTheme.shapes.medium)
            .clickable(onClick = onClick),
        shape = MaterialTheme.shapes.medium,
        color = MaterialTheme.colorScheme.surfaceContainer,
        border = hairlineBorder()
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(start = 16.dp, top = 14.dp, bottom = 14.dp, end = 6.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Surface(
                modifier = Modifier.size(40.dp),
                shape = MaterialTheme.shapes.small,
                color = MaterialTheme.colorScheme.surfaceVariant
            ) {
                Box(contentAlignment = Alignment.Center) {
                    Icon(Icons.Outlined.Computer, contentDescription = null, tint = MaterialTheme.colorScheme.onSurface, modifier = Modifier.size(20.dp))
                }
            }
            Spacer(Modifier.width(14.dp))
            Column(modifier = Modifier.weight(1f)) {
                Text(machine.name, style = MaterialTheme.typography.titleMedium, color = MaterialTheme.colorScheme.onSurface, maxLines = 1, overflow = TextOverflow.Ellipsis)
                Spacer(Modifier.height(2.dp))
                Text(machine.displayHost, style = CodeTextStyle.ltr(), color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 1, overflow = TextOverflow.Ellipsis)
                Spacer(Modifier.height(6.dp))
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Box(modifier = Modifier.size(7.dp).clip(CircleShape).background(dotColor))
                    Spacer(Modifier.width(6.dp))
                    Text(
                        text = buildString {
                            append(statusText)
                            if (machine.platform.isNotBlank()) {
                                append(" · ")
                                append(machine.platform.replaceFirstChar { it.uppercase() })
                            }
                        },
                        style = MaterialTheme.typography.labelSmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                }
            }
            Box {
                IconButton(onClick = { menuExpanded = true }) {
                    Icon(Icons.Outlined.MoreVert, contentDescription = "Host options", tint = MaterialTheme.colorScheme.onSurfaceVariant)
                }
                DropdownMenu(
                    expanded = menuExpanded,
                    onDismissRequest = { menuExpanded = false },
                    containerColor = MaterialTheme.colorScheme.surfaceContainerHigh
                ) {
                    DropdownMenuItem(
                        text = { Text("Share file") },
                        leadingIcon = { Icon(Icons.Outlined.UploadFile, contentDescription = null) },
                        onClick = { menuExpanded = false; onShareFile() }
                    )
                    DropdownMenuItem(
                        text = { Text("Paste to clipboard") },
                        leadingIcon = { Icon(Icons.Outlined.ContentPaste, contentDescription = null) },
                        onClick = { menuExpanded = false; onPasteClipboard() }
                    )
                    if (onPair != null) {
                        DropdownMenuItem(
                            text = { Text("Pair for nearby sharing") },
                            leadingIcon = { Icon(Icons.Outlined.Link, contentDescription = null) },
                            onClick = { menuExpanded = false; onPair() }
                        )
                    }
                    DropdownMenuItem(
                        text = { Text("Edit") },
                        leadingIcon = { Icon(Icons.Outlined.Edit, contentDescription = null) },
                        onClick = { menuExpanded = false; onEdit() }
                    )
                    DropdownMenuItem(
                        text = { Text("Remove", color = tokens.danger) },
                        leadingIcon = { Icon(Icons.Outlined.DeleteOutline, contentDescription = null, tint = tokens.danger) },
                        onClick = { menuExpanded = false; onDelete() }
                    )
                }
            }
        }
    }
}
