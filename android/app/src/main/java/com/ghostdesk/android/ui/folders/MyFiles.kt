package com.ghostdesk.android.ui.folders

import android.Manifest
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Build
import android.provider.Settings
import android.webkit.MimeTypeMap
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyListScope
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Folder
import androidx.compose.material.icons.outlined.PhoneAndroid
import androidx.compose.material.icons.outlined.SdCard
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.core.content.FileProvider
import androidx.lifecycle.compose.LifecycleResumeEffect
import com.ghostdesk.android.folders.FolderEntry
import com.ghostdesk.android.folders.LocalEntry
import com.ghostdesk.android.folders.LocalFiles
import com.ghostdesk.android.folders.ShareLevel
import com.ghostdesk.android.nearby.NEARBY_FILES_MAX
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState
import com.ghostdesk.android.ui.settings.SettingsCard
import com.ghostdesk.android.ui.shell.PageRow
import com.ghostdesk.android.ui.shell.RowLine
import java.io.File
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

private const val SEND_MAX = 64

/** What the page shows of the phone's files, also made up in screen tests. */
internal data class MyFilesState(
    val allowed: Boolean = true,
    /** The volumes and the usual folders, with their paths. */
    val volumes: List<Pair<String, String>> = emptyList(), val shortcuts: List<Pair<String, String>> = emptyList(),
    /** Empty at the start; then the folder that is open, and the volume it is in. */
    val path: String = "", val root: Pair<String, String>? = null,
    /** Null while it is read. */
    val entries: List<LocalEntry>? = emptyList(), val shown: Int = LocalFiles.PAGE,
    val selected: Set<String> = emptySet(), /** Path of a shared folder: how many devices see it. */ val shared: Map<String, Int> = emptyMap(),
    val problem: String? = null
)

internal class MyFilesActions(
    val allow: () -> Unit = {}, val open: (String) -> Unit = {}, val toggle: (String) -> Unit = {}, val clear: () -> Unit = {},
    val send: () -> Unit = {}, val share: () -> Unit = {}, val more: () -> Unit = {}
)

/** The phone's own files: look, send, share. Nothing is renamed or deleted here. */
@Composable
internal fun MyFiles(hidden: Boolean, onSend: (List<Uri>) -> Unit) {
    val context = LocalContext.current
    var allowed by remember { mutableStateOf(LocalFiles.hasPermission(context)) }
    var looks by remember { mutableIntStateOf(0) }
    var path by rememberSaveable { mutableStateOf("") }
    var selected by rememberSaveable { mutableStateOf(listOf<String>()) }
    var shown by rememberSaveable(path) { mutableIntStateOf(LocalFiles.PAGE) }
    var problem by remember { mutableStateOf<String?>(null) }
    var sharing by rememberSaveable { mutableStateOf<String?>(null) } // the id of the share whose sheet is open
    val shares by NearbyHub.folders.shares.collectAsState()

    // Android's own page has the switch, and it can be taken away there at any time.
    LifecycleResumeEffect(Unit) {
        allowed = LocalFiles.hasPermission(context)
        if (!allowed) path = ""
        looks++
        folderIo.launchRefresh()
        onPauseOrDispose {}
    }
    val asking = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) { allowed = LocalFiles.hasPermission(context) }
    val volumes by produceState(emptyList<Pair<String, String>>(), allowed, looks) {
        value = withContext(Dispatchers.IO) { LocalFiles.volumes(context).map { (name, dir) -> name to dir.path } }
    }
    val shortcuts by produceState(emptyList<Pair<String, String>>(), allowed, looks) {
        value = if (allowed) withContext(Dispatchers.IO) { LocalFiles.shortcuts().map { (name, dir) -> name to dir.path } } else emptyList()
    }
    val entries by produceState<List<LocalEntry>?>(null, path, hidden, looks) {
        value = null
        val list = if (path.isEmpty()) emptyList() else withContext(Dispatchers.IO) { LocalFiles.list(path, hidden) }
        if (list == null) problem = "This folder cannot be opened."
        value = list.orEmpty()
    }
    val root = volumes.filter { path == it.second || path.startsWith("${it.second}/") }.maxByOrNull { it.second.length }

    fun open(to: String) {
        problem = null
        selected = emptyList()
        path = to
    }
    BackHandler(enabled = selected.isNotEmpty() || path.isNotEmpty()) {
        if (selected.isNotEmpty()) selected = emptyList()
        else open(if (path == root?.second || root == null) "" else path.substringBeforeLast('/'))
    }

    val state = MyFilesState(
        allowed, volumes, shortcuts, path, root, entries, shown, selected.toSet(),
        shares.filter { it.available && it.share.path.startsWith("/") }.associate { it.share.path to it.share.devices.size }, problem
    )
    MyFilesView(state, MyFilesActions(
        allow = {
            if (Build.VERSION.SDK_INT >= 30) runCatching {
                context.startActivity(Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.fromParts("package", context.packageName, null)))
            }.recoverCatching { context.startActivity(Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION)) }
                .onFailure { problem = "Android has no page for this. Allow it in the settings of the app." }
            else asking.launch(arrayOf(Manifest.permission.READ_EXTERNAL_STORAGE, Manifest.permission.WRITE_EXTERNAL_STORAGE))
        },
        open = { to ->
            val entry = entries?.find { it.path == to }
            if (entry == null || entry.isDir) open(to) else if (!view(context, File(to))) problem = "No app can open this file."
        },
        toggle = { one -> selected = if (one in selected) selected - one else selected + one },
        clear = { selected = emptyList() },
        send = {
            onSend(selected.map { Uri.fromFile(File(it)) })
            selected = emptyList()
        },
        share = {
            val folder = selected.single()
            selected = emptyList()
            val there = shares.find { it.share.path == folder }
            if (there != null) sharing = there.share.id
            else folderIo.launchWork {
                // No device sees it before one is ticked, so that is asked at once.
                problem = NearbyHub.folders.add(shareName(File(folder).name), folder, ShareLevel.READ, emptyList())
                sharing = NearbyHub.folders.shares.value.find { it.share.path == folder }?.share?.id
            }
        },
        more = { shown += LocalFiles.PAGE }
    )) { SharesList(head = it) }
    SharingSheet(sharing) { sharing = null }
}

