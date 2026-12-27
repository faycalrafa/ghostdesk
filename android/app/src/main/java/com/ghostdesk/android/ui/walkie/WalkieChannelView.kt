package com.ghostdesk.android.ui.walkie

import androidx.compose.animation.core.animateDpAsState
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.focusable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.PersonAdd
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.key
import androidx.compose.ui.input.key.onKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.tv.LocalTv
import com.ghostdesk.android.ui.settings.SettingSwitchRow
import com.ghostdesk.android.ui.settings.SettingsCard
import com.ghostdesk.android.walkie.WALKIE_TALK_MS
import com.ghostdesk.android.walkie.WalkieChannel
import com.ghostdesk.android.walkie.WalkieMic
import com.ghostdesk.android.walkie.WalkieState
import kotlinx.coroutines.delay

/** The talk key as the screen sees it: what is pressed, and why the last press did not talk. */
internal class TalkControls(
    val held: Boolean, val mic: WalkieMic, val asked: Boolean, val refused: String,
    val onDown: () -> Unit, val onUp: () -> Unit, val onToggle: () -> Unit
) {
    /** There is no microphone, or it was refused. */
    val mute get() = mic == WalkieMic.NONE || mic == WalkieMic.ASK && asked
}

/**
 * In a channel. Nothing scrolls but the members, so that the talk key and the two buttons are always there. Where the screen
 * is wider than high, the key stands beside the rest.
 */
@Composable
internal fun ChannelView(
    state: WalkieState, channel: WalkieChannel, note: String, talk: TalkControls, onInvite: () -> Unit, onLeave: () -> Unit,
    modifier: Modifier = Modifier, onLock: (Boolean) -> Unit = {}
) {
    val key = talkKeyState(state, talk.held)
    BoxWithConstraints(modifier.fillMaxSize().padding(16.dp), contentAlignment = Alignment.Center) {
        if (maxWidth > maxHeight) Row(horizontalArrangement = Arrangement.spacedBy(20.dp)) {
            Column(Modifier.weight(1f).fillMaxHeight(), verticalArrangement = Arrangement.spacedBy(12.dp)) {
                // Large type is higher than a phone on its side.
                Column(Modifier.weight(1f).verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(12.dp)) {
                    MemberRow(channel)
                    Display(key, channel, note, talk)
                    LockRow(channel, onLock)
                }
                Buttons(onInvite, onLeave)
            }
            TalkArea(key, channel, talk, Modifier.weight(1f).fillMaxHeight())
        } else Column(Modifier.widthIn(max = WIDEST), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            MemberRow(channel)
            Display(key, channel, note, talk)
            TalkArea(key, channel, talk, Modifier.weight(1f).fillMaxWidth())
            LockRow(channel, onLock)
            Buttons(onInvite, onLeave)
        }
    }
}

/** The owner's: whether someone who wants to join is asked about first. */
@Composable
private fun LockRow(channel: WalkieChannel, onLock: (Boolean) -> Unit) {
    if (channel.owner) SettingsCard { SettingSwitchRow("Ask me before someone joins", checked = channel.locked, onCheckedChange = onLock) }
}

/** Who is in the channel, as round initials; the speaker has an amber ring that grows with the voice. */
@Composable
internal fun MemberRow(channel: WalkieChannel) {
    val colors = MaterialTheme.colorScheme
    LazyRow(
        Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(4.dp, Alignment.CenterHorizontally)
    ) {
        items(channel.members, key = { it.n }) { member ->
            val name = if (member.you) "You" else nearbyPlain(member.callsign)
            val speaks = member.n == channel.floor
            val ring by animateDpAsState(if (speaks) (2 + channel.level.coerceIn(0, 100) / 25).dp else 1.dp, label = "voice")
            Column(
                Modifier.width(if (member.code.isEmpty()) 72.dp else 96.dp).clearAndSetSemantics {
                    val said = if (speaks) "$name, speaking" else name
                    contentDescription = if (member.code.isEmpty()) said else "$said, code ${member.code}"
                },
                horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(4.dp)
            ) {
                Box(
                    Modifier.size(48.dp).background(colors.surfaceContainer, CircleShape).border(ring, if (speaks) colors.primary else colors.outline, CircleShape),
                    contentAlignment = Alignment.Center
                ) { Text(initials(nearbyPlain(member.callsign)), style = MaterialTheme.typography.titleMedium, color = colors.onSurface, maxLines = 1) }
                Text(
                    name, style = MaterialTheme.typography.labelMedium, color = if (speaks) colors.onSurface else colors.onSurfaceVariant,
                    maxLines = 1, overflow = TextOverflow.Ellipsis
                )
                if (member.code.isNotEmpty()) Text(
                    member.code, style = MaterialTheme.typography.labelSmall, color = colors.onSurfaceVariant, textAlign = TextAlign.Center
                )
            }
        }
    }
}

