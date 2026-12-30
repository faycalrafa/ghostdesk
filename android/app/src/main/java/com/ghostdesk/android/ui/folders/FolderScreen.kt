package com.ghostdesk.android.ui.folders

import android.app.DownloadManager
import android.content.Intent
import android.net.Uri
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material.icons.outlined.FolderShared
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.ListItem
import androidx.compose.material3.ListItemDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.folders.FolderEntry
import com.ghostdesk.android.folders.FolderMove
import com.ghostdesk.android.folders.FolderOffer
import com.ghostdesk.android.folders.FolderTransfer
import com.ghostdesk.android.folders.FolderView
import com.ghostdesk.android.folders.FolderVisitState
import com.ghostdesk.android.folders.ShareLevel
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.nearby.nearbySources
import com.ghostdesk.android.theme.panelEdge
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.theme.tvPadding
import com.ghostdesk.android.tv.LocalTv
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState
import java.text.Collator
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch

private const val SLOW_MS = 300L // loading that takes longer shows the ghost
private const val WIDE_DP = 840

/** Whether a folder screen is up, so that leaving during a transfer closes the connection after it. */
private var folderShown = false

private fun FolderView.moving() = transfer?.state == FolderMove.RUNNING

private fun join(dir: String, name: String) = if (dir.isEmpty()) name else "$dir/$name"

