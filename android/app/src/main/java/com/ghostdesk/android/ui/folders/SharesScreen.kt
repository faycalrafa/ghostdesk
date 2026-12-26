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
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material3.Button
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.folders.DocumentsTree
import com.ghostdesk.android.folders.FolderShare
import com.ghostdesk.android.folders.ShareLevel
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.ltr
import com.ghostdesk.android.theme.panelEdge
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState
import kotlinx.coroutines.launch

private const val NAME_POINTS = 48 // of a share

/** What Android calls the chosen folder. Asks another app. */
private fun folderName(context: Context, tree: Uri): String {
    val name = runCatching {
        val root = DocumentsContract.buildDocumentUriUsingTree(tree, DocumentsContract.getTreeDocumentId(tree))
        context.contentResolver.query(root, arrayOf(Document.COLUMN_DISPLAY_NAME), null, null, null)
            ?.use { if (it.moveToFirst()) it.getString(0) else null }
    }.getOrNull().orEmpty().let(::shownText)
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

/** "Folders I share": the folders of this phone and who may see them. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun SharesScreen(onBack: (() -> Unit)?) {
    val context = LocalContext.current.applicationContext
    val shares by NearbyHub.folders.shares.collectAsState()
    val paired by NearbyHub.pairedDevices.collectAsState()
    val friends by NearbyHub.friends.collectAsState()
    val devices = (paired.map { it.id to it.name } + friends.map { it.id to it.name }).distinctBy { it.first }
        .sortedBy { it.second.lowercase() }
    var problem by remember { mutableStateOf<String?>(null) }

    fun work(action: () -> String?) {
        problem = null
        folderIo.launch { problem = action() }
    }
    LaunchedEffect(Unit) { folderIo.launch { NearbyHub.folders.refresh() } }
    val chooser = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { tree ->
        if (tree != null) work { shareFolder(context, tree) }
    }
    fun choose() {
        runCatching { chooser.launch(null) }.onFailure { problem = "No app can choose a folder." }
    }

    Scaffold(
        containerColor = MaterialTheme.colorScheme.background,
        topBar = {
            TopAppBar(
                modifier = Modifier.panelEdge(atTop = false),
                colors = TopAppBarDefaults.topAppBarColors(containerColor = MaterialTheme.colorScheme.surface),
                title = { Text("Folders I share", style = MaterialTheme.typography.titleLarge) },
                navigationIcon = {
                    if (onBack != null) IconButton(onClick = onBack) { Icon(Icons.AutoMirrored.Outlined.ArrowBack, contentDescription = "Back") }
                }
            )
        }
    ) { padding ->
        LazyColumn(
            Modifier.fillMaxSize().padding(padding), contentPadding = PaddingValues(16.dp),
            verticalArrangement = Arrangement.spacedBy(16.dp)
        ) {
            item { Button(onClick = ::choose, shape = MaterialTheme.shapes.small) { Text("Share a folder") } }
            problem?.let { item { Text(it, color = MaterialTheme.colorScheme.error) } }
            if (shares.isEmpty()) item {
                Box(Modifier.fillMaxWidth(), contentAlignment = Alignment.Center) {
                    GhostState(GhostMood.CALM, "Folders I share", "You share no folder yet.", Modifier.padding(24.dp))
                }
            }
            items(shares, key = { it.share.id }) { item -> ShareItem(item, devices, ::work) }
        }
    }
}

@Composable
private fun ShareItem(item: FolderShare, devices: List<Pair<String, String>>, work: (() -> String?) -> Unit) {
    val share = item.share
    val id = share.id
    // The folder's address as its provider writes it, which is readable.
    val where = remember(share.path) {
        runCatching { DocumentsContract.getTreeDocumentId(Uri.parse(share.path)) }.getOrDefault(share.path)
    }
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Text(shownText(share.name), style = MaterialTheme.typography.titleMedium, color = MaterialTheme.colorScheme.onSurface)
        Text(where, style = CodeTextStyle.ltr(), color = MaterialTheme.colorScheme.onSurfaceVariant)
        if (!item.available) Text("Not available any more", color = MaterialTheme.colorScheme.error)
        LevelChoice(share.level) { level -> work { NearbyHub.folders.edit(id, level = level) } }
        DeviceSwitches(devices, share.devices) { next -> work { NearbyHub.folders.edit(id, devices = next) } }
        OutlinedButton(onClick = { work { NearbyHub.folders.remove(id) } }, shape = MaterialTheme.shapes.small) {
            Text("Stop sharing")
        }
        HorizontalDivider()
    }
}