/** At most two letters. */
internal fun initials(name: String): String {
    val words = name.split(' ', '-', '_', '.').filter { word -> word.firstOrNull()?.isLetterOrDigit() == true }
    fun first(word: String) = word.substring(0, word.offsetByCodePoints(0, 1))
    return words.take(2).joinToString("") { first(it) }.uppercase().ifEmpty { "?" }
}

/** The display of the radio: the state, a line about it, and the voice. Its height does not depend on what it says. */
@Composable
private fun Display(key: TalkKeyState, channel: WalkieChannel, note: String, talk: TalkControls) {
    val colors = MaterialTheme.colorScheme
    var seconds by remember { mutableIntStateOf((WALKIE_TALK_MS / 1000).toInt()) }
    LaunchedEffect(channel.talking) {
        seconds = (WALKIE_TALK_MS / 1000).toInt()
        while (channel.talking && seconds > 0) {
            delay(1000)
            seconds--
        }
    }
    val why = when {
        channel.talking -> ""
        talk.mic == WalkieMic.NONE -> "No microphone. You can only listen."
        talk.mic == WalkieMic.ASK && talk.asked -> "The microphone is not allowed. You can only listen."
        else -> talk.refused.ifEmpty { note }
    }
    Column(
        Modifier.fillMaxWidth().background(colors.surfaceContainer, MaterialTheme.shapes.medium).border(1.dp, colors.outline, MaterialTheme.shapes.medium)
            .padding(horizontal = 14.dp, vertical = 10.dp),
        horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(4.dp)
    ) {
        Text(
            talkWords(key, channel), Modifier.semantics { liveRegion = LiveRegionMode.Polite }, style = MaterialTheme.typography.titleMedium,
            color = if (key == TalkKeyState.AIR) LocalAppTokens.current.warning else colors.onSurface, maxLines = 1
        )
        if (why.isEmpty()) Text(
            when {
                channel.talking -> "$seconds s left"
                channel.members.size < 2 -> "Nobody else is here yet"
                else -> "${channel.members.size} in the channel"
            },
            style = MaterialTheme.typography.bodySmall, color = colors.onSurfaceVariant
        ) else Said(why, colors.onSurface, style = MaterialTheme.typography.bodySmall)
        val sound = key == TalkKeyState.AIR || key == TalkKeyState.RECEIVING || key == TalkKeyState.BUSY
        LevelBars(if (sound) channel.level else 0, Modifier.fillMaxWidth().padding(top = 4.dp))
    }
}

internal fun talkWords(key: TalkKeyState, channel: WalkieChannel): String = when (key) {
    TalkKeyState.READY -> "Ready"
    TalkKeyState.ASKING -> "Asking to speak…"
    TalkKeyState.AIR -> "On air"
    TalkKeyState.RECEIVING ->
        "${nearbyPlain(channel.members.find { it.n == channel.floor && !it.you }?.callsign.orEmpty())} is speaking"
    TalkKeyState.BUSY -> "The channel is busy"
    TalkKeyState.WAIT -> "Wait a moment"
}

@Composable
private fun TalkArea(key: TalkKeyState, channel: WalkieChannel, talk: TalkControls, modifier: Modifier) {
    BoxWithConstraints(modifier, contentAlignment = Alignment.Center) {
        // A TV without a microphone has no key to talk.
        if (LocalTv.current && talk.mic == WalkieMic.NONE) Said("This TV can only listen.")
        else TalkKey(
            key, talk.held, talk.mute, talkWords(key, channel), talk.onDown, talk.onUp, talk.onToggle,
            Modifier.okTalks(talk.onDown, talk.onUp).size(minOf(maxWidth * 0.7f, maxHeight, 280.dp))
        )
    }
}

@Composable
private fun Buttons(onInvite: () -> Unit, onLeave: () -> Unit) {
    val colors = MaterialTheme.colorScheme
    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        BigButton("Invite", Modifier.weight(1f), Icons.Outlined.PersonAdd, onInvite)
        OutlinedButton(
            onLeave, Modifier.weight(1f).tvFocus().heightIn(min = 56.dp), shape = MaterialTheme.shapes.medium,
            border = BorderStroke(1.dp, colors.onSurfaceVariant), colors = ButtonDefaults.outlinedButtonColors(contentColor = colors.onSurface)
        ) { Text("Leave", style = MaterialTheme.typography.titleMedium) }
    }
}

/** Holding OK on the remote is holding the key. */
@Composable
private fun Modifier.okTalks(onDown: () -> Unit, onUp: () -> Unit): Modifier {
    if (!LocalTv.current) return this
    return tvFocus(CircleShape)
        .onFocusChanged { if (!it.isFocused) onUp() }
        .onKeyEvent {
            if (it.key != Key.DirectionCenter && it.key != Key.Enter && it.key != Key.NumPadEnter) return@onKeyEvent false
            if (it.type == KeyEventType.KeyUp) onUp() else if (it.nativeKeyEvent.repeatCount == 0) onDown()
            true
        }
        .focusable()
}