/** Opens a file in another app, which gets only this one. */
private fun view(context: Context, file: File): Boolean = runCatching {
    val own = LocalFiles.checked(file.path) ?: return false
    val link = FileProvider.getUriForFile(context, "${context.packageName}.fileprovider", own)
    val type = MimeTypeMap.getSingleton().getMimeTypeFromExtension(own.extension.lowercase()) ?: "*/*"
    context.startActivity(Intent(Intent.ACTION_VIEW).setDataAndType(link, type).addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION))
}.isSuccess

internal fun sharedWith(count: Int) = when (count) {
    0 -> "Shared with nobody yet"
    1 -> "Shared with 1 device"
    else -> "Shared with $count devices"
}

@Composable
internal fun MyFilesView(state: MyFilesState, actions: MyFilesActions, shares: @Composable (head: LazyListScope.() -> Unit) -> Unit) = Column(Modifier.fillMaxSize()) {
    if (state.problem != null) Text(
        state.problem, Modifier.padding(horizontal = 16.dp, vertical = 8.dp), style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.error
    )
    if (state.path.isEmpty()) return@Column shares { start(state, actions) }
    if (state.selected.isEmpty()) Crumbs(state, actions) else Row(
        Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()).padding(horizontal = 8.dp), verticalAlignment = Alignment.CenterVertically
    ) {
        val chosen = state.entries.orEmpty().filter { it.path in state.selected }
        Text("${state.selected.size} selected", Modifier.padding(horizontal = 8.dp), style = MaterialTheme.typography.titleSmall)
        if (chosen.isNotEmpty() && chosen.none { it.isDir }) TextButton(actions.send, Modifier.tvFocus().heightIn(min = 48.dp), enabled = chosen.size <= minOf(SEND_MAX, NEARBY_FILES_MAX)) { Text("Send") }
        if (chosen.singleOrNull()?.isDir == true) TextButton(actions.share, Modifier.tvFocus().heightIn(min = 48.dp)) { Text("Share folder") }
        TextButton(actions.clear, Modifier.tvFocus().heightIn(min = 48.dp)) { Text("Cancel") }
    }
    val entries = state.entries ?: return@Column
    if (entries.isEmpty()) return@Column Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
        GhostState(GhostMood.CALM, "Nothing here", "This folder is empty.", Modifier.padding(24.dp))
    }
    LazyColumn(Modifier.fillMaxSize()) {
        items(entries.take(state.shown), key = { it.path }) { entry ->
            Box(Modifier.tvFocus()) {
                EntryRow(
                    FolderEntry(entry.name, entry.isDir, entry.size, entry.mtime / 1000), entry.path in state.selected, state.selected.isNotEmpty(),
                    onClick = { if (state.selected.isEmpty()) actions.open(entry.path) else actions.toggle(entry.path) },
                    onLongClick = { actions.toggle(entry.path) }, onDownload = null, onRename = null, onDelete = null,
                    note = state.shared[entry.path]?.let(::sharedWith)
                )
            }
        }
        if (entries.size > state.shown) item { TextButton(actions.more, Modifier.tvFocus().heightIn(min = 48.dp)) { Text("Show more") } }
    }
}

/** Above the folders that are shared, in the same list. */
private fun LazyListScope.start(state: MyFilesState, actions: MyFilesActions) {
    if (!state.allowed) item {
        SettingsCard {
            Column(Modifier.padding(vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text("Your files, in one place", style = MaterialTheme.typography.titleMedium)
                Text(
                    "Lightsout can show your folders so that you can send files and share folders from here. Nothing is shared until you choose it.",
                    style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant
                )
                Button(actions.allow, Modifier.fillMaxWidth().tvFocus().heightIn(min = 48.dp), shape = MaterialTheme.shapes.small) { Text("Show my files") }
            }
        }
    } else {
        items(state.volumes, key = { "v:${it.second}" }) { (name, path) ->
            PageRow(if (name == "This phone") Icons.Outlined.PhoneAndroid else Icons.Outlined.SdCard, name, { actions.open(path) }) { RowLine("All folders") }
        }
        items(state.shortcuts, key = { "s:${it.second}" }) { (name, path) ->
            PageRow(Icons.Outlined.Folder, name, { actions.open(path) }) { state.shared[path]?.let { RowLine(sharedWith(it)) } }
        }
    }
}

/** The way from the volume to the folder that is open; each part leads there. */
@Composable
private fun Crumbs(state: MyFilesState, actions: MyFilesActions) = Row(Modifier.fillMaxWidth().horizontalScroll(rememberScrollState(Int.MAX_VALUE))) {
    TextButton({ actions.open("") }, Modifier.tvFocus()) { Text("My files") }
    val (name, root) = state.root ?: return@Row
    TextButton({ actions.open(root) }, Modifier.tvFocus()) { Text(name) }
    val parts = state.path.removePrefix(root).split('/').filter { it.isNotEmpty() }
    parts.forEachIndexed { i, part -> TextButton({ actions.open(root + "/" + parts.take(i + 1).joinToString("/")) }, Modifier.tvFocus()) { Text(shownText(part)) } }
}
