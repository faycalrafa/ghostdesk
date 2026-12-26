package com.ghostdesk.android.ui.chat

import android.content.Context
import android.content.Intent
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Download
import androidx.compose.material.icons.outlined.Share
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import androidx.core.content.FileProvider
import com.ghostdesk.android.chat.save
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyFileName
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.theme.tvPadding
import com.ghostdesk.android.ui.screen.PictureTiles
import com.ghostdesk.android.ui.screen.ZoomPicture
import com.ghostdesk.android.ui.shell.PageBar
import java.io.File
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

private const val SIDE_MAX = 2048

/** Gives another app a copy of the picture, through the folder that the app already offers. */
private fun share(context: Context, source: File, name: String, mime: String) = runCatching {
    val folder = File(context.cacheDir, "pictures").apply { mkdirs() }
    val copy = source.copyTo(File(folder, nearbyFileName(name)), overwrite = true)
    val link = FileProvider.getUriForFile(context, "${context.packageName}.fileprovider", copy)
    val send = Intent(Intent.ACTION_SEND).setType(mime).putExtra(Intent.EXTRA_STREAM, link)
        .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
    context.startActivity(Intent.createChooser(send, null))
}.isSuccess

/** One photo of a chat at full size. [id] is `contact:message`. */
@Composable
internal fun PhotoScreen(id: String, onBack: () -> Unit) {
    val context = LocalContext.current
    val contact = id.substringBefore(':')
    val threads by NearbyHub.chat.threads.collectAsState()
    val message = threads.find { contact == it.id || contact in it.ids }?.messages?.find { it.id == id.substringAfter(':') }
    val file = message?.file?.takeIf { isPicture(message) }
    val source = remember(file?.sha) { file?.let { NearbyHub.chat.files.media.file(it.sha) } }
    var note by remember { mutableStateOf("") }
    val name = file?.let { nearbyPlain(it.name) } ?: "Photo"
    val tiles by produceState<PictureTiles?>(null, source) {
        value = withContext(Dispatchers.IO) {
            source?.let { loadPicture(it, SIDE_MAX) }?.let { PictureTiles(it.width, it.height, listOf(IntOffset.Zero to it.asImageBitmap())) }
        }
    }
    Scaffold(
        modifier = Modifier.tvPadding(),
        containerColor = MaterialTheme.colorScheme.background,
        topBar = {
            PageBar(name, onBack) {
                IconButton(
                    { NearbyHub.inChat { note = save(contact, message!!.id) ?: "Saved in Downloads" } }, Modifier.tvFocus(),
                    enabled = source != null
                ) { Icon(Icons.Outlined.Download, contentDescription = "Save") }
                IconButton(
                    { if (!share(context, source!!, file!!.name, file.mime)) note = "This picture could not be shared." }, Modifier.tvFocus(),
                    enabled = source != null
                ) { Icon(Icons.Outlined.Share, contentDescription = "Share") }
            }
        }
    ) { padding ->
        Box(Modifier.fillMaxSize().padding(padding), contentAlignment = Alignment.Center) {
            val picture = tiles
            if (picture != null) ZoomPicture(picture, "Photo $name", Modifier.fillMaxSize())
            else if (source == null) Label("No longer available")
            if (note.isNotEmpty()) Text(
                note, Modifier.align(Alignment.BottomCenter).padding(16.dp), style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurface
            )
        }
    }
}
