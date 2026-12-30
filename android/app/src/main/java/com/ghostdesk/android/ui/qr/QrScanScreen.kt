package com.ghostdesk.android.ui.qr

import android.Manifest
import android.widget.Toast
import android.content.pm.PackageManager
import android.util.Size
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.PickVisualMediaRequest
import androidx.activity.result.contract.ActivityResultContracts
import androidx.camera.core.CameraSelector
import androidx.camera.core.ImageAnalysis
import androidx.camera.core.ImageProxy
import androidx.camera.core.Preview
import androidx.camera.core.resolutionselector.ResolutionSelector
import androidx.camera.core.resolutionselector.ResolutionStrategy
import androidx.camera.lifecycle.ProcessCameraProvider
import androidx.camera.view.PreviewView
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.core.content.ContextCompat
import androidx.lifecycle.compose.LocalLifecycleOwner
import com.ghostdesk.android.data.AppLog
import com.ghostdesk.android.master.isServerLink
import com.ghostdesk.android.nearby.Invite
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.NearbyQr
import com.ghostdesk.android.nearby.QrOpened
import com.ghostdesk.android.nearby.nearbyCode
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.reach.NetFound
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.dialogHairline
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.theme.tvPadding
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState
import com.ghostdesk.android.ui.settings.pendingServerLink
import com.ghostdesk.android.ui.shell.PageBar
import com.google.zxing.BinaryBitmap
import com.google.zxing.PlanarYUVLuminanceSource
import com.google.zxing.ReaderException
import com.google.zxing.common.HybridBinarizer
import com.google.zxing.qrcode.QRCodeReader
import java.util.concurrent.Executors
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

internal const val QR_NOT_OURS = "This is not a Lightsout code."

private sealed interface Scan {
    data class Looking(val said: String = "") : Scan
    data class Working(val name: String) : Scan
    data class Found(val person: NetFound, val friend: Boolean) : Scan
    data class Done(val said: String) : Scan
    data class Failed(val said: String) : Scan
}

private fun friends(name: String) = "You and ${nearbyPlain(name)} are friends."

