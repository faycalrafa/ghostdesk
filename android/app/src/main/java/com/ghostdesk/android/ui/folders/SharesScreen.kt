package com.ghostdesk.android.ui.folders

import android.content.Context
import android.net.Uri
import android.provider.DocumentsContract
import android.provider.DocumentsContract.Document
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyListScope
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.CreateNewFolder
import androidx.compose.material.icons.outlined.Folder
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Icon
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
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.folders.DocumentsTree
import com.ghostdesk.android.folders.FolderShare
import com.ghostdesk.android.folders.Share
import com.ghostdesk.android.folders.ShareLevel
import com.ghostdesk.android.folders.readablePath
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.theme.tvPadding
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState
import com.ghostdesk.android.ui.shell.PageBar
import com.ghostdesk.android.ui.shell.PageRow
import com.ghostdesk.android.ui.shell.RowLine
import kotlinx.coroutines.launch

private const val NAME_POINTS = 48 // of a share

/** What Android calls the chosen folder. Asks another app. */
private fun folderName(context: Context, tree: Uri): String {
    val name = runCatching {
        val root = DocumentsContract.buildDocumentUriUsingTree(tree, DocumentsContract.getTreeDocumentId(tree))
        context.contentResolver.query(root, arrayOf(Document.COLUMN_DISPLAY_NAME), null, null, null)
            ?.use { if (it.moveToFirst()) it.getString(0) else null }
    }.getOrNull().orEmpty().let(::shownText)
    return shareName(name)
}

/** At most what a share may be called. */
internal fun shareName(folder: String): String {
    val name = shownText(folder)
    if (name.isEmpty()) return "Folder"
    return name.substring(0, name.offsetByCodePoints(0, minOf(NAME_POINTS, name.codePointCount(0, name.length))))
}

/** Seen by no device until one is ticked. Returns what is wrong. */
private fun shareFolder(context: Context, tree: Uri): String? {
    if (runCatching { DocumentsTree.keep(context, tree) }.isFailure) return "That folder cannot be shared."
    val path = tree.toString()
    val problem = NearbyHub.folders.add(folderName(context, tree), path, ShareLevel.READ, emptyList())
    if (problem != null && NearbyHub.folders.shares.value.none { it.share.path == path }) DocumentsTree.release(context, path)
    return problem
}

/** What this phone shares, as a page of its own: on a TV. */
@Composable
fun SharesScreen(onBack: () -> Unit) = Scaffold(
    Modifier.tvPadding(), containerColor = MaterialTheme.colorScheme.background, topBar = { PageBar("Folders I share", onBack) }
) { padding -> SharesList(Modifier.padding(padding)) }

/** The folders of this phone and who may see them. */
@Composable
internal fun SharesList(modifier: Modifier = Modifier, head: (LazyListScope.() -> Unit)? = null) {
    val context = LocalContext.current.applicationContext
    val shares by NearbyHub.folders.shares.collectAsState()
    val devices = shareDevices()
    var problem by remember { mutableStateOf<String?>(null) }
    var shown by rememberSaveable { mutableStateOf<String?>(null) }

    fun work(action: () -> String?) {
        problem = null
        folderIo.launch { problem = action() }
    }
    LaunchedEffect(Unit) { folderIo.launch { NearbyHub.folders.refresh() } }
    val chooser = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { tree ->
        if (tree != null) work {
            shareFolder(context, tree).also { wrong ->
                // No device sees it before one is ticked, so that is asked at once.
                if (wrong == null) shown = NearbyHub.folders.shares.value.find { it.share.path == tree.toString() }?.share?.id
            }
        }
    }
    SharesView(shares, devices, problem, { runCatching { chooser.launch(null) }.onFailure { problem = "No app can choose a folder." } }, { shown = it }, modifier, head)
    SharingSheet(shown) { shown = null }
}

/** The devices of the owner and the friends, by name. */
@Composable
private fun shareDevices(): List<Pair<String, String>> {
    val paired by NearbyHub.pairedDevices.collectAsState()
    val friends by NearbyHub.friends.collectAsState()
    return (paired.map { it.id to it.name } + friends.map { it.id to it.name }).distinctBy { it.first }.sortedBy { it.second.lowercase() }
}

