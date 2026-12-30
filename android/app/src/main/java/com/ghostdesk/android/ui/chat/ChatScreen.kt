package com.ghostdesk.android.ui.chat

import android.Manifest
import android.app.Activity
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.pm.PackageManager
import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.PickVisualMediaRequest
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.padding
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Devices
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.core.content.ContextCompat
import androidx.core.content.FileProvider
import androidx.lifecycle.compose.LifecycleResumeEffect
import com.ghostdesk.android.chat.CHAT_TEXT_MAX
import com.ghostdesk.android.chat.ChatKind
import com.ghostdesk.android.chat.ChatMessage
import com.ghostdesk.android.chat.ChatPhotos
import com.ghostdesk.android.chat.ChatService
import com.ghostdesk.android.chat.ChatTalk
import com.ghostdesk.android.chat.chatClean
import com.ghostdesk.android.chat.pauseFetch
import com.ghostdesk.android.chat.pauseSend
import com.ghostdesk.android.chat.resumeFetch
import com.ghostdesk.android.chat.save
import com.ghostdesk.android.chat.sendFile
import com.ghostdesk.android.chat.sendPhoto
import com.ghostdesk.android.chat.sends
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.ui.call.askThen
import com.ghostdesk.android.ui.hub.ActionRow
import com.ghostdesk.android.ui.hub.Feature
import com.ghostdesk.android.ui.hub.Reach
import com.ghostdesk.android.ui.hub.SheetAction
import com.ghostdesk.android.ui.hub.blockedWhy
import com.ghostdesk.android.ui.hub.standOf
import com.ghostdesk.android.ui.shell.AppSheet
import com.ghostdesk.android.walkie.WalkieMic
import java.io.File
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

private const val FILES_MAX = 10
private const val NO_MIC = "The microphone is not allowed."

// For as long as the app lives, so that they survive a change of chat.
private val drafts = mutableMapOf<String, String>()
private val quotes = mutableMapOf<String, ChatMessage>()

/**
 * A picture goes as a photo, a GIF and everything else as it is; with [asFile] a picture too. Reads the file: on the
 * chat's worker.
 */
internal fun ChatService.attach(context: Context, id: String, uri: Uri, asFile: Boolean = false, own: Boolean = false): String? {
    if (uri.scheme == "file") return if (own) sendFile(id, uri.toString()) else "This cannot be sent."
    val type = context.contentResolver.getType(uri).orEmpty()
    val photos = ChatPhotos(context)
    val photo = if (!asFile && type.startsWith("image/") && type != "image/gif") photos.prepare(uri) else null
    if (photo != null) return sendPhoto(id, photo)
    return sendFile(id, uri.toString(), look = if (type.startsWith("image/")) photos.look(uri) else null)
}

/** Starts the present request to a device: what it may do, and what is asked there, is as from the device's card. */
val LocalAsk = staticCompositionLocalOf<(device: String, what: String) -> Unit> { { _, _ -> } }

/** The devices that can be asked for [what]: only friends (computers and phones since R21). */
internal fun askDevices(what: String, near: List<NearbyDevice>, friends: Set<String>): List<NearbyDevice> =
    near.filter { !it.removed && it.id in friends }