/** The shared folders of another device. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun FolderScreen(id: String, onBack: () -> Unit) {
    val context = LocalContext.current.applicationContext
    val tv = LocalTv.current
    val visit = NearbyHub.folders.visit
    val view by visit.state.collectAsState()
    val devices by NearbyHub.devices.collectAsState()
    val paired by NearbyHub.pairedDevices.collectAsState()
    val friends by NearbyHub.friends.collectAsState()
    val device = devices.find { it.id == id }
    val title = nearbyPlain(
        paired.find { it.id == id }?.name ?: friends.find { it.id == id }?.name ?: device?.name.orEmpty()
    )

    val here = view.device == id
    val other = !here && view.moving()
    val open = here && view.state == FolderVisitState.OPEN
    var home by rememberSaveable { mutableStateOf(false) } // the shares, not the folder last listed
    val share = if (open && !home) view.shares.find { it.id == view.share } else null
    val path = if (share == null) "" else view.path
    val mayAdd = share != null && share.level >= ShareLevel.ADD
    val mayChange = share?.level == ShareLevel.FULL
    val entries = remember(view.entries, share?.id) {
        val names = Collator.getInstance()
        if (share == null) emptyList()
        else view.entries.sortedWith(compareByDescending<FolderEntry> { it.dir }.thenBy(names) { it.name })
    }

    var message by remember { mutableStateOf("") }
    var selected by rememberSaveable { mutableStateOf(listOf<String>()) }
    val chosen = entries.filter { it.name in selected }
    var naming by remember { mutableStateOf<FolderEntry?>(null) }
    var making by remember { mutableStateOf(false) }
    var deleting by remember { mutableStateOf(listOf<FolderEntry>()) }
    // Files still to download and entries still to delete, one at a time, in the folder they were chosen in.
    var downloads by rememberSaveable { mutableStateOf(listOf<String>()) }
    var removals by rememberSaveable { mutableStateOf(listOf<String>()) } // "d" or "f", then the name
    var jobShare by rememberSaveable { mutableStateOf("") }
    var jobPath by rememberSaveable { mutableStateOf("") }
    var pick by rememberSaveable { mutableStateOf(listOf<String>()) } // the share and path an upload was chosen for

    fun work(action: () -> Unit) {
        folderIo.launch { action() }
    }

    fun browse() {
        message = ""
        home = false
        val to = device
        if (to == null) message = "$title is not nearby"
        else work { visit.browse(to)?.let { message = it } }
    }

    fun list(shareId: String, to: String, more: Boolean = false) {
        message = ""
        home = false
        if (!more) selected = emptyList()
        work { visit.list(shareId, to, more) }
    }

    LaunchedEffect(id, device != null, other) {
        val now = visit.state.value
        if (!other && (now.device != id || now.state == FolderVisitState.CLOSED || now.state == FolderVisitState.NONE)) browse()
    }
    DisposableEffect(Unit) {
        folderShown = true
        onDispose { folderShown = false }
    }
    LaunchedEffect(share?.id, path) {
        selected = emptyList()
        naming = null
        making = false
        deleting = emptyList()
    }
    // Both follow the state itself: the collected one is a frame late, and would send the next too early.
    LaunchedEffect(downloads.isNotEmpty()) {
        while (downloads.isNotEmpty()) {
            visit.state.first { !it.moving() }
            if (!visit.get(jobShare, join(jobPath, downloads.first()))) {
                downloads = emptyList()
                break
            }
            downloads = downloads.drop(1)
            if (visit.state.first { !it.moving() }.transfer?.state != FolderMove.DONE) downloads = emptyList()
        }
    }
    LaunchedEffect(removals.isNotEmpty()) {
        var sent = false
        while (removals.isNotEmpty()) {
            val now = visit.state.first { it.state != FolderVisitState.OPEN || !it.busy && !it.loading }
            val moved = now.state != FolderVisitState.OPEN || now.share != jobShare || now.path != jobPath
            val next = removals.first()
            if (moved || sent && now.note.isNotEmpty() ||
                !visit.delete(jobShare, join(jobPath, next.drop(1)), recursive = next.startsWith("d"))
            ) {
                removals = emptyList()
                break
            }
            sent = true
            removals = removals.drop(1)
        }
    }

    val picker = rememberLauncherForActivityResult(ActivityResultContracts.OpenMultipleDocuments()) { uris ->
        val (to, folder) = pick.takeIf { it.size == 2 } ?: return@rememberLauncherForActivityResult
        pick = emptyList()
        if (uris.isEmpty()) return@rememberLauncherForActivityResult
        message = ""
        work {
            // Only to the device they were chosen for.
            val files = runCatching { nearbySources(context, uris).map { it.first } }.getOrNull()
            val now = visit.state.value
            if (files == null) message = "A chosen file cannot be read."
            else if (now.device != id || now.state != FolderVisitState.OPEN) message = "The connection ended."
            else if (!visit.put(to, folder, files)) message = "Send at most 64 files, one transfer at a time."
        }
    }

    fun leave() {
        if (view.moving() && here) {
            folderIo.launch {
                visit.state.first { !it.moving() }
                if (!folderShown && visit.state.value.device == id) visit.close()
            }
        } else if (here) {
            work { visit.close() }
        }
        onBack()
    }

    fun back() {
        when {
            selected.isNotEmpty() -> selected = emptyList()
            path.isNotEmpty() -> list(share!!.id, path.substringBeforeLast('/', ""))
            share != null -> home = true
            else -> leave()
        }
    }
    BackHandler { back() }

    fun download(names: List<String>) {
        jobShare = view.share
        jobPath = view.path
        selected = emptyList()
        downloads = names
    }

    fun toggle(name: String) {
        selected = if (name in selected) selected - name else selected + name
    }

    Scaffold(
        modifier = Modifier.tvPadding(),
        containerColor = MaterialTheme.colorScheme.background,
        topBar = {
            TopAppBar(
                modifier = Modifier.panelEdge(atTop = false),
                colors = TopAppBarDefaults.topAppBarColors(containerColor = MaterialTheme.colorScheme.surface),
                title = { Text("Shared folders · $title", style = MaterialTheme.typography.titleMedium) },
                navigationIcon = {
                    IconButton(onClick = ::back, modifier = Modifier.tvFocus()) { Icon(Icons.AutoMirrored.Outlined.ArrowBack, contentDescription = "Back") }
                }
            )
        }
    ) { padding ->
        BoxWithConstraints(Modifier.fillMaxSize().padding(padding)) {
            // Wide enough for the shared folders beside what one holds.
            val wide = maxWidth >= WIDE_DP.dp && open && view.shares.isNotEmpty()
            Row(Modifier.fillMaxSize()) {
                if (wide) SharePane(view.shares, share?.id) { list(it, "") }
                Column(Modifier.weight(1f).fillMaxHeight()) {
                    view.transfer?.takeIf { here }?.let { move ->
                        TransferLine(
                            move, onCancel = { downloads = emptyList(); work { visit.cancel() } },
                            onOpen = {
                                runCatching {
                                    context.startActivity(Intent(DownloadManager.ACTION_VIEW_DOWNLOADS).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
                                }.onFailure { message = "No app can show the Downloads folder" }
                            }
                        )
                    }
                    if (share != null) Row(Modifier.fillMaxWidth().horizontalScroll(rememberScrollState())) {
                        TextButton(modifier = Modifier.tvFocus(), onClick = { home = true }) { Text("Shared folders") }
                        TextButton(modifier = Modifier.tvFocus(), onClick = { list(share.id, "") }) { Text(shownText(share.name)) }
                        val parts = if (path.isEmpty()) emptyList() else path.split('/')
                        parts.forEachIndexed { i, part ->
                            TextButton(modifier = Modifier.tvFocus(), onClick = { list(share.id, parts.take(i + 1).joinToString("/")) }) { Text(shownText(part)) }
                        }
                    }
                    val closed = !other && here && view.state == FolderVisitState.CLOSED
                    val note = when {
                        other -> "Wait until the transfer with the other device has finished."
                        message.isNotEmpty() -> message
                        closed && view.why == "unpaired" -> "That device does not let this phone in."
                        closed -> "The connection ended."
                        share != null && view.note == "old" -> "Update the app on $title."
                        share != null && view.note == "busy" && !view.moving() -> "Something is being cast already."
                        share != null && view.note.isNotEmpty() -> folderWhy(view.note)
                        else -> ""
                    }
                    if (note.isNotEmpty()) Text(note, Modifier.padding(horizontal = 16.dp, vertical = 8.dp))
                    Row(Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()).padding(horizontal = 8.dp)) {
                        if (!other && !open && view.state != FolderVisitState.OPENING) TextButton(modifier = Modifier.tvFocus(), onClick = ::browse) { Text("Try again") }
                        if (chosen.isEmpty()) {
                            if (mayAdd) {
                                TextButton(
                                    modifier = Modifier.tvFocus(),
                                    enabled = !view.moving(),
                                    onClick = {
                                        pick = listOf(view.share, view.path)
                                        runCatching { picker.launch(arrayOf("*/*")) }.onFailure { message = "No app can choose files." }
                                    }
                                ) { Text("Upload") }
                                TextButton(modifier = Modifier.tvFocus(), onClick = { making = true }) { Text("New folder") }
                            }
                        } else {
                            val files = chosen.filterNot { it.dir }
                            if (files.isNotEmpty()) {
                                TextButton(modifier = Modifier.tvFocus(), enabled = !view.moving(), onClick = { download(files.map { it.name }) }) {
                                    Text("Download (${files.size})")
                                }
                            }
                            if (mayChange) TextButton(modifier = Modifier.tvFocus(), onClick = { deleting = chosen }) { Text("Delete selected (${chosen.size})") }
                            TextButton(modifier = Modifier.tvFocus(), onClick = { selected = emptyList() }) { Text("Cancel") }
                        }
                    }
                    val loading = !other && (here && view.state == FolderVisitState.OPENING || share != null && view.loading)
                    var slow by remember { mutableStateOf(false) }
                    LaunchedEffect(loading) {
                        slow = false
                        if (loading) {
                            delay(SLOW_MS)
                            slow = true
                        }
                    }
                    val none = open && share == null && view.shares.isEmpty()
                    val empty = share != null && entries.isEmpty() && view.note.isEmpty()
                    if (loading && slow && entries.isEmpty() || !loading && (none || empty || wide && share == null)) {
                        Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
                            val text = when {
                                loading && view.state == FolderVisitState.OPENING -> "Connecting…"
                                loading -> "Loading…"
                                none -> "Nothing is shared with this phone."
                                wide && share == null -> "Choose a folder."
                                else -> "This folder is empty."
                            }
                            GhostState(if (loading) GhostMood.SEARCHING else GhostMood.CALM, "Shared folders", text, Modifier.padding(24.dp))
                        }
                    } else LazyColumn(Modifier.fillMaxSize()) {
                        if (open && share == null) items(view.shares, key = { it.id }) { offer ->
                            ListItem(
                                modifier = Modifier.tvFocus().clickable { list(offer.id, "") },
                                leadingContent = { Icon(Icons.Outlined.FolderShared, contentDescription = null) },
                                headlineContent = { Text(shownText(offer.name)) },
                                supportingContent = { Text(levelWord(offer.level)) }
                            )
                        }
                        if (share != null) items(entries) { entry ->
                            val selectable = !entry.dir || mayChange
                            val play: (() -> Unit)? = if (!tv || entry.dir || !playable(entry.name)) null else ({
                                val from = share.id
                                val file = join(path, entry.name)
                                work { visit.play(from, file) }
                            })
                            Box(Modifier.tvFocus()) {
                                EntryRow(
                                    entry, selected = entry.name in selected, selecting = chosen.isNotEmpty(),
                                    onClick = {
                                        if (chosen.isNotEmpty()) {
                                            if (selectable) toggle(entry.name)
                                        } else if (entry.dir) {
                                            list(share.id, join(path, entry.name))
                                        } else {
                                            play?.invoke()
                                        }
                                    },
                                    onLongClick = if (selectable) ({ toggle(entry.name) }) else null,
                                    onDownload = if (entry.dir || view.moving()) null else ({ download(listOf(entry.name)) }),
                                    onRename = if (mayChange) ({ naming = entry }) else null,
                                    onDelete = if (mayChange) ({ deleting = listOf(entry) }) else null,
                                    onPlay = play
                                )
                            }
                        }
                        if (share != null && view.more) item {
                            TextButton(modifier = Modifier.tvFocus(), enabled = !view.loading, onClick = { list(share.id, path, more = true) }) { Text("Show more") }
                        }
                    }
                }
            }
        }
    }

    naming?.let { entry ->
        NameDialog("Rename", entry.name, onDismiss = { naming = null }, onName = { name ->
            val from = view.share
            val folder = view.path
            work { visit.rename(from, join(folder, entry.name), join(folder, name)) }
        })
    }
    if (making) {
        NameDialog("New folder", "", onDismiss = { making = false }, onName = { name ->
            val to = view.share
            val folder = view.path
            work { visit.mkdir(to, join(folder, name)) }
        })
    }
    if (deleting.isNotEmpty()) {
        DeleteDialog(deleting, onDismiss = { deleting = emptyList() }, onDelete = {
            jobShare = view.share
            jobPath = view.path
            selected = emptyList()
            removals = deleting.map { (if (it.dir) "d" else "f") + it.name }
        })
    }
}

