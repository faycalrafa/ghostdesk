package com.ghostdesk.android.ui.transfers

import android.content.Context
import android.content.Intent
import android.net.Uri
import android.webkit.MimeTypeMap
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.MoreVert
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.core.content.FileProvider
import com.ghostdesk.android.chat.pauseFetch
import com.ghostdesk.android.chat.pauseSend
import com.ghostdesk.android.chat.resumeFetch
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.theme.tvPadding
import com.ghostdesk.android.transfers.TransferEntry
import com.ghostdesk.android.ui.folders.folderIo
import com.ghostdesk.android.ui.folders.launchWork
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState
import com.ghostdesk.android.ui.shell.PageBar
import java.io.File

/** What the buttons of a transfer ask for. */
internal enum class TransferAct { PAUSE, RESUME, CANCEL, AGAIN, REMOVE }

/** What an entry can do now. A file that others fetch from here is theirs to end; a folder transfer cannot pause. */
internal fun transferActs(entry: TransferEntry): Set<TransferAct> {
    val theirs = entry.kind == "chat" && entry.out
    return buildSet {
        if (entry.active) {
            if (entry.kind != "folder") {
                if (entry.state == "paused") { if (entry.by == "me") add(TransferAct.RESUME) } else add(TransferAct.PAUSE)
            }
            if (!theirs) add(TransferAct.CANCEL)
        } else {
            // What came by `Send files` only its sender has; an upload into a folder has to be chosen again.
            val again = when (entry.kind) {
                "send" -> entry.out
                "folder" -> !entry.out && entry.ref.isNotEmpty()
                else -> !entry.out
            }
            if (entry.state != "done" && again) add(TransferAct.AGAIN)
            add(TransferAct.REMOVE)
        }
    }
}

/** Gives it to whoever moves the bytes. [say] gets what is wrong, from any thread. */
private fun act(entry: TransferEntry, what: TransferAct, say: (String) -> Unit) = folderIo.launchWork {
    val message = entry.id.substringAfter(':')
    val pause = what == TransferAct.PAUSE
    when {
        what == TransferAct.REMOVE -> NearbyHub.log.remove(entry.id)
        entry.kind == "send" -> when (what) {
            TransferAct.PAUSE -> NearbyHub.sends.pause(entry.id)
            TransferAct.RESUME -> NearbyHub.sends.resume(entry.id)
            TransferAct.CANCEL -> NearbyHub.cancel(entry.id)
            else -> NearbyHub.sends.again(entry.id)?.let(say) ?: NearbyHub.log.remove(entry.id)
        }
        entry.kind == "chat" && entry.out -> NearbyHub.inChat { if (!pauseSend(message, pause)) say("This file is not offered any more.") }
        entry.kind == "chat" -> NearbyHub.inChat {
            when (what) {
                TransferAct.PAUSE -> pauseFetch(message)
                TransferAct.RESUME -> resumeFetch(message)
                TransferAct.CANCEL -> stopFetch(message)
                else -> fetch(entry.ref, message)?.let(say)
            }
        }
        what == TransferAct.CANCEL -> NearbyHub.folders.visit.cancel()
        else -> {
            val device = NearbyHub.devices.value.find { it.id == entry.peer }
            NearbyHub.folderEntries.again = entry.id
            val wrong = if (device == null) "That device is not nearby." else NearbyHub.folders.visit.again(device, entry.ref)
            if (wrong != null) {
                NearbyHub.folderEntries.again = ""
                say(wrong)
            }
        }
    }
}

/** Opens a file that was saved. Before Android 10 it is in this app's own folder, which others may only see through a link. */
private fun open(context: Context, entry: TransferEntry): Boolean = runCatching {
    val link = if (entry.where.startsWith("content://")) Uri.parse(entry.where)
    else FileProvider.getUriForFile(context, "${context.packageName}.fileprovider", File(entry.where))
    val type = context.contentResolver.getType(link)
        ?: MimeTypeMap.getSingleton().getMimeTypeFromExtension(entry.name.substringAfterLast('.', "").lowercase()) ?: "*/*"
    context.startActivity(Intent(Intent.ACTION_VIEW).setDataAndType(link, type).addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION))
}.isSuccess

/** Every transfer of this phone, running and past: chat files, `Send files` and shared folders. */
@Composable
fun TransfersPage(onBack: () -> Unit, say: (String) -> Unit = {}) {
    val context = LocalContext.current
    val entries by NearbyHub.log.entries.collectAsState()
    val devices by NearbyHub.devices.collectAsState()
    val paired by NearbyHub.pairedDevices.collectAsState()
    val friends by NearbyHub.friends.collectAsState()
    val names = devices.associate { it.id to it.name } + friends.associate { it.id to it.name } + paired.associate { it.id to it.name }
    TransfersView(
        entries, { nearbyPlain(names[it] ?: "a device") }, onBack, NearbyHub.log::clearFinished,
        { entry, what -> act(entry, what, say) }, { if (!open(context, it)) say("No app can open this file.") }
    )
}

@Composable
internal fun TransfersView(
    entries: List<TransferEntry>, nameOf: (String) -> String, onBack: () -> Unit, onClear: () -> Unit,
    onAct: (TransferEntry, TransferAct) -> Unit, onOpen: (TransferEntry) -> Unit
) {
    var menu by remember { mutableStateOf(false) }
    Scaffold(
        modifier = Modifier.tvPadding(), containerColor = MaterialTheme.colorScheme.background,
        topBar = {
            PageBar("Transfers", onBack) {
                IconButton({ menu = true }, Modifier.tvFocus()) { Icon(Icons.Outlined.MoreVert, contentDescription = "More") }
                DropdownMenu(menu, onDismissRequest = { menu = false }, containerColor = MaterialTheme.colorScheme.surfaceContainerHigh) {
                    DropdownMenuItem({ Text("Clear finished") }, { menu = false; onClear() }, Modifier.tvFocus(), enabled = entries.any { !it.active })
                }
            }
        }
    ) { padding ->
        if (entries.isEmpty()) return@Scaffold Box(Modifier.fillMaxSize().padding(padding), contentAlignment = Alignment.Center) {
            GhostState(GhostMood.CALM, "No transfers yet", "Files you send and receive stand here.", Modifier.padding(24.dp))
        }
        LazyColumn(Modifier.fillMaxSize().padding(padding)) {
            items(entries, key = { it.id }) { entry ->
                TransferRow(entry, nameOf(entry.peer), transferActs(entry), { onAct(entry, it) }, { onOpen(entry) })
                HorizontalDivider(color = LocalAppTokens.current.hairline)
            }
        }
    }
}
