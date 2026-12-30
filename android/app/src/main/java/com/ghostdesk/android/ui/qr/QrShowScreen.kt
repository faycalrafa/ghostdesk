package com.ghostdesk.android.ui.qr

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.QrKind
import com.ghostdesk.android.nearby.QrShown
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.nearby.phoneName
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.theme.tvPadding
import com.ghostdesk.android.ui.shell.PageBar
import com.ghostdesk.android.ui.shell.Segments
import com.google.zxing.qrcode.decoder.ErrorCorrectionLevel
import com.google.zxing.qrcode.encoder.ByteMatrix
import com.google.zxing.qrcode.encoder.Encoder
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext

private const val SHOWN_MS = 5 * 60 * 1000L
private const val QUIET = 4 // modules of white around the code

/** The own code that finds this person, or one that another phone scans: to become friends, or to join this account. */
@Composable
internal fun QrShowScreen(onBack: () -> Unit, onSetUp: () -> Unit) {
    var tab by rememberSaveable { mutableIntStateOf(0) }
    var round by remember { mutableIntStateOf(0) }
    val account by NearbyHub.account.collectAsState()
    val visible by NearbyHub.visible.collectAsState()
    val context = LocalContext.current
    val kind = when (tab) { 0 -> null; 1 -> QrKind.FRIEND; else -> QrKind.DEVICE }
    val needsAccount = kind == QrKind.DEVICE && account == null
    var shown by remember { mutableStateOf<QrShown?>(null) }
    var ended by remember { mutableStateOf(false) }

    // Leaving the page, or the other tab, hides the code.
    DisposableEffect(kind) { onDispose { kind?.let(NearbyHub.qr::hide) } }
    LaunchedEffect(kind, needsAccount, visible, round) {
        shown = null
        ended = false
        if (needsAccount) return@LaunchedEffect
        val made = withContext(Dispatchers.IO) { kind?.let(NearbyHub.qr::show) ?: NearbyHub.qr.code() }
        shown = made
        if (made.text != null && kind == null) return@LaunchedEffect // the own code does not end
        if (made.text != null) delay(SHOWN_MS)
        ended = true
    }

    Scaffold(
        Modifier.tvPadding(), containerColor = MaterialTheme.colorScheme.background, topBar = { PageBar("Add by QR code", onBack) }
    ) { padding ->
        Column(
            Modifier.fillMaxSize().padding(padding).verticalScroll(rememberScrollState()).padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(16.dp), horizontalAlignment = Alignment.CenterHorizontally
        ) {
            Segments(listOf("My code", "Add a friend", "Add my own device"), tab, Modifier.widthIn(max = 640.dp)) { tab = it }
            val code = shown?.text
            if (needsAccount) {
                Words("Set a username and passkey first.")
                Action("Set up", onSetUp)
            } else if (ended) {
                shown?.problem?.takeIf { it.isNotEmpty() }?.let { Words(it) }
                Action("Show a new code") { round++ }
            } else if (code != null && kind == null) {
                QrPicture(code, "QR code of my Lightsout code")
                Action("Copy") { copy(context, code) }
                Action("Share") { share(context, code) }
                Words("Anyone with this code sees your username and your current addresses, and can ask to be your friend.")
            } else if (code != null) {
                val name = nearbyPlain(account?.takeIf { kind == QrKind.DEVICE } ?: phoneName(context))
                QrPicture(code, "QR code to add $name")
                Words("Scan it with Lightsout on a phone. It works once, for 5 minutes.")
            }
        }
    }
}

private fun copy(context: Context, code: String) {
    context.getSystemService(ClipboardManager::class.java)?.setPrimaryClip(ClipData.newPlainText("Lightsout code", code))
}

/** Android's Share menu with the text of the code. */
private fun share(context: Context, code: String) {
    val send = Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_TEXT, code)
    runCatching { context.startActivity(Intent.createChooser(send, null)) }
        .onFailure { AppLog.w("Qr", "Nothing can share the code: ${it.javaClass.simpleName}") }
}

@Composable
private fun Words(text: String) = Text(
    text, Modifier.fillMaxWidth(), style = MaterialTheme.typography.bodyMedium,
    color = MaterialTheme.colorScheme.onSurfaceVariant, textAlign = TextAlign.Center
)

@Composable
private fun Action(text: String, onClick: () -> Unit) = Button(
    onClick, Modifier.heightIn(min = 48.dp).tvFocus(MaterialTheme.shapes.small), shape = MaterialTheme.shapes.small
) { Text(text) }

/** Black on white in both themes: cameras need it. */
@Composable
internal fun QrPicture(text: String, label: String) {
    val matrix: ByteMatrix = remember(text) { Encoder.encode(text, ErrorCorrectionLevel.L).matrix }
    Canvas(Modifier.size(220.dp).semantics { contentDescription = label }) {
        drawRect(Color.White)
        val side = size.width / (matrix.width + 2 * QUIET)
        for (y in 0 until matrix.height) for (x in 0 until matrix.width) {
            if (matrix.get(x, y).toInt() == 1) drawRect(
                Color.Black, Offset((x + QUIET) * side, (y + QUIET) * side),
                androidx.compose.ui.geometry.Size(side + 0.5f, side + 0.5f) // no seams between modules
            )
        }
    }
}