/** The conversation with [id], a contact or one of its devices. */
@Composable
fun ChatScreen(id: String, onBack: () -> Unit, onPhoto: (String) -> Unit, onInfo: (String) -> Unit = {}) {
    val context = LocalContext.current
    val threads by NearbyHub.chat.threads.collectAsState()
    val devices by NearbyHub.devices.collectAsState()
    val fetches by NearbyHub.chat.fetches.collectAsState()
    val sends by NearbyHub.chat.sends.collectAsState()
    val voice by NearbyHub.voice.state.collectAsState()
    val thread = threads.find { it.id == id } ?: threads.find { id in it.ids } // opened from one of their devices
    val contact = thread?.id ?: id
    val online = thread?.online == true || devices.any { it.id == id }
    val title = chatTitle(thread, id, devices.find { it.id == id }?.name.takeIf { thread?.name.isNullOrEmpty() })
    var draft by remember(id) { mutableStateOf(drafts[id].orEmpty()) }
    var quote by remember(id) { mutableStateOf(quotes[id]) }
    var problem by remember(id) { mutableStateOf<String?>(null) }
    var saves by remember { mutableIntStateOf(0) }
    val friends by NearbyHub.friends.collectAsState()
    val near = devices.filter { it.id in (thread?.devices ?: listOf(id)) }
    val asks = listOf("control", "screen", "folders").associateWith { askDevices(it, near, friends.map { f -> f.id }.toSet()) }
        .filterValues { it.isNotEmpty() }
    // A friend can be asked for all three; what cannot work now says why.
    val friend = friends.filter { it.id == id || it.key == contact || it.id in thread?.ids.orEmpty() }
    val answers by NearbyHub.can.answers.collectAsState()
    LaunchedEffect(near.map { it.id }) { near.forEach { NearbyHub.can.look(it) } }
    val target = near.firstOrNull() ?: devices.find { it.id == id }
    val stand = standOf(friend.firstOrNull()?.id ?: id)
    fun why(feature: Feature) = blockedWhy(
        feature, title, target?.type == "desktop", target, target?.let { answers[it.id] }, reach = stand.reach, date = stand.date
    )
    val asked = mapOf("control" to Feature.CONTROL, "screen" to Feature.LIVE, "folders" to Feature.FOLDERS).takeIf { friend.isNotEmpty() || asks.isNotEmpty() }.orEmpty()
    val askWhy = asked.mapNotNull { (what, feature) -> why(feature)?.let { what to it } }.toMap()
    val internet by NearbyHub.net.state.collectAsState()
    var choosing by remember(id) { mutableStateOf("") }
    val request = LocalAsk.current
    val canRecord by produceState(false) { value = withContext(Dispatchers.Default) { NearbyHub.voice.canRecord } }

    LifecycleResumeEffect(id) {
        NearbyHub.inChat { show(id) }
        onPauseOrDispose { NearbyHub.inChat { leave(id) } }
    }
    // The microphone does not stay open behind a conversation that was left.
    val recording = voice.takeIf { it.contact == id }
    val open by rememberUpdatedState(recording != null)
    DisposableEffect(id) {
        onDispose {
            if (open && (context as? Activity)?.isChangingConfigurations != true) NearbyHub.inChat { NearbyHub.voice.finish(false) }
        }
    }

    fun act(action: ChatService.() -> String?) {
        problem = null
        NearbyHub.inChat { action()?.let { problem = it } }
    }
    fun answer(message: ChatMessage?) {
        if (message == null) quotes.remove(id) else quotes[id] = message
        quote = message
    }
    fun type(text: String) {
        draft = text
        drafts[id] = text
        problem = null
    }
    fun send() {
        val text = draft
        if (text.isBlank()) return
        if (chatClean(text) == null) {
            problem = "A message is 1 to $CHAT_TEXT_MAX characters."
            return
        }
        val answered = quote
        type("")
        answer(null)
        NearbyHub.inChat {
            send(id, text, answered?.id.orEmpty())?.let {
                problem = it
                type(text)
                answer(answered)
            }
        }
    }

    // Said in the chat first; the request is made only when that could be done.
    fun askFor(what: String, device: NearbyDevice) {
        problem = null
        val main = ContextCompat.getMainExecutor(context)
        NearbyHub.inChat {
            val wrong = ask(contact, what)
            if (wrong != null) problem = wrong else main.execute { request(device.id, what) }
        }
    }

    fun attachAll(uris: List<Uri>, asFile: Boolean = false) {
        if (uris.isEmpty()) return
        problem = if (uris.size > FILES_MAX) "Only the first $FILES_MAX files are sent." else null
        NearbyHub.inChat { for (uri in uris.take(FILES_MAX)) attach(context, id, uri, asFile)?.let { problem = it } }
    }
    val photos = rememberLauncherForActivityResult(ActivityResultContracts.PickMultipleVisualMedia(FILES_MAX)) { attachAll(it) }
    val files = rememberLauncherForActivityResult(ActivityResultContracts.OpenMultipleDocuments()) { attachAll(it, asFile = true) }
    var taking by rememberSaveable { mutableStateOf("") }
    val camera = rememberLauncherForActivityResult(ActivityResultContracts.TakePicture()) { taken ->
        val file = File(taking)
        taking = ""
        if (!taken) {
            file.delete()
            return@rememberLauncherForActivityResult
        }
        val link = FileProvider.getUriForFile(context, "${context.packageName}.fileprovider", file)
        NearbyHub.inChat {
            val photo = ChatPhotos(context.applicationContext).prepare(link)
            problem = if (photo == null) "This cannot be sent." else sendPhoto(id, photo)
            file.delete()
        }
    }
    fun takePicture() {
        runCatching {
            val file = File(File(context.cacheDir, "pictures").apply { mkdirs() }, "camera-${System.currentTimeMillis()}.jpg")
            taking = file.path
            camera.launch(FileProvider.getUriForFile(context, "${context.packageName}.fileprovider", file))
        }.onFailure { problem = "No camera app can take a picture." }
    }
    // The app declares the camera, so Android wants it granted even for the camera app.
    val cameraPermission = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) {
        if (it) takePicture() else problem = "The camera is not allowed."
    }
    val microphone = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) {
        if (!it) problem = NO_MIC
    }

    // Without the microphone the call opens muted, and says so.
    val calling = askThen()
    val actions = ConversationActions(
        back = onBack,
        call = {
            problem = null
            calling { NearbyHub.calls.call(contact) { problem = it } }
        },
        setTalk = { talk: ChatTalk -> act { setTalk(id, talk) } },
        clear = { act { clear(id) } },
        block = { blocked -> act { if (blocked) block(id) else unblock(id) } },
        react = { message, emoji -> act { react(id, message.id, emoji) } },
        reply = ::answer,
        copy = { message ->
            context.getSystemService(ClipboardManager::class.java).setPrimaryClip(ClipData.newPlainText("Message", message.text))
        },
        delete = { message ->
            act {
                NearbyHub.voice.stop(message.id)
                remove(id, message.id)
            }
        },
        bubble = BubbleActions(
            photo = { onPhoto("$contact:${it.id}") },
            fetch = { message -> act { fetch(id, message.id) } },
            pause = { message, on ->
                act {
                    if (message.out) pauseSend(message.id, on) else if (on) pauseFetch(message.id) else resumeFetch(message.id)
                    null
                }
            },
            stopFetch = { message -> act { stopFetch(message.id); null } },
            save = { message ->
                NearbyHub.inChat {
                    problem = save(id, message.id)
                    saves++
                }
            },
            play = { message -> act { NearbyHub.voice.play(message) } },
            stop = { message -> act { NearbyHub.voice.stop(message.id); null } }
        ),
        composer = ComposerActions(
            text = ::type,
            send = ::send,
            quoteEnd = { answer(null) },
            attach = {},
            record = {
                if (ContextCompat.checkSelfPermission(context, Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED &&
                    NearbyHub.walkie.mic() == WalkieMic.ASK
                ) microphone.launch(Manifest.permission.RECORD_AUDIO)
                else act { NearbyHub.voice.record(id) }
            },
            finish = { keep -> act { NearbyHub.voice.finish(keep) } }
        ),
        photos = { photos.launch(PickVisualMediaRequest(ActivityResultContracts.PickVisualMedia.ImageOnly)) },
        camera = {
            if (ContextCompat.checkSelfPermission(context, Manifest.permission.CAMERA) == PackageManager.PERMISSION_GRANTED) takePicture()
            else cameraPermission.launch(Manifest.permission.CAMERA)
        },
        files = { files.launch(arrayOf("*/*")) },
        ask = { what ->
            val able = asks[what].orEmpty()
            if (able.size > 1) choosing = what else able.firstOrNull()?.let { askFor(what, it) }
        },
        info = { onInfo(contact) }
    )
    ConversationView(
        Conversation(
            title, online, thread?.blocked == true, thread == null || thread.v2,
            thread?.talk ?: ChatTalk.ASK.takeIf { friends.any { it.id == id } }, // a friend can be called before the first message
            thread?.messages.orEmpty().filter { it.kind != ChatKind.REACT && !it.gone }, thread?.reactions.orEmpty(),
            draft, quote, problem, fetches, voice, recording, canRecord, saves, asked.keys.toList(),
            thread?.id ?: friends.find { it.id == id }?.key ?: id, sends,
            // Somebody who is not listed may still be found through the Internet.
            if (target == null && internet.state == "ready" && stand.reach == Reach.NORMAL) null else why(Feature.CALL), askWhy
        ),
        actions
    )
    val choices = asks[choosing].orEmpty()
    if (choices.isNotEmpty()) AppSheet({ choosing = "" }) {
        Text("Which device?", Modifier.padding(bottom = 8.dp).semantics { heading() }, style = MaterialTheme.typography.titleLarge)
        for (device in choices) ActionRow(SheetAction(nearbyPlain(device.name), Icons.Outlined.Devices) {}) {
            val what = choosing
            choosing = ""
            askFor(what, device)
        }
    }
}