@Composable
private fun SharePane(shares: List<FolderOffer>, chosen: String?, onOpen: (String) -> Unit) {
    LazyColumn(Modifier.width(280.dp).fillMaxHeight()) {
        items(shares, key = { it.id }) { offer ->
            ListItem(
                modifier = Modifier.tvFocus().selectable(offer.id == chosen) { onOpen(offer.id) },
                colors = if (offer.id == chosen) ListItemDefaults.colors(containerColor = MaterialTheme.colorScheme.surfaceContainerHigh)
                else ListItemDefaults.colors(),
                leadingContent = { Icon(Icons.Outlined.FolderShared, contentDescription = null) },
                headlineContent = { Text(shownText(offer.name)) },
                supportingContent = { Text(levelWord(offer.level)) }
            )
        }
    }
}

@Composable
private fun TransferLine(move: FolderTransfer, onCancel: () -> Unit, onOpen: () -> Unit) {
    val name = shownText(move.name)
    Column(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
        when (move.state) {
            FolderMove.RUNNING -> {
                Text(if (move.put) "Sending $name" else "Downloading $name")
                LinearProgressIndicator(
                    progress = { if (move.size > 0) (move.done.toFloat() / move.size).coerceIn(0f, 1f) else 0f },
                    modifier = Modifier.fillMaxWidth()
                )
                if (move.left > 0) Text("${move.left} more to send", style = MaterialTheme.typography.bodySmall)
                TextButton(modifier = Modifier.tvFocus(), onClick = onCancel) { Text("Cancel") }
            }
            FolderMove.DONE -> {
                Text(if (move.put) "$name was sent." else "$name is in Downloads.")
                if (!move.put) TextButton(modifier = Modifier.tvFocus(), onClick = onOpen) { Text("Open") }
            }
            FolderMove.FAILED -> Text("$name: ${folderWhy(move.why)}")
            FolderMove.CANCELLED -> Text("Transfer cancelled.")
        }
    }
}
