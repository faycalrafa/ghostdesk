package com.ghostdesk.android.ui.chat

import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.background
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.gestures.detectHorizontalDragGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.IntrinsicSize
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.text.InlineTextContent
import androidx.compose.foundation.text.appendInlineContent
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Done
import androidx.compose.material.icons.outlined.DoneAll
import androidx.compose.material.icons.outlined.Schedule
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.layout
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.semantics.CustomAccessibilityAction
import androidx.compose.ui.semantics.customActions
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.LinkAnnotation
import androidx.compose.ui.text.Placeholder
import androidx.compose.ui.text.PlaceholderVerticalAlign
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.text.TextLinkStyles
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextDecoration
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.text.withLink
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.ghostdesk.android.chat.ChatFetchState
import com.ghostdesk.android.chat.ChatKind
import com.ghostdesk.android.chat.ChatMessage
import com.ghostdesk.android.chat.ChatSendState
import com.ghostdesk.android.chat.ChatState
import com.ghostdesk.android.chat.VoiceState
import com.ghostdesk.android.chat.askText
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.tv.LocalTv
import java.text.BreakIterator
import kotlin.math.roundToInt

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

private val PHOTOS = listOf("image/jpeg", "image/png", "image/webp", "image/gif")

/** Shown as a picture: a small file of a kind that can be drawn. */
internal fun isPicture(m: ChatMessage): Boolean = m.kind == ChatKind.FILE && m.file?.sha?.isNotEmpty() == true && m.file.mime in PHOTOS

/** `m:ss`. */
internal fun lengthText(ms: Long): String = "${ms / 60_000}:${(ms / 1000 % 60).toString().padStart(2, '0')}"

/** One to three emoji and nothing else: such a message is shown large. */
internal fun onlyEmoji(text: String): Boolean {
    if (text.isEmpty() || text.length > 64) return false // longer than three of the longest
    val at = BreakIterator.getCharacterInstance().apply { setText(text) }
    var from = at.first()
    var count = 0
    var to = at.next()
    while (to != BreakIterator.DONE) {
        val first = text.codePointAt(from)
        if (++count > 3 || first !in 0x1F000..0x1FAFF && first !in 0x2600..0x27BF && first !in 0x2B00..0x2BFF && first !in 0x2300..0x23FF) return false
        from = to
        to = at.next()
    }
    return true
}

/** What a message is in one line; [name] is the other one of the chat. */
internal fun summary(m: ChatMessage, name: String): String = when {
    m.kind == ChatKind.VOICE -> "Voice message ${lengthText(m.file?.ms ?: 0)}"
    isPicture(m) -> m.text.ifEmpty { "Photo" }
    m.kind == ChatKind.FILE -> m.file?.name.orEmpty()
    m.kind == ChatKind.ASK -> askText(m.text, m.out, name)
    else -> m.text
}

/** The name of the tick of an own message, which is also what is read out; null for a received one. */
internal fun tickName(m: ChatMessage): String? = when {
    !m.out || m.kind == ChatKind.CALL -> null // a call is not sent
    m.state == ChatState.SEEN -> "Read"
    m.state == ChatState.DELIVERED -> "Delivered"
    m.held -> "Waiting on a node" // an own computer or a node has it
    else -> "Waiting"
}

@Composable
private fun Meta(m: ChatMessage, time: String, modifier: Modifier = Modifier) {
    val colors = MaterialTheme.colorScheme
    Row(modifier, verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(4.dp)) {
        Text(time, style = MaterialTheme.typography.labelSmall, color = colors.onSurfaceVariant, maxLines = 1)
        val name = tickName(m) ?: return@Row
        val icon = when (name) {
            "Read", "Delivered" -> Icons.Outlined.DoneAll
            "Waiting" -> Icons.Outlined.Schedule
            else -> Icons.Outlined.Done
        }
        Icon(icon, contentDescription = name, Modifier.size(14.dp), tint = if (name == "Read") colors.onSurface else colors.onSurfaceVariant)
    }
}

/** The text with the time and tick at the end of its last line, or below it when there is no room there. */
@Composable
private fun TextWithMeta(m: ChatMessage, time: String, big: Boolean) {
    val tv = LocalTv.current
    val body = MaterialTheme.typography.bodyLarge.let { if (tv) it.copy(fontSize = 18.sp, lineHeight = 26.sp) else it }
    if (big) {
        Column(horizontalAlignment = Alignment.End) {
            Text(m.text, style = body.copy(fontSize = 40.sp, lineHeight = 48.sp))
            Meta(m, time)
        }
        return
    }
    val density = LocalDensity.current
    val measurer = rememberTextMeasurer()
    val small = MaterialTheme.typography.labelSmall
    val room = remember(time, m.out, small, density) {
        with(density) { (measurer.measure(time, small).size.width + (if (m.out) 18.dp else 0.dp).roundToPx() + 8.dp.roundToPx()).toSp() }
    }
    val text = remember(m.text) { buildAnnotatedString { append(linked(m.text)); appendInlineContent("meta", " ") } }
    Box {
        Text(
            text, style = body,
            inlineContent = mapOf("meta" to InlineTextContent(Placeholder(room, small.lineHeight, PlaceholderVerticalAlign.TextBottom)) {})
        )
        Meta(m, time, Modifier.align(Alignment.BottomEnd))
    }
}

