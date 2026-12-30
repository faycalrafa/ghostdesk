package com.ghostdesk.android.ui.chat

import android.widget.Toast
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Call
import androidx.compose.material.icons.outlined.KeyboardArrowDown
import androidx.compose.material.icons.outlined.MoreVert
import androidx.compose.material3.Badge
import androidx.compose.material3.BadgedBox
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.FilledTonalIconButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.disabled
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.chat.ChatFetchState
import com.ghostdesk.android.chat.ChatKind
import com.ghostdesk.android.chat.ChatMessage
import com.ghostdesk.android.chat.ChatSendState
import com.ghostdesk.android.chat.ChatState
import com.ghostdesk.android.chat.ChatTalk
import com.ghostdesk.android.chat.VoiceState
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.theme.tvPadding
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState
import com.ghostdesk.android.ui.shell.Avatar
import com.ghostdesk.android.ui.shell.PageBar
import java.util.Calendar
import kotlinx.coroutines.launch

/** What a conversation shows. */
internal data class Conversation(
    val title: String, val online: Boolean, val blocked: Boolean = false,
    /** The other app knows photos, files and voice. */
    val full: Boolean = true,
    /** Null before there is a conversation to set it for. */
    val talk: ChatTalk? = null,
    /** Oldest first, without reactions and removed ones. */
    val messages: List<ChatMessage> = emptyList(),
    val reactions: Map<String, Pair<String, String>> = emptyMap(),
    val draft: String = "", val quote: ChatMessage? = null, val problem: String? = null,
    val fetches: List<ChatFetchState> = emptyList(), val voice: VoiceState = VoiceState(),
    /** The recording for this chat. */
    val recording: VoiceState? = null, val canPlay: Boolean = true, val saves: Int = 0,
    /** What a device in reach can be asked for: `control`, `screen`, `folders`. */
    val asks: List<String> = emptyList(),
    /** Whose picture it shows. */
    val person: String = "",
    /** Files that the other side fetches from here. */
    val sends: List<ChatSendState> = emptyList(),
    /** Why a call, and each of [asks], cannot be made now; it stays there, dimmed. */
    val callWhy: String? = null, val askWhy: Map<String, String> = emptyMap()
)

internal class ConversationActions(
    val back: () -> Unit = {}, val call: () -> Unit = {}, val setTalk: (ChatTalk) -> Unit = {}, val clear: () -> Unit = {},
    val block: (Boolean) -> Unit = {}, val react: (ChatMessage, String) -> Unit = { _, _ -> }, val reply: (ChatMessage) -> Unit = {},
    val copy: (ChatMessage) -> Unit = {}, val delete: (ChatMessage) -> Unit = {}, val bubble: BubbleActions = BubbleActions(),
    val composer: ComposerActions = ComposerActions(), val photos: () -> Unit = {}, val camera: () -> Unit = {}, val files: () -> Unit = {},
    val ask: (String) -> Unit = {}, val info: () -> Unit = {}
)

/** One entry of the list: a message, or the day above the first one of it. */
private class Entry(val message: ChatMessage, val day: String?, val last: Boolean)

private const val GROUP_MS = 300_000L

private fun dayOf(at: Long): Int = Calendar.getInstance().run {
    timeInMillis = at
    get(Calendar.YEAR) * 1000 + get(Calendar.DAY_OF_YEAR)
}

/** Newest first, as the list shows them from the bottom. */
private fun entries(messages: List<ChatMessage>, day: (Long) -> String): List<Entry> {
    val result = mutableListOf<Entry>()
    for (i in messages.indices.reversed()) {
        val m = messages[i]
        val next = messages.getOrNull(i + 1)
        result += Entry(m, null, next == null || next.out != m.out || next.at - m.at > GROUP_MS)
        if (i == 0 || dayOf(messages[i - 1].at) != dayOf(m.at)) result += Entry(m, day(m.at), false)
    }
    return result
}

