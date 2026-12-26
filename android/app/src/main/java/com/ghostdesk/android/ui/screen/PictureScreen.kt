package com.ghostdesk.android.ui.screen

import android.os.Build
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material.icons.outlined.Refresh
import androidx.compose.material.icons.outlined.SaveAlt
import androidx.compose.material.icons.outlined.Share
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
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
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.nearby.nearbySize
import com.ghostdesk.android.screen.PICTURE_FOLDER
import com.ghostdesk.android.screen.ScreenPhase
import com.ghostdesk.android.screen.ScreenPicture
import com.ghostdesk.android.screen.pictureName
import com.ghostdesk.android.screen.savePicture
import com.ghostdesk.android.screen.sharePicture
import com.ghostdesk.android.screen.sharedPicture
import com.ghostdesk.android.screen.writePicture
import com.ghostdesk.android.theme.panelEdge
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.theme.tvPadding
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState
import java.time.LocalDateTime
import java.time.format.DateTimeFormatter
import java.time.format.FormatStyle
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/** A picture on view. */
internal class PictureShown(val picture: ScreenPicture, val tiles: PictureTiles, val at: LocalDateTime)

/** One picture of the screen of the device [id], asked for on entry and forgotten on leaving. */
@Composable
fun PictureScreen(id: String, onBack: () -> Unit) {
    val context = LocalContext.current
    val devices by NearbyHub.devices.collectAsState()
    val paired by NearbyHub.pairedDevices.collectAsState()
    val friends by NearbyHub.friends.collectAsState()
    val state by NearbyHub.screen.state.collectAsState()
    val device = devices.find { it.id == id }
    val own = paired.find { it.id == id }
    val friend = friends.find { it.id == id }
    val name = nearbyPlain(own?.name ?: device?.name ?: friend?.name.orEmpty()).ifEmpty { "The device" }
    val computer = (device?.type ?: own?.type ?: friend?.type) != "phone"

    var shown by remember(id) { mutableStateOf<PictureShown?>(null) }
    var tooLarge by remember(id) { mutableStateOf(false) }
    val phase = state?.takeIf { it.device == id }?.phase ?: ScreenPhase.Asking
    DisposableEffect(id) {
        NearbyHub.screen.ask(id)
        onDispose { NearbyHub.screen.clear() }
    }
    LaunchedEffect(phase) {
        val picture = (phase as? ScreenPhase.Ready)?.picture ?: return@LaunchedEffect
        val tiles = withContext(Dispatchers.Default) { pictureTiles(picture) }
        if (tiles == null) tooLarge = true else shown = PictureShown(picture, tiles, LocalDateTime.now())
    }

    val said = remember { SnackbarHostState() }
    val scope = rememberCoroutineScope()
    fun say(words: String) = scope.launch {
        said.currentSnackbarData?.dismiss()
        said.showSnackbar(words)
    }
    val saved = { ok: Boolean -> if (ok) "Saved in $PICTURE_FOLDER" else "The picture could not be saved" }
    val document = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("image/png")) { uri ->
        val png = shown?.picture?.png
        if (uri != null && png != null) scope.launch {
            val ok = withContext(Dispatchers.IO) { writePicture(context, png, uri) }
            say(if (ok) "Saved" else saved(false))
        }
    }
    PicturePage(
        name, computer, asked = friend != null && own == null, phase = if (tooLarge) ScreenPhase.Failed("large") else phase, shown = shown, said = said,
        onBack = onBack,
        onRefresh = {
            tooLarge = false
            NearbyHub.screen.ask(id)
        },
        onSave = { now ->
            val file = pictureName(name, now.at)
            if (Build.VERSION.SDK_INT >= 29) scope.launch { say(saved(withContext(Dispatchers.IO) { savePicture(context, now.picture.png, file) })) }
            else runCatching { document.launch(file) }.onFailure { say(saved(false)) }
        },
        onShare = { now ->
            scope.launch {
                val uri = withContext(Dispatchers.IO) { sharedPicture(context, now.picture.png, pictureName(name, now.at)) }
                if (uri == null || !sharePicture(context, uri)) say("The picture could not be shared")
            }
        }
    )
}