/** The answered message above the answer. */
@Composable
internal fun Quote(message: ChatMessage?, name: String, modifier: Modifier = Modifier) {
    val colors = MaterialTheme.colorScheme
    Row(modifier.height(IntrinsicSize.Min), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        Box(Modifier.width(2.dp).fillMaxHeight().background(colors.onSurfaceVariant))
        Column(Modifier.weight(1f, fill = false)) {
            if (message != null) Text(
                if (message.out) "You" else name, style = MaterialTheme.typography.labelMedium, fontWeight = FontWeight.SemiBold,
                color = colors.onSurface, maxLines = 1, overflow = TextOverflow.Ellipsis
            )
            Text(
                if (message != null && !message.gone) summary(message, name) else "…", style = MaterialTheme.typography.bodySmall,
                color = colors.onSurfaceVariant, maxLines = 1, overflow = TextOverflow.Ellipsis
            )
        }
    }
}

/** What a bubble can ask of the screen. */
internal class BubbleActions(
    val more: (ChatMessage) -> Unit = {}, val reply: (ChatMessage) -> Unit = {}, val photo: (ChatMessage) -> Unit = {},
    val fetch: (ChatMessage) -> Unit = {}, val stopFetch: (ChatMessage) -> Unit = {}, val save: (ChatMessage) -> Unit = {},
    val play: (ChatMessage) -> Unit = {}, val stop: (ChatMessage) -> Unit = {},
    /** A download of this phone, or one of the other device from here: paused, or on again. */
    val pause: (ChatMessage, Boolean) -> Unit = { _, _ -> }
)

/** What a bubble needs from around it. */
internal class BubbleContext(
    val name: String, val answerable: Boolean, val fetches: List<ChatFetchState>, val voice: VoiceState, val canPlay: Boolean,
    /** Counts what was saved, so that a row looks again. */
    val saves: Int, val actions: BubbleActions, val sends: List<ChatSendState> = emptyList()
)

/** One message, drawn by its kind. A swipe to the right answers it. */
@OptIn(ExperimentalFoundationApi::class)
@Composable
internal fun Bubble(m: ChatMessage, quoted: ChatMessage?, reactions: Pair<String, String>?, around: BubbleContext) {
    val context = LocalContext.current
    val time = remember(m.at) { android.text.format.DateFormat.getTimeFormat(context).format(m.at) }
    if (m.kind == ChatKind.ASK) {
        // No button: the request is answered where it always is, which guards against early taps.
        Box(Modifier.fillMaxWidth(), contentAlignment = Alignment.Center) { Label(askText(m.text, m.out, around.name)) }
        return
    }
    val picture = isPicture(m)
    val big = m.kind == ChatKind.TEXT && m.reply.isEmpty() && onlyEmoji(m.text)
    val pills = listOfNotNull(reactions?.second?.ifEmpty { null }, reactions?.first?.ifEmpty { null })
    var drag by remember { mutableFloatStateOf(0f) }
    val answer by rememberUpdatedState { around.actions.reply(m) }
    val swipe = if (!around.answerable || m.kind == ChatKind.CALL) Modifier else Modifier.pointerInput(m.id) {
        val far = 48.dp.toPx()
        detectHorizontalDragGestures(
            onDragEnd = { if (drag > far) answer(); drag = 0f }, onDragCancel = { drag = 0f }
        ) { change, by ->
            drag = (drag + by).coerceIn(0f, far * 1.5f)
            change.consume()
        }
    }
    Box(Modifier.fillMaxWidth().then(swipe), contentAlignment = if (m.out) Alignment.CenterEnd else Alignment.CenterStart) {
        Column(
            Modifier.offset { IntOffset(drag.roundToInt(), 0) },
            horizontalAlignment = if (m.out) Alignment.End else Alignment.Start
        ) {
            Surface(
                modifier = Modifier.widthIn(max = if (LocalTv.current) 600.dp else 300.dp).tvFocus().combinedClickable(
                    onClick = { if (picture) around.actions.photo(m) },
                    onLongClickLabel = "More",
                    onLongClick = { around.actions.more(m) }
                ).semantics {
                    if (around.answerable && m.kind != ChatKind.CALL) customActions = listOf(CustomAccessibilityAction("Reply") { around.actions.reply(m); true })
                },
                shape = MaterialTheme.shapes.medium,
                color = when {
                    big -> androidx.compose.ui.graphics.Color.Transparent
                    m.out -> MaterialTheme.colorScheme.primaryContainer
                    else -> MaterialTheme.colorScheme.surfaceContainer
                },
                border = if (big) null else hairlineBorder()
            ) {
                Column {
                    if (m.reply.isNotEmpty()) Quote(quoted, around.name, Modifier.padding(start = 12.dp, end = 12.dp, top = 8.dp))
                    if (picture) Photo(m, Modifier.padding(3.dp))
                    else if (m.kind == ChatKind.VOICE && m.file != null) VoiceRow(m, around)
                    else if (m.kind == ChatKind.FILE && m.file != null) FileRow(m, around)
                    val words = Modifier.padding(horizontal = 12.dp, vertical = 8.dp)
                    if (m.text.isNotEmpty()) Box(words) { TextWithMeta(m, time, big) }
                    else Meta(m, time, words.align(Alignment.End))
                }
            }
            if (pills.isNotEmpty()) Surface(
                Modifier.layout { measurable, constraints ->
                    val placed = measurable.measure(constraints)
                    val over = 10.dp.roundToPx()
                    layout(placed.width, placed.height - over) { placed.place(0, -over) }
                }.padding(horizontal = 10.dp),
                shape = androidx.compose.foundation.shape.CircleShape, color = MaterialTheme.colorScheme.surfaceVariant,
                border = hairlineBorder()
            ) { Text(pills.joinToString(" "), Modifier.padding(horizontal = 8.dp, vertical = 2.dp), style = MaterialTheme.typography.bodySmall) }
        }
    }
}

@Composable
internal fun Label(text: String, modifier: Modifier = Modifier) = Text(
    text, modifier.padding(horizontal = 16.dp, vertical = 8.dp), textAlign = TextAlign.Center, style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant
)