/** Bar, messages with the newest at the bottom and the composer. */
@Composable
internal fun ConversationView(state: Conversation, actions: ConversationActions) {
    var menu by remember { mutableStateOf(false) }
    var clearing by remember { mutableStateOf(false) }
    var talking by remember { mutableStateOf(false) }
    var more by remember { mutableStateOf<ChatMessage?>(null) }
    var deleting by remember { mutableStateOf<ChatMessage?>(null) }
    var attaching by remember { mutableStateOf(false) }
    val answerable = state.full && !state.blocked
    val title = state.title
    val context = LocalContext.current

    Scaffold(
        modifier = Modifier.tvPadding(),
        containerColor = MaterialTheme.colorScheme.background,
        topBar = {
            PageBar(
                title, actions.back, lead = { Avatar(title, state.online, 36.dp, person = state.person) }, state = if (state.online) "Online" else "Offline"
            ) {
                if (state.talk != null && answerable) IconButton(
                    { if (state.callWhy == null) actions.call() else Toast.makeText(context, state.callWhy, Toast.LENGTH_SHORT).show() },
                    Modifier.tvFocus().alpha(if (state.callWhy == null) 1f else 0.4f).semantics { state.callWhy?.let { stateDescription = it; disabled() } }
                ) { Icon(Icons.Outlined.Call, contentDescription = "Call $title") }
                IconButton({ menu = true }, Modifier.tvFocus()) { Icon(Icons.Outlined.MoreVert, contentDescription = "Options for this chat") }
                DropdownMenu(menu, onDismissRequest = { menu = false }) {
                    fun choose(action: () -> Unit) = {
                        menu = false
                        action()
                    }
                    DropdownMenuItem({ Text("Info") }, choose(actions.info), Modifier.tvFocus())
                    if (state.talk != null && answerable) DropdownMenuItem(
                        { Text("Calls from $title") }, choose { talking = true }, Modifier.tvFocus()
                    )
                    DropdownMenuItem(
                        { Text("Clear history") }, choose { clearing = true }, Modifier.tvFocus(), enabled = state.messages.isNotEmpty()
                    )
                    DropdownMenuItem(
                        { Text(if (state.blocked) "Unblock" else "Block") }, choose { actions.block(!state.blocked) }, Modifier.tvFocus()
                    )
                }
            }
        }
    ) { padding ->
        Column(Modifier.fillMaxSize().padding(padding).consumeWindowInsets(padding).imePadding()) {
            Box(Modifier.weight(1f).fillMaxWidth(), contentAlignment = Alignment.Center) {
                if (state.messages.isEmpty()) GhostState(
                    GhostMood.CALM, "Say hello to $title.", "Messages stay on your devices and theirs.", Modifier.padding(24.dp)
                )
                else Messages(state, actions, answerable) { more = it }
            }
            val note = state.problem ?: when {
                state.blocked -> "You blocked this device."
                !state.full -> "Update the app on $title's device."
                !state.online -> "Sent when $title is back."
                else -> null
            }
            if (note != null) Text(
                note, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp)
            )
            ChatComposer(
                state.draft, title, state.quote, !state.blocked, state.full, state.recording,
                ComposerActions(
                    actions.composer.text, actions.composer.send, { attaching = true }, actions.composer.quoteEnd,
                    actions.composer.record, actions.composer.finish
                )
            )
        }
    }

    more?.let { m ->
        MessageSheet(
            MessageChoices(
                state.reactions[m.id]?.first.orEmpty(),
                react = { emoji: String -> actions.react(m, emoji) }.takeIf { answerable && m.kind != ChatKind.CALL },
                reply = { actions.reply(m) }.takeIf { answerable && m.kind != ChatKind.CALL },
                copy = { actions.copy(m) }.takeIf { m.text.isNotEmpty() && m.kind != ChatKind.CALL },
                save = { actions.bubble.save(m) }.takeIf { !m.out && m.file?.sha?.isNotEmpty() == true && !m.lost },
                delete = { deleting = m },
                note = "Waiting on a node".takeIf { m.out && m.state == ChatState.WAITING && m.held }
            )
        ) { more = null }
    }
    deleting?.let { m ->
        LossDialog("Delete this message?", "It is deleted on your devices only.", "Delete", { actions.delete(m) }) { deleting = null }
    }
    if (clearing) LossDialog("Clear this history?", "The messages are removed from your devices only.", "Clear", actions.clear) { clearing = false }
    val talkRule = state.talk
    if (talking && talkRule != null) CallsDialog(title, talkRule, actions.setTalk) { talking = false }
    if (attaching) AttachSheet(actions.photos, actions.camera, actions.files, state.asks, actions.ask, state.askWhy) { attaching = false }
}