/** [asked]: somebody there has to allow it. While a new picture comes, the last one stays. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun PicturePage(
    name: String, computer: Boolean, asked: Boolean, phase: ScreenPhase, shown: PictureShown?, said: SnackbarHostState, onBack: () -> Unit,
    onRefresh: () -> Unit, onSave: (PictureShown) -> Unit, onShare: (PictureShown) -> Unit
) {
    // On its side a phone has no height to give away.
    val low = LocalConfiguration.current.screenHeightDp < 480
    val working = phase == ScreenPhase.Asking || phase is ScreenPhase.Loading || phase is ScreenPhase.Ready && phase.picture !== shown?.picture
    val actions = if (shown == null) emptyList() else listOf(
        PictureAction("Refresh", Icons.Outlined.Refresh, !working, onRefresh),
        PictureAction("Save", Icons.Outlined.SaveAlt, true) { onSave(shown) },
        PictureAction("Share", Icons.Outlined.Share, true) { onShare(shown) }
    )
    Scaffold(
        Modifier.tvPadding(), containerColor = MaterialTheme.colorScheme.background, snackbarHost = { SnackbarHost(said) },
        topBar = {
            TopAppBar(
                modifier = Modifier.panelEdge(atTop = false),
                colors = TopAppBarDefaults.topAppBarColors(MaterialTheme.colorScheme.surface),
                navigationIcon = {
                    IconButton(onBack, Modifier.tvFocus()) { Icon(Icons.AutoMirrored.Outlined.ArrowBack, contentDescription = "Back") }
                },
                title = {
                    Column {
                        Text(name, style = MaterialTheme.typography.titleMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        if (shown != null) Text(
                            DateTimeFormatter.ofLocalizedTime(FormatStyle.MEDIUM).format(shown.at), style = MaterialTheme.typography.labelSmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 1
                        )
                    }
                },
                actions = {
                    if (low) for (action in actions) IconButton(action.run, Modifier.tvFocus(), enabled = action.on) {
                        Icon(action.icon, contentDescription = action.words)
                    }
                }
            )
        },
        bottomBar = { if (!low && actions.isNotEmpty()) ActionBar(actions) }
    ) { padding ->
        if (shown == null) return@Scaffold Waiting(name, computer, asked, phase, onRefresh, Modifier.fillMaxSize().padding(padding))
        Box(Modifier.fillMaxSize().padding(padding).background(Color.Black)) {
            ZoomPicture(shown.tiles, "The screen of $name", Modifier.fillMaxSize())
            if (working) Progress(phase, Modifier.fillMaxWidth().align(Alignment.TopCenter), "A new picture is on its way")
            else if (phase is ScreenPhase.Failed) Text(
                pictureWords(phase.why, name, computer),
                Modifier.align(Alignment.BottomCenter).fillMaxWidth().background(MaterialTheme.colorScheme.surfaceContainerHigh)
                    .padding(horizontal = 16.dp, vertical = 12.dp).semantics { liveRegion = LiveRegionMode.Polite },
                style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurface
            )
        }
    }
}

private class PictureAction(val words: String, val icon: ImageVector, val on: Boolean, val run: () -> Unit)

@Composable
private fun ActionBar(actions: List<PictureAction>) = Row(
    Modifier.fillMaxWidth().background(MaterialTheme.colorScheme.surface).panelEdge(atTop = true)
        .windowInsetsPadding(WindowInsets.navigationBars).padding(horizontal = 8.dp)
) {
    for (action in actions) TextButton(
        action.run, Modifier.weight(1f).tvFocus().heightIn(min = 56.dp), enabled = action.on, shape = MaterialTheme.shapes.small,
        colors = ButtonDefaults.textButtonColors(contentColor = MaterialTheme.colorScheme.onSurface)
    ) {
        Column(horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(2.dp)) {
            Icon(action.icon, contentDescription = null, modifier = Modifier.size(22.dp))
            Text(action.words, style = MaterialTheme.typography.labelMedium, maxLines = 1)
        }
    }
}

@Composable
private fun Progress(phase: ScreenPhase, modifier: Modifier, words: String) {
    val loading = phase as? ScreenPhase.Loading
    val space = modifier.semantics { contentDescription = words }
    if (loading == null || loading.bytes == 0) LinearProgressIndicator(space)
    else LinearProgressIndicator({ loading.done.toFloat() / loading.bytes }, space)
}

/** Before the first picture: what it waits for, or why there is none. */
@Composable
private fun Waiting(name: String, computer: Boolean, asked: Boolean, phase: ScreenPhase, onAgain: () -> Unit, modifier: Modifier) =
    Box(modifier, contentAlignment = Alignment.Center) {
        val space = Modifier.verticalScroll(rememberScrollState()).padding(24.dp)
        if (phase is ScreenPhase.Failed) GhostState(
            if (phase.why == "offline") GhostMood.OFFLINE else GhostMood.UMBRELLA, "No picture", pictureWords(phase.why, name, computer), space
        ) {
            Button(onAgain, Modifier.tvFocus().heightIn(min = 48.dp), shape = MaterialTheme.shapes.small) { Text("Try again") }
        } else {
            val loading = phase as? ScreenPhase.Loading
            val (title, text) = when {
                phase == ScreenPhase.Asking -> "Waiting for $name…" to if (asked) "Somebody there has to allow it." else "Asking for a picture of its screen."
                loading != null && loading.bytes > 0 -> "Loading the picture" to "${nearbySize(loading.done.toLong())} of ${nearbySize(loading.bytes.toLong())}"
                loading != null -> "Taking the picture" to "This takes a few seconds at most."
                else -> "Opening the picture" to "Almost there."
            }
            GhostState(GhostMood.WORKING, title, text, space) { Progress(phase, Modifier.widthIn(max = 240.dp).fillMaxWidth(), title) }
        }
    }
