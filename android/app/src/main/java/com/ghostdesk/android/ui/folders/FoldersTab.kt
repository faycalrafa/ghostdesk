package com.ghostdesk.android.ui.folders

import android.net.Uri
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
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.MoreVert
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.folders.SharedBy
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState
import com.ghostdesk.android.ui.hub.deviceIcon
import com.ghostdesk.android.ui.shell.PageBar
import com.ghostdesk.android.ui.shell.PageRow
import com.ghostdesk.android.ui.shell.RowLine
import com.ghostdesk.android.ui.shell.Segments
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext

/** Folders both ways: what this phone has and shares, and who shares folders with it. */
@Composable
internal fun FoldersTab(onSend: (List<Uri>) -> Unit, onOpenDevice: (String) -> Unit) {
    val devices by NearbyHub.devices.collectAsState()
    val paired by NearbyHub.pairedDevices.collectAsState()
    val friends by NearbyHub.friends.collectAsState()
    val look = NearbyHub.folders.look
    val shared by look.shared.collectAsState()
    val looking by look.looking.collectAsState()
    var hidden by rememberSaveable { mutableStateOf(false) }
    // While this page is open, and again when a device comes or goes.
    LaunchedEffect(devices.map { it.id }, paired, friends) {
        while (true) {
            val known = (paired.map { it.id } + friends.map { it.id }).toSet()
            withContext(Dispatchers.IO) { look.look(devices, known) }
            delay(LOOK_MS)
        }
    }
    val people = friends.associate { it.id to it.user.ifEmpty { it.name } }
    FoldersFrame(hidden, { hidden = it }, { MyFiles(hidden, onSend) }) { SharedWithMe(shared, people, looking, onOpenDevice) }
}

private const val LOOK_MS = 5_000L // each device is asked once a minute at most
private const val SLOW_MS = 300L

@Composable
internal fun FoldersFrame(hidden: Boolean, onHidden: (Boolean) -> Unit, mine: @Composable () -> Unit, theirs: @Composable () -> Unit) {
    var others by rememberSaveable { mutableStateOf(false) }
    var menu by remember { mutableStateOf(false) }
    Scaffold(containerColor = MaterialTheme.colorScheme.background, topBar = {
        PageBar("Folders") {
            if (!others) {
                IconButton({ menu = true }, Modifier.tvFocus()) { Icon(Icons.Outlined.MoreVert, contentDescription = "More") }
                DropdownMenu(menu, { menu = false }, containerColor = MaterialTheme.colorScheme.surfaceContainerHigh) {
                    DropdownMenuItem({ Text(if (hidden) "Hide hidden files" else "Show hidden files") }, { menu = false; onHidden(!hidden) }, Modifier.tvFocus())
                }
            }
        }
    }) { padding ->
        Column(Modifier.fillMaxSize().padding(padding)) {
            Segments(
                listOf("My files", "Shared with me"), if (others) 1 else 0, Modifier.padding(start = 16.dp, end = 16.dp, top = 12.dp)
            ) { others = it == 1 }
            Box(Modifier.weight(1f)) { if (others) theirs() else mine() }
        }
    }
}

/** Only who shares a folder; one that is away now stays, dimmed. [people]: a friend's device and the friend's name. */
@Composable
internal fun SharedWithMe(shared: List<SharedBy>, people: Map<String, String>, looking: Boolean, onOpen: (String) -> Unit) {
    if (shared.isEmpty()) {
        var slow by remember { mutableStateOf(false) }
        LaunchedEffect(looking) {
            delay(SLOW_MS)
            slow = true
        }
        if (looking && !slow) return
        Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
            val modifier = Modifier.verticalScroll(rememberScrollState()).padding(24.dp)
            if (looking) GhostState(GhostMood.SEARCHING, "Looking for shared folders", "Your devices and friends in reach are asked.", modifier)
            else GhostState(
                GhostMood.CALM, "Nobody shares a folder with you yet", "When one of your devices or a friend shares a folder, it stands here.", modifier
            )
        }
        return
    }
    LazyColumn(Modifier.fillMaxSize(), contentPadding = PaddingValues(16.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
        items(shared, key = { it.id }) { by ->
            val name = nearbyPlain(by.name)
            PageRow(deviceIcon(by.type), people[by.id]?.let { "$name · ${nearbyPlain(it)}" } ?: name, if (by.online) ({ onOpen(by.id) }) else null) {
                RowLine(if (by.online) by.folders.joinToString(", ", transform = ::shownText) else "Offline")
            }
        }
    }
}