/** The list follows new messages only while its end is in sight. */
@Composable
private fun Messages(state: Conversation, actions: ConversationActions, answerable: Boolean, onMore: (ChatMessage) -> Unit) {
    val context = androidx.compose.ui.platform.LocalContext.current
    val rows = remember(state.messages) {
        entries(state.messages) {
            android.text.format.DateUtils.formatDateTime(
                context, it, android.text.format.DateUtils.FORMAT_SHOW_DATE or android.text.format.DateUtils.FORMAT_SHOW_WEEKDAY
            )
        }
    }
    val byId = remember(state.messages) { state.messages.associateBy { it.id } }
    val around = BubbleContext(
        state.title, answerable, state.fetches, state.voice, state.canPlay, state.saves,
        BubbleActions(
            onMore, actions.reply, actions.bubble.photo, actions.bubble.fetch, actions.bubble.stopFetch, actions.bubble.save,
            actions.bubble.play, actions.bubble.stop, actions.bubble.pause
        ), state.sends
    )
    val list = rememberLazyListState()
    val scope = rememberCoroutineScope()
    var atEnd by remember { mutableStateOf(true) }
    var seen by remember { mutableStateOf("") }
    val newest = state.messages.lastOrNull()
    LaunchedEffect(list) {
        snapshotFlow { list.isScrollInProgress }.collect { moving ->
            if (!moving) atEnd = list.firstVisibleItemIndex == 0 && list.firstVisibleItemScrollOffset < 64
        }
    }
    LaunchedEffect(newest?.id) {
        if (atEnd || newest?.out == true) {
            list.scrollToItem(0)
            atEnd = true
        }
    }
    if (atEnd) seen = newest?.id.orEmpty()
    Box(Modifier.fillMaxSize()) {
        LazyColumn(
            state = list, reverseLayout = true, modifier = Modifier.fillMaxSize(),
            contentPadding = PaddingValues(12.dp), verticalArrangement = Arrangement.Top
        ) {
            items(rows, key = { "${it.day != null}${it.message.out}${it.message.id}" }) { entry ->
                if (entry.day != null) Box(Modifier.fillMaxWidth(), contentAlignment = Alignment.Center) { Label(entry.day) }
                else Box(Modifier.padding(bottom = if (entry.last) 10.dp else 3.dp)) {
                    val m = entry.message
                    Bubble(m, byId[m.reply], state.reactions[m.id], around)
                }
            }
        }
        if (!atEnd) {
            val after = state.messages.drop(state.messages.indexOfFirst { it.id == seen } + 1).count { !it.out }
            BadgedBox(
                { if (after > 0) Badge(Modifier.semantics { contentDescription = "$after unread" }) { Text("$after") } },
                Modifier.align(Alignment.BottomEnd).padding(12.dp)
            ) {
                FilledTonalIconButton({ scope.launch { list.scrollToItem(0); atEnd = true } }, Modifier.tvFocus()) {
                    Icon(Icons.Outlined.KeyboardArrowDown, contentDescription = "Newest messages")
                }
            }
        }
    }
}
