package com.ghostdesk.android.ui.folders

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyFriend
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState
import com.ghostdesk.android.ui.hub.deviceIcon
import com.ghostdesk.android.ui.shell.PageBar
import com.ghostdesk.android.ui.shell.PageRow
import com.ghostdesk.android.ui.shell.RowLine
import com.ghostdesk.android.ui.shell.Segments

/** Another device whose shared folders can be opened, while it is [online]. */
internal data class FolderDevice(val id: String, val name: String, val type: String, val online: Boolean)

/** Own devices and friends, those that are here first. */
internal fun folderDevices(devices: List<NearbyDevice>, paired: List<NearbyPaired>, friends: List<NearbyFriend>): List<FolderDevice> {
    val here = devices.associateBy { it.id }
    return (paired.map { Triple(it.id, it.name, it.type) } + friends.map { Triple(it.id, it.name, it.type) }).distinctBy { it.first }
        .map { (id, name, type) -> FolderDevice(id, nearbyPlain(name), type, id in here) }
        .sortedWith(compareBy({ !it.online }, { it.name.lowercase() }))
}

/** Folders both ways: what this phone shares, and what other devices share with it. */
@Composable
internal fun FoldersTab(onOpenDevice: (String) -> Unit) {
    val devices by NearbyHub.devices.collectAsState()
    val paired by NearbyHub.pairedDevices.collectAsState()
    val friends by NearbyHub.friends.collectAsState()
    FoldersFrame({ SharesList() }) { DeviceFolders(folderDevices(devices, paired, friends), onOpenDevice) }
}

@Composable
internal fun FoldersFrame(mine: @Composable () -> Unit, theirs: @Composable () -> Unit) {
    var others by rememberSaveable { mutableStateOf(false) }
    Scaffold(containerColor = MaterialTheme.colorScheme.background, topBar = { PageBar("Folders") }) { padding ->
        Column(Modifier.fillMaxSize().padding(padding)) {
            Segments(
                listOf("Shared by me", "From my devices"), if (others) 1 else 0, Modifier.padding(start = 16.dp, end = 16.dp, top = 12.dp)
            ) { others = it == 1 }
            Box(Modifier.weight(1f)) { if (others) theirs() else mine() }
        }
    }
}

@Composable
internal fun DeviceFolders(devices: List<FolderDevice>, onOpen: (String) -> Unit) {
    if (devices.isEmpty()) {
        Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
            GhostState(
                GhostMood.CALM, "No devices yet", "Your own devices and your friends stand here, with the folders they share with you.",
                Modifier.verticalScroll(rememberScrollState()).padding(24.dp)
            )
        }
        return
    }
    LazyColumn(Modifier.fillMaxSize(), contentPadding = PaddingValues(16.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
        items(devices, key = { it.id }) { device ->
            PageRow(deviceIcon(device.type), device.name, if (device.online) ({ onOpen(device.id) }) else null) {
                RowLine(if (device.online) "Open its shared folders" else "Offline")
            }
        }
    }
}