/** Scans, loads or pastes a code and does what it says. [onDone] gets the sentence about what happened. */
@Composable
internal fun QrScanScreen(onBack: () -> Unit, onDone: (String) -> Unit) {
    val context = LocalContext.current
    var allowed by remember {
        mutableStateOf(ContextCompat.checkSelfPermission(context, Manifest.permission.CAMERA) == PackageManager.PERMISSION_GRANTED)
    }
    val ask = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { allowed = it }
    var scan by remember { mutableStateOf<Scan>(Scan.Looking()) }
    val done by rememberUpdatedState(onDone)
    val scope = rememberCoroutineScope()
    LaunchedEffect(scan) { (scan as? Scan.Done)?.let { done(it.said) } }

    fun read(text: String) {
        if (scan !is Scan.Looking) return
        val trimmed = text.trim()
        if (isServerLink(trimmed)) {
            pendingServerLink.value = trimmed
            onBack()
            return
        }
        val code = Invite.compact(text)
        if (!Invite.claims(code) && !NearbyQr.claims(code)) return run { scan = Scan.Looking(QR_NOT_OURS) }
        scan = Scan.Working(NearbyHub.qr.who(code))
        NearbyHub.qr.open(code) { to: QrOpened ->
            scan = to.found?.let { Scan.Found(it, to.friend) } ?: if (to.ok) Scan.Done(to.said) else Scan.Failed(to.said)
        }
    }

    fun paste() {
        val code = pastedCode(context)
        if (code == null) scan = Scan.Looking("There is no Lightsout code in the clipboard.") else read(code)
    }

    val picture = rememberLauncherForActivityResult(ActivityResultContracts.PickVisualMedia()) { uri ->
        if (uri != null) scope.launch {
            val text = withContext(Dispatchers.IO) { readQrPicture(context.applicationContext, uri) }
            if (text != null) read(text) else scan = Scan.Looking("There is no QR code in this picture.")
        }
    }
    LaunchedEffect(Unit) {
        NearbyHub.qr.pasted?.let {
            NearbyHub.qr.pasted = null
            read(it)
        }
    }

    Scaffold(
        Modifier.tvPadding(), containerColor = MaterialTheme.colorScheme.background, topBar = { PageBar("Scan a QR code", onBack) }
    ) { padding ->
        val space = Modifier.fillMaxSize().padding(24.dp)
        val now = scan
        Column(Modifier.fillMaxSize().padding(padding), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            Box(Modifier.weight(1f).fillMaxWidth(), contentAlignment = Alignment.Center) {
                when {
                    now is Scan.Failed -> GhostState(GhostMood.UMBRELLA, "Not added", now.said, space) {
                        Button(onClick = { scan = Scan.Looking() }, shape = MaterialTheme.shapes.small) { Text("Scan again") }
                    }
                    now is Scan.Found -> Person(now) {
                        val app = context.applicationContext
                        val said = NearbyHub.qr.befriend(now.person) { why ->
                            ContextCompat.getMainExecutor(app).execute { Toast.makeText(app, why, Toast.LENGTH_LONG).show() }
                        }
                        scan = Scan.Done(said)
                    }
                    now is Scan.Looking && !allowed -> GhostState(
                        GhostMood.PEEK_KEYBOARD, "Camera needed", "Lightsout needs the camera to scan.", space
                    ) {
                        Button({ ask.launch(Manifest.permission.CAMERA) }, shape = MaterialTheme.shapes.small) { Text("Allow camera") }
                    }
                    now is Scan.Looking -> Camera({ read(it) }) { scan = Scan.Failed("The camera cannot be used.") }
                }
            }
            if (now is Scan.Working) LinearProgressIndicator(Modifier.fillMaxWidth().padding(horizontal = 16.dp))
            Text(
                when (now) {
                    is Scan.Looking -> now.said.ifEmpty { if (allowed) "Point the camera at a Lightsout code." else "" }
                    is Scan.Working -> "Looking for ${now.name}…"
                    else -> ""
                },
                style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurface,
                modifier = Modifier.align(Alignment.CenterHorizontally).heightIn(min = 48.dp).padding(horizontal = 16.dp)
                    .semantics { liveRegion = LiveRegionMode.Polite }
            )
            if (now is Scan.Looking) Row(Modifier.align(Alignment.CenterHorizontally).padding(bottom = 12.dp)) {
                TextButton(
                    { picture.launch(PickVisualMediaRequest(ActivityResultContracts.PickVisualMedia.ImageOnly)) },
                    Modifier.heightIn(min = 48.dp).tvFocus(MaterialTheme.shapes.small), shape = MaterialTheme.shapes.small
                ) { Text("Load from a picture") }
                TextButton(
                    ::paste, Modifier.heightIn(min = 48.dp).tvFocus(MaterialTheme.shapes.small), shape = MaterialTheme.shapes.small
                ) { Text("Paste a code") }
            }
        }
    }
}

/** Whom a code found: nothing is sent before the tap. */
@Composable
private fun Person(found: Scan.Found, onAdd: () -> Unit) {
    Column(
        Modifier.padding(24.dp), verticalArrangement = Arrangement.spacedBy(12.dp), horizontalAlignment = Alignment.CenterHorizontally
    ) {
        Text(nearbyPlain(found.person.name), style = MaterialTheme.typography.titleMedium, color = MaterialTheme.colorScheme.onSurface)
        Text(nearbyCode(found.person.id).orEmpty(), style = CodeTextStyle, color = MaterialTheme.colorScheme.onSurfaceVariant)
        if (found.friend) Text(friends(found.person.name), style = MaterialTheme.typography.bodyMedium)
        else Button(
            onAdd, Modifier.heightIn(min = 48.dp).tvFocus(MaterialTheme.shapes.small), shape = MaterialTheme.shapes.small
        ) { Text("Add as a friend") }
    }
}

