package com.ghostdesk.android.ui.chat

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material.icons.automirrored.outlined.Send
import androidx.compose.material.icons.outlined.MoreVert
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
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
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.LinkAnnotation
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.text.TextLinkStyles
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.style.TextDecoration
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.text.withLink
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.LifecycleResumeEffect
import com.ghostdesk.android.chat.CHAT_TEXT_MAX
import com.ghostdesk.android.chat.ChatMessage
import com.ghostdesk.android.chat.ChatState
import com.ghostdesk.android.chat.chatClean
import com.ghostdesk.android.chat.chatPreview
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.dialogHairline
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.theme.panelEdge
import com.ghostdesk.android.theme.tvFieldExit
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.theme.tvPadding
import com.ghostdesk.android.tv.LocalTv
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState

/** An address ends at a space, and at control, invisible and reorder characters. */
private val ADDRESS = Regex("""https?://[^\s\p{Cc}\p{Cf}\p{Z}<>"]+""")

/** The addresses in [text], without the punctuation that follows them. */
internal fun chatLinks(text: String): List<IntRange> = ADDRESS.findAll(text).map { found ->
    found.range.first until found.range.first + found.value.trimEnd('.', ',', ';', ':', '!', '?', ')', ']', '\'').length
}.toList()

private fun linked(text: String): AnnotatedString = buildAnnotatedString {
    var done = 0
    for (range in chatLinks(text)) {
        append(text.substring(done, range.first))
        val address = text.substring(range)
        val style = TextLinkStyles(SpanStyle(textDecoration = TextDecoration.Underline))
        withLink(LinkAnnotation.Url(address, style)) { append(address) }
        done = range.last + 1
    }
    append(text.substring(done))
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun ChatScreen(id: String, onBack: () -> Unit) {
    val threads by NearbyHub.chat.threads.collectAsState()
    val devices by NearbyHub.devices.collectAsState()
    val thread = threads.find { it.id == id } ?: threads.find { id in it.ids } // opened from one of their devices
    val online = thread?.online == true || devices.any { it.id == id }
    val title = chatTitle(thread, id, devices.find { it.id == id }?.name.takeIf { thread?.name.isNullOrEmpty() })
    val blocked = thread?.blocked == true
    val messages = thread?.messages.orEmpty()
    var draft by rememberSaveable(id) { mutableStateOf("") }
    var problem by remember(id) { mutableStateOf<String?>(null) }
    var menu by remember { mutableStateOf(false) }
    var clearing by remember { mutableStateOf(false) }

    LifecycleResumeEffect(id) {
        NearbyHub.inChat { show(id) }
        onPauseOrDispose { NearbyHub.inChat { leave(id) } }
    }
    val list = rememberLazyListState()
    LaunchedEffect(messages.lastOrNull()?.id) { list.scrollToItem(0) }

    fun send() {
        val text = draft
        if (chatClean(text) == null) {
            problem = "A message is 1 to $CHAT_TEXT_MAX characters."
            return
        }
        draft = ""
        problem = null
        NearbyHub.inChat {
            send(id, text)?.let {
                problem = it
                draft = text
            }
        }
    }

    Scaffold(
        modifier = Modifier.tvPadding(),
        containerColor = MaterialTheme.colorScheme.background,
        topBar = {
            TopAppBar(
                modifier = Modifier.panelEdge(atTop = false),
                colors = TopAppBarDefaults.topAppBarColors(containerColor = MaterialTheme.colorScheme.surface),
                title = { Text(title, style = MaterialTheme.typography.titleLarge, maxLines = 1, overflow = TextOverflow.Ellipsis) },
                navigationIcon = {
                    IconButton(onClick = onBack, modifier = Modifier.tvFocus()) { Icon(Icons.AutoMirrored.Outlined.ArrowBack, contentDescription = "Back") }
                },
                actions = {
                    IconButton(onClick = { menu = true }, modifier = Modifier.tvFocus()) {
                        Icon(Icons.Outlined.MoreVert, contentDescription = "Options for this chat")
                    }
                    DropdownMenu(menu, onDismissRequest = { menu = false }) {
                        DropdownMenuItem(
                            text = { Text("Clear history") }, modifier = Modifier.tvFocus(), enabled = messages.isNotEmpty(),
                            onClick = { menu = false; clearing = true }
                        )
                        DropdownMenuItem(
                            text = { Text(if (blocked) "Unblock" else "Block") }, modifier = Modifier.tvFocus(),
                            onClick = {
                                menu = false
                                NearbyHub.inChat { problem = if (blocked) unblock(id) else block(id) }
                            }
                        )
                    }
                }
            )
        }
    ) { padding ->
        Column(Modifier.fillMaxSize().padding(padding).consumeWindowInsets(padding).imePadding()) {
            Box(Modifier.weight(1f).fillMaxWidth(), contentAlignment = Alignment.Center) {
                if (messages.isEmpty()) {
                    GhostState(GhostMood.CALM, "Say hello to $title.", "Messages stay on the two devices.", Modifier.padding(24.dp))
                } else {
                    LazyColumn(
                        state = list, reverseLayout = true, modifier = Modifier.fillMaxSize(),
                        contentPadding = PaddingValues(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)
                    ) {
                        items(messages.asReversed(), key = { "${it.out}${it.id}" }) { Bubble(it) }
                    }
                }
            }
            val note = problem ?: when {
                blocked -> "You blocked this device."
                !online -> "Sent when $title is back."
                else -> null
            }
            if (note != null) {
                Text(
                    note, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp)
                )
            }
            Row(Modifier.fillMaxWidth().padding(start = 12.dp, end = 4.dp, bottom = 8.dp), verticalAlignment = Alignment.CenterVertically) {
                OutlinedTextField(
                    value = draft, onValueChange = { draft = it; problem = null }, enabled = !blocked, maxLines = 5,
                    placeholder = { Text("Message") }, modifier = Modifier.weight(1f).tvFieldExit().tvFocus()
                )
                IconButton(onClick = ::send, enabled = !blocked && draft.isNotBlank(), modifier = Modifier.tvFocus()) {
                    Icon(Icons.AutoMirrored.Outlined.Send, contentDescription = "Send")
                }
            }
        }
    }

    if (clearing) {
        AlertDialog(
            onDismissRequest = { clearing = false },
            modifier = Modifier.dialogHairline(),
            containerColor = MaterialTheme.colorScheme.surfaceContainer,
            title = { Text("Clear this history?") },
            text = { Text("The messages are removed from this phone only.") },
            dismissButton = { TextButton(onClick = { clearing = false }, modifier = Modifier.tvFocus()) { Text("Cancel") } },
            confirmButton = {
                TextButton(onClick = { clearing = false; NearbyHub.inChat { problem = clear(id) } }, modifier = Modifier.tvFocus()) {
                    Text("Clear", color = LocalAppTokens.current.danger)
                }
            }
        )
    }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun Bubble(message: ChatMessage) {
    val context = LocalContext.current
    Box(Modifier.fillMaxWidth(), contentAlignment = if (message.out) Alignment.CenterEnd else Alignment.CenterStart) {
        Surface(
            modifier = Modifier.widthIn(max = if (LocalTv.current) 600.dp else 300.dp).tvFocus().combinedClickable(
                onClick = {},
                onLongClickLabel = "Copy",
                onLongClick = {
                    context.getSystemService(Context.CLIPBOARD_SERVICE).let { it as ClipboardManager }
                        .setPrimaryClip(ClipData.newPlainText("Message", message.text))
                }
            ),
            shape = MaterialTheme.shapes.medium,
            color = if (message.out) MaterialTheme.colorScheme.surfaceContainerHigh else MaterialTheme.colorScheme.surfaceContainer,
            border = hairlineBorder()
        ) {
            Column(Modifier.padding(horizontal = 12.dp, vertical = 8.dp)) {
                Text(remember(message) { linked(chatPreview(message)) }, style = MaterialTheme.typography.bodyMedium.let {
                    if (LocalTv.current) it.copy(fontSize = 18.sp, lineHeight = 26.sp) else it
                })
                if (message.out) {
                    Text(
                        if (message.state == ChatState.WAITING) "Waiting" else "Delivered",
                        style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.align(Alignment.End)
                    )
                }
            }
        }
    }
}