/** The sheet of the share [id], when there is one. */
@Composable
internal fun SharingSheet(id: String?, onDismiss: () -> Unit) {
    val shares by NearbyHub.folders.shares.collectAsState()
    val devices = shareDevices()
    var problem by remember(id) { mutableStateOf<String?>(null) }
    val item = shares.find { it.share.id == id } ?: return
    fun work(action: () -> String?) {
        problem = null
        folderIo.launch { problem = action() }
    }
    ShareSheet(
        item, devices, problem,
        onLevel = { level -> work { NearbyHub.folders.edit(item.share.id, level = level) } },
        onDevices = { next -> work { NearbyHub.folders.edit(item.share.id, devices = next) } },
        onStop = {
            onDismiss()
            work { NearbyHub.folders.remove(item.share.id) }
        },
        onDismiss = onDismiss
    )
}

@Composable
internal fun SharesView(
    shares: List<FolderShare>, devices: List<Pair<String, String>>, problem: String?, onShare: () -> Unit, onOpen: (String) -> Unit,
    modifier: Modifier = Modifier, head: (LazyListScope.() -> Unit)? = null
) {
    val wrong: @Composable () -> Unit = {
        if (problem != null) Text(
            problem, style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.error,
            modifier = Modifier.semantics { liveRegion = LiveRegionMode.Polite }
        )
    }
    if (shares.isEmpty() && head == null) {
        Box(modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
            GhostState(
                GhostMood.CALM, "You share no folder yet", "Choose one, and which of your devices and friends may open it.",
                Modifier.verticalScroll(rememberScrollState()).padding(24.dp)
            ) {
                Column(horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(12.dp)) {
                    ShareButton(Modifier, onShare)
                    wrong()
                }
            }
        }
        return
    }
    LazyColumn(modifier.fillMaxSize(), contentPadding = PaddingValues(16.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
        if (head != null) {
            head()
            item {
                Text(
                    "Shared by me", Modifier.padding(start = 4.dp, top = 8.dp).semantics { heading() },
                    style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
        }
        item { ShareButton(Modifier.fillMaxWidth().padding(bottom = 6.dp), onShare, main = head == null) }
        if (shares.isEmpty()) item { RowLine("You share no folder yet") }
        if (problem != null) item { wrong() }
        items(shares, key = { it.share.id }) { item -> ShareRow(item, devices) { onOpen(item.share.id) } }
    }
}

@Composable
private fun ShareButton(modifier: Modifier, onClick: () -> Unit, main: Boolean = true) =
    Button(
        onClick, modifier.tvFocus().heightIn(min = 48.dp), shape = MaterialTheme.shapes.small, border = if (main) null else hairlineBorder(),
        colors = if (main) ButtonDefaults.buttonColors()
        else ButtonDefaults.buttonColors(containerColor = MaterialTheme.colorScheme.surfaceContainerHigh, contentColor = MaterialTheme.colorScheme.onSurface)
    ) {
        Icon(Icons.Outlined.CreateNewFolder, contentDescription = null, modifier = Modifier.size(20.dp))
        Spacer(Modifier.width(8.dp))
        Text("Choose a folder", style = MaterialTheme.typography.labelLarge)
    }

@Composable
private fun ShareRow(item: FolderShare, devices: List<Pair<String, String>>, onOpen: () -> Unit) {
    val share = item.share
    val tokens = LocalAppTokens.current
    PageRow(Icons.Outlined.Folder, shownText(share.name), onOpen) {
        RowLine(sharePlace(share))
        val seen = devices.count { it.first in share.devices }
        if (!item.available) RowLine("Not available any more", tokens.danger)
        else RowLine("${levelWord(share.level)} · ${seenBy(seen)}", if (seen == 0) tokens.warning else MaterialTheme.colorScheme.onSurfaceVariant)
    }
}

internal fun seenBy(count: Int): String = when (count) {
    0 -> "nobody yet"
    1 -> "1 device"
    else -> "$count devices"
}

@Composable
internal fun sharePlace(share: Share): String = remember(share.path) {
    val name = shownText(share.name)
    if (share.path.startsWith("/")) shownText(share.path.substringAfter("/storage/emulated/0/").removePrefix("/storage/"))
    else runCatching {
        val tree = Uri.parse(share.path)
        shownText(readablePath(tree.authority, DocumentsContract.getTreeDocumentId(tree), name))
    }.getOrDefault(name)
}