/** The back camera; every code it sees goes to [onText], on the main thread. */
@Composable
private fun Camera(onText: (String) -> Unit, onFailed: () -> Unit) {
    val context = LocalContext.current
    val owner = LocalLifecycleOwner.current
    val heard by rememberUpdatedState(onText)
    val failed by rememberUpdatedState(onFailed)
    val view = remember { PreviewView(context) }
    DisposableEffect(owner) {
        val main = ContextCompat.getMainExecutor(context)
        val worker = Executors.newSingleThreadExecutor()
        val preview = Preview.Builder().build().also { it.surfaceProvider = view.surfaceProvider }
        val analysis = ImageAnalysis.Builder()
            .setResolutionSelector(
                ResolutionSelector.Builder().setResolutionStrategy(
                    ResolutionStrategy(Size(1280, 720), ResolutionStrategy.FALLBACK_RULE_CLOSEST_HIGHER_THEN_LOWER)
                ).build()
            )
            .setBackpressureStrategy(ImageAnalysis.STRATEGY_KEEP_ONLY_LATEST)
            .build()
        val reader = QRCodeReader()
        var last = ""
        analysis.setAnalyzer(worker) { image ->
            val text = image.use { decode(reader, it) }
            // The same code stays before the camera for many frames.
            if (text != null && text != last) {
                last = text
                main.execute { heard(text) }
            }
        }
        var provider: ProcessCameraProvider? = null
        var gone = false
        val future = ProcessCameraProvider.getInstance(context)
        future.addListener({
            if (!gone) runCatching {
                provider = future.get().also {
                    it.bindToLifecycle(owner, CameraSelector.DEFAULT_BACK_CAMERA, preview, analysis)
                }
            }.onFailure {
                AppLog.w("Qr", "The camera cannot be opened: ${it.javaClass.simpleName}")
                failed()
            }
        }, main)
        onDispose {
            gone = true
            analysis.clearAnalyzer()
            provider?.unbind(preview, analysis)
            worker.shutdown()
        }
    }
    AndroidView({ view }, Modifier.fillMaxSize().semantics { contentDescription = "Camera" })
}

/** The code in the brightness plane of [image], if there is one. */
private fun decode(reader: QRCodeReader, image: ImageProxy): String? {
    val plane = image.planes[0]
    val stride = plane.rowStride
    val bytes = ByteArray(stride * image.height) // the last row may be shorter
    plane.buffer.get(bytes, 0, minOf(plane.buffer.remaining(), bytes.size))
    val source = PlanarYUVLuminanceSource(bytes, stride, image.height, 0, 0, image.width, image.height, false)
    return try {
        reader.decode(BinaryBitmap(HybridBinarizer(source))).text
    } catch (_: ReaderException) {
        null
    } finally {
        reader.reset()
    }
}

/** A code from another app: nothing happens without a yes. [say] may be called on any thread. */
@Composable
internal fun QrLinkQuestion(say: (String) -> Unit) {
    val linked: String? by NearbyHub.qr.linked.collectAsState()
    val code = linked ?: return
    val name = remember(code) { NearbyHub.qr.who(code) }
    AlertDialog(
        onDismissRequest = { NearbyHub.qr.linked.value = null },
        modifier = Modifier.dialogHairline(), containerColor = MaterialTheme.colorScheme.surfaceContainer, tonalElevation = 0.dp,
        title = { Text("Add $name as a friend?") },
        text = { Text("Another app opened a Lightsout link.") },
        dismissButton = { TextButton(onClick = { NearbyHub.qr.linked.value = null }) { Text("Cancel") } },
        confirmButton = {
            TextButton(onClick = {
                NearbyHub.qr.linked.value = null
                if (Invite.claims(code)) say("Looking for $name…")
                NearbyHub.qr.open(code) { to ->
                    val person = to.found
                    say(if (person == null) to.said else if (to.friend) friends(person.name) else NearbyHub.qr.befriend(person, say))
                }
            }) { Text("Add friend") }
        }
    )
}
