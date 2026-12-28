package com.ghostdesk.android.ui.account

import android.graphics.Bitmap
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.PickVisualMediaRequest
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.detectTransformGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import com.ghostdesk.android.face.FACE_ZOOM_MAX
import com.ghostdesk.android.face.FaceCut
import com.ghostdesk.android.face.faceCut
import com.ghostdesk.android.face.faceEncode
import com.ghostdesk.android.face.faceLoad
import com.ghostdesk.android.face.faceShown
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.theme.tvPadding
import com.ghostdesk.android.ui.settings.SettingsCard
import com.ghostdesk.android.ui.shell.Avatar
import com.ghostdesk.android.ui.shell.PageBar
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/** The own picture: chosen, shown and removed. Nothing before nearby runs, or without a person. */
@Composable
internal fun FaceSetting(name: String) {
    val service = faceShown.collectAsState().value ?: return
    val own = service.own
    if (own.isEmpty()) return
    val faces by service.faces.collectAsState()
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    var photo by remember { mutableStateOf<Bitmap?>(null) }
    var problem by remember { mutableStateOf("") }
    val picker = rememberLauncherForActivityResult(ActivityResultContracts.PickVisualMedia()) { uri ->
        if (uri != null) scope.launch {
            problem = ""
            photo = withContext(Dispatchers.IO) { faceLoad(context.applicationContext, uri) }
            if (photo == null) problem = "This picture cannot be used."
        }
    }
    SettingsCard {
        Row(
            Modifier.fillMaxWidth().padding(vertical = 8.dp), verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(14.dp)
        ) {
            Avatar(name, null, 56.dp, person = own)
            Column(Modifier.weight(1f)) {
                Text(name, style = MaterialTheme.typography.titleMedium)
                Text(
                    "Your devices and your friends see it.", style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
        }
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            TextButton(
                { picker.launch(PickVisualMediaRequest(ActivityResultContracts.PickVisualMedia.ImageOnly)) }, Modifier.tvFocus(),
                shape = MaterialTheme.shapes.small
            ) { Text("Choose a picture") }
            if (own in faces) TextButton(
                { scope.launch { problem = withContext(Dispatchers.IO) { service.clear() }.orEmpty() } }, Modifier.tvFocus(),
                shape = MaterialTheme.shapes.small
            ) { Text("Remove") }
        }
        if (problem.isNotEmpty()) Text(problem, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
    }
    photo?.let { chosen ->
        FaceCrop(chosen, onDismiss = { photo = null }) { cut ->
            photo = null
            scope.launch {
                problem = withContext(Dispatchers.IO) {
                    val jpeg = faceEncode(chosen, cut)
                    if (jpeg == null) "This picture cannot be used." else service.set(jpeg)
                }.orEmpty()
            }
        }
    }
}

/** Which square of [photo] becomes the picture: drag to move it, pinch to zoom. */
@Composable
internal fun FaceCrop(photo: Bitmap, onDismiss: () -> Unit, onSave: (FaceCut) -> Unit) =
    Dialog(onDismiss, DialogProperties(usePlatformDefaultWidth = false)) {
        var zoom by remember(photo) { mutableFloatStateOf(1f) }
        var x by remember(photo) { mutableFloatStateOf(photo.width / 2f) }
        var y by remember(photo) { mutableFloatStateOf(photo.height / 2f) }
        val image = remember(photo) { photo.asImageBitmap() }
        fun cut() = faceCut(photo.width, photo.height, zoom, x, y)
        Scaffold(
            modifier = Modifier.fillMaxSize().tvPadding(), containerColor = MaterialTheme.colorScheme.background,
            topBar = { PageBar("Choose a picture", onDismiss) }
        ) { padding ->
            Column(
                Modifier.fillMaxSize().padding(padding).padding(16.dp), horizontalAlignment = Alignment.CenterHorizontally,
                verticalArrangement = Arrangement.spacedBy(16.dp, Alignment.CenterVertically)
            ) {
                Canvas(
                    Modifier.weight(1f, fill = false).widthIn(max = 420.dp).aspectRatio(1f).clipToBounds()
                        .semantics { contentDescription = "Drag to move the picture, pinch to zoom" }
                        .pointerInput(photo) {
                            detectTransformGestures { _, pan, by, _ ->
                                zoom = (zoom * by).coerceIn(1f, FACE_ZOOM_MAX)
                                val scale = cut().side / size.width.toFloat()
                                x -= pan.x * scale
                                y -= pan.y * scale
                                // Kept within the photo, so a drag back answers at once.
                                val at = cut()
                                x = x.coerceIn(at.side / 2f, photo.width - at.side / 2f)
                                y = y.coerceIn(at.side / 2f, photo.height - at.side / 2f)
                            }
                        }
                ) {
                    val at = cut()
                    drawImage(
                        image, IntOffset(at.x, at.y), IntSize(at.side, at.side),
                        dstSize = IntSize(size.width.toInt(), size.height.toInt())
                    )
                }
                Button({ onSave(cut()) }, Modifier.tvFocus(), shape = MaterialTheme.shapes.small) { Text("Save") }
            }
        }
    }
