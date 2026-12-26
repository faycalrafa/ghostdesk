package com.ghostdesk.android.ui.walkie

import android.Manifest
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.focusable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.key
import androidx.compose.ui.input.key.onKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalWindowInfo
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LifecycleEventEffect
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.repeatOnLifecycle
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.theme.RadioTokens
import com.ghostdesk.android.theme.panelEdge
import com.ghostdesk.android.theme.radioTokens
import com.ghostdesk.android.theme.tvFieldExit
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.theme.tvPadding
import com.ghostdesk.android.tv.LocalTv
import com.ghostdesk.android.ui.ghost.GhostCanvas
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.walkie.SCAN_MS
import com.ghostdesk.android.walkie.WALKIE_TALK_MS
import com.ghostdesk.android.walkie.WalkieChannel
import com.ghostdesk.android.walkie.WalkieMic
import com.ghostdesk.android.walkie.WalkieState
import kotlinx.coroutines.delay

private const val SHORT_DP = 560

private fun noteWords(note: String): String = when (note) {
    "", "busy", "wait" -> ""
    "unpaired" -> "This needs devices that are paired with each other."
    "kicked" -> "You were removed from the channel."
    "full" -> "The channel is full."
    "declined", "permission" -> "The request was not allowed."
    "call" -> "Not during a call."
    "nomic" -> "No microphone is available."
    else -> "The channel ended."
}

/** [onHold] hears whether the talk key is down. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun WalkieScreen(onBack: () -> Unit, onHold: (Boolean) -> Unit = {}) {
    val context = LocalContext.current
    val walkie = NearbyHub.walkie
    val repository = remember(context) { NearbyHub.settings(context) }
    val settings by repository.settings.collectAsState()
    val state by walkie.state.collectAsState()
    val channel = state.channel?.takeIf { !it.joining }
    var problem by remember { mutableStateOf("") }
    var asked by rememberSaveable { mutableStateOf(false) }
    var mic by remember { mutableStateOf(walkie.mic()) }
    val permission = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) {
        asked = true
        mic = walkie.mic()
    }
    LifecycleEventEffect(Lifecycle.Event.ON_RESUME) { mic = walkie.mic() }

    var refused by remember { mutableStateOf("") } // why the last press did not talk
    val hold = remember { TalkHold { on -> if (on) refused = walkie.talk(true).orEmpty() else walkie.talk(false) } }
    fun press(source: String) {
        mic = walkie.mic()
        // Asked for at the first press; refused, the next presses say that this phone only listens.
        if (mic == WalkieMic.ASK && !asked) permission.launch(Manifest.permission.RECORD_AUDIO) else hold.press(source)
    }

    // The talk ends with everything that could hide that it goes on.
    LifecycleEventEffect(Lifecycle.Event.ON_PAUSE) { hold.releaseAll() }
    val focused = LocalWindowInfo.current.isWindowFocused
    LaunchedEffect(focused) { if (!focused) hold.releaseAll() }
    val holds by rememberUpdatedState(onHold)
    LaunchedEffect(hold.held) { holds(hold.held) }
    DisposableEffect(Unit) {
        onDispose {
            hold.releaseAll()
            holds(false)
        }
    }
    LaunchedEffect(channel?.id) { if (channel == null) hold.releaseAll() }

    var refusals by remember { mutableIntStateOf(state.refusals) }
    LaunchedEffect(state.refusals) {
        if (state.refusals != refusals) {
            refusals = state.refusals
            walkieBuzz(context, refused = true)
            hold.release("click") // a double tap that was refused is not waiting for a second one
        }
    }
    var talked by remember { mutableStateOf(false) }
    val talking = channel?.talking == true
    LaunchedEffect(talking) {
        // A talk the other side ended must not leave the double tap of TalkBack "on".
        if (talking) walkieBuzz(context, refused = false) else if (talked) hold.release("click")
        talked = talking
    }

    val volume = channel != null && settings.walkieVolumeKey
    DisposableEffect(volume) {
        if (volume) WalkieKeys.talk = { down -> if (down) press("volume") else hold.release("volume") }
        onDispose {
            WalkieKeys.talk = null
            hold.release("volume")
        }
    }

    // Channels are looked for only while this screen asks for it.
    val owner = LocalLifecycleOwner.current
    LaunchedEffect(owner, state.on, state.channel == null) {
        if (state.on && state.channel == null) owner.repeatOnLifecycle(Lifecycle.State.RESUMED) {
            while (true) {
                walkie.scan()
                delay(SCAN_MS)
            }
        }
    }
    LaunchedEffect(state.on, state.channel?.id) {
        problem = ""
        refused = ""
    }

    Scaffold(
        modifier = Modifier.tvPadding(),
        containerColor = MaterialTheme.colorScheme.background,
        topBar = {
            TopAppBar(
                modifier = Modifier.panelEdge(atTop = false),
                colors = TopAppBarDefaults.topAppBarColors(containerColor = MaterialTheme.colorScheme.surface),
                title = { Text("Walkie-talkie", style = MaterialTheme.typography.titleLarge) },
                navigationIcon = {
                    IconButton(onClick = onBack, modifier = Modifier.tvFocus()) { Icon(Icons.AutoMirrored.Outlined.ArrowBack, contentDescription = "Back") }
                }
            )
        }
    ) { padding ->
        val key: (@Composable () -> Unit)? = channel?.let { joined ->
            {
                Deck(
                    state, joined, hold, mic, asked, refused,
                    onDown = { press("pointer") }, onUp = { hold.release("pointer") },
                    onToggle = { if (hold.has("click")) hold.release("click") else press("click") }
                )
            }
        }
        Case(Modifier.fillMaxSize().padding(padding).imePadding(), key) {
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                StencilText(
                    "Walkie-talkie", Modifier.weight(1f).semantics { heading() },
                    style = MaterialTheme.typography.titleLarge, align = TextAlign.Start
                )
                RadioSwitch("Walkie-talkie", state.on, walkie::setOn)
            }
            RadioHatch()
            GhostCanvas(mood(state, hold.held), Modifier.padding(top = 12.dp).size(72.dp))
            val note = if (state.channel != null && state.note == "permission" && mic != WalkieMic.READY) ""
            else noteWords(state.note)
            if (state.on && note.isNotEmpty()) Said(note, radioTokens.amber)
            if (!state.on) {
                Said("Turn it on to talk with your own devices and friends nearby.")
            } else if (state.channel == null) {
                Lobby(state, problem) { problem = it.orEmpty() }
            } else {
                Inside(
                    state, state.channel!!, volume = settings.walkieVolumeKey, problem = problem,
                    onVolume = { on -> repository.update { it.copy(walkieVolumeKey = on) } },
                    onProblem = { problem = it.orEmpty() }
                )
            }
        }
    }
}

private fun mood(state: WalkieState, holding: Boolean): GhostMood {
    if (!state.on) return GhostMood.SLEEP
    if (state.channel == null) return if (state.found.isEmpty()) GhostMood.SEARCHING else GhostMood.CALM
    return when (talkKeyState(state, holding)) {
        TalkKeyState.AIR -> GhostMood.TALKING
        TalkKeyState.RECEIVING, TalkKeyState.BUSY -> GhostMood.LISTENING
        else -> GhostMood.CALM
    }
}

/** The olive case. [deck] stays in the thumb's reach, under what scrolls, unless the screen is too low for that. */
@Composable
private fun Case(modifier: Modifier, deck: (@Composable () -> Unit)?, content: @Composable ColumnScope.() -> Unit) {
    val radio = radioTokens
    Box(modifier.padding(12.dp), contentAlignment = Alignment.TopCenter) {
        Surface(
            modifier = Modifier.widthIn(max = 420.dp).fillMaxSize(),
            shape = MaterialTheme.shapes.medium,
            color = radio.panel,
            contentColor = radio.ink,
            border = BorderStroke(2.dp, radio.edge)
        ) {
            Box {
                BoxWithConstraints(Modifier.padding(horizontal = 20.dp, vertical = 16.dp)) {
                    val pinned = deck != null && maxHeight >= SHORT_DP.dp
                    Column(horizontalAlignment = Alignment.CenterHorizontally) {
                        Column(
                            Modifier.weight(1f).verticalScroll(rememberScrollState()),
                            horizontalAlignment = Alignment.CenterHorizontally,
                            verticalArrangement = Arrangement.spacedBy(12.dp)
                        ) {
                            content()
                            if (!pinned) deck?.invoke()
                        }
                        if (pinned) deck?.invoke()
                    }
                }
                RadioScrew(Modifier.align(Alignment.TopStart).padding(6.dp).size(10.dp))
                RadioScrew(Modifier.align(Alignment.TopEnd).padding(6.dp).size(10.dp))
                RadioScrew(Modifier.align(Alignment.BottomStart).padding(6.dp).size(10.dp))
                RadioScrew(Modifier.align(Alignment.BottomEnd).padding(6.dp).size(10.dp))
            }
        }
    }
}

@Composable
private fun Deck(
    state: WalkieState, channel: WalkieChannel, hold: TalkHold, mic: WalkieMic, asked: Boolean, refused: String,
    onDown: () -> Unit, onUp: () -> Unit, onToggle: () -> Unit
) {
    val key = talkKeyState(state, hold.held)
    val speaker = channel.members.find { it.n == channel.floor && !it.you }?.callsign.orEmpty()
    val words = when (key) {
        TalkKeyState.READY -> "Ready. Hold the key to talk."
        TalkKeyState.ASKING -> "Asking to speak…"
        TalkKeyState.AIR -> "On air"
        TalkKeyState.RECEIVING -> "${nearbyPlain(speaker)} is speaking."
        TalkKeyState.BUSY -> "The channel is busy."
        TalkKeyState.WAIT -> "Wait a moment before you speak again."
    }
    var seconds by remember { mutableIntStateOf((WALKIE_TALK_MS / 1000).toInt()) }
    LaunchedEffect(channel.talking) {
        seconds = (WALKIE_TALK_MS / 1000).toInt()
        while (channel.talking && seconds > 0) {
            delay(1000)
            seconds--
        }
    }
    val listens = when {
        mic == WalkieMic.NONE -> "No microphone. You can only listen."
        mic == WalkieMic.ASK && asked -> "The microphone is not allowed. You can only listen."
        else -> ""
    }
    Column(
        Modifier.fillMaxWidth().padding(top = 8.dp, bottom = 4.dp),
        horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(8.dp)
    ) {
        // A TV without a microphone has no key to talk.
        if (LocalTv.current && mic == WalkieMic.NONE) {
            LevelBars(if (key == TalkKeyState.RECEIVING || key == TalkKeyState.BUSY) channel.level else 0)
            Said("This TV can only listen.")
            return@Column
        }
        StencilText(words, Modifier.semantics { liveRegion = LiveRegionMode.Polite })
        if (channel.talking) Said("$seconds s left", radioTokens.muted)
        val why = listens.ifEmpty { if (channel.talking) "" else refused }
        if (why.isNotEmpty()) Said(why, radioTokens.amber)
        LevelBars(if (key == TalkKeyState.AIR || key == TalkKeyState.RECEIVING || key == TalkKeyState.BUSY) channel.level else 0)
        TalkKey(key, hold.held, words, onDown, onUp, onToggle, Modifier.okTalks(onDown, onUp))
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

@Composable
private fun Said(text: String, color: androidx.compose.ui.graphics.Color = radioTokens.ink) {
    Text(
        text, color = color, style = MaterialTheme.typography.bodyMedium, textAlign = TextAlign.Center,
        modifier = Modifier.semantics { liveRegion = LiveRegionMode.Polite }
    )
}

@Composable
private fun Section(text: String) {
    StencilText(
        text, Modifier.fillMaxWidth().padding(top = 8.dp).semantics { heading() }, radioTokens.muted,
        MaterialTheme.typography.labelLarge, TextAlign.Start
    )
}

@Composable
private fun RadioSwitch(label: String, checked: Boolean, onChange: (Boolean) -> Unit) {
    val radio: RadioTokens = radioTokens
    Switch(
        checked, onChange, Modifier.tvFocus().semantics { contentDescription = label },
        colors = SwitchDefaults.colors(
            checkedThumbColor = radio.well, checkedTrackColor = radio.amber, checkedBorderColor = radio.amber,
            uncheckedThumbColor = radio.muted, uncheckedTrackColor = radio.well, uncheckedBorderColor = radio.muted
        )
    )
}

@Composable
private fun RadioButton(text: String, modifier: Modifier = Modifier, enabled: Boolean = true, onClick: () -> Unit) {
    val radio = radioTokens
    OutlinedButton(
        onClick, modifier.tvFocus().heightIn(min = 48.dp), enabled, shape = MaterialTheme.shapes.small,
        border = BorderStroke(1.dp, radio.muted), colors = ButtonDefaults.outlinedButtonColors(contentColor = radio.ink)
    ) { Text(text) }
}

/** A name with what is under it, and one button. */
@Composable
private fun Line(name: String, under: String, action: String, onClick: () -> Unit) {
    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f).padding(end = 12.dp)) {
            Text(name, style = MaterialTheme.typography.titleSmall)
            if (under.isNotEmpty()) Text(under, style = MaterialTheme.typography.bodySmall, color = radioTokens.muted)
        }
        RadioButton(action, onClick = onClick)
    }
}

@Composable
private fun Lobby(state: WalkieState, problem: String, onProblem: (String?) -> Unit) {
    val walkie = NearbyHub.walkie
    val radio = radioTokens
    var name by rememberSaveable { mutableStateOf("") }
    if (problem.isNotEmpty()) Said(problem, radio.amber)
    Section("Channels in reach")
    if (state.found.isEmpty()) Said("No channel in reach.", radio.muted)
    for (found in state.found) {
        Line(nearbyPlain(found.name), "Opened by ${nearbyPlain(found.owner)} · ${found.count} in the channel", "Join") {
            onProblem(walkie.join(found.device, found.channel))
        }
    }
    Section("Open a channel")
    OutlinedTextField(
        name, { name = it.take(24) }, Modifier.fillMaxWidth().tvFieldExit().tvFocus(), label = { Text("Channel name") }, singleLine = true,
        colors = OutlinedTextFieldDefaults.colors(
            focusedTextColor = radio.ink, unfocusedTextColor = radio.ink, focusedContainerColor = radio.well,
            unfocusedContainerColor = radio.well, focusedBorderColor = radio.amber, unfocusedBorderColor = radio.muted,
            focusedLabelColor = radio.amber, unfocusedLabelColor = radio.muted, cursorColor = radio.amber
        )
    )
    RadioButton("Open a channel", enabled = name.isNotBlank()) { onProblem(walkie.create(name.trim())) }
}

@Composable
private fun Inside(
    state: WalkieState, channel: WalkieChannel, volume: Boolean, problem: String,
    onVolume: (Boolean) -> Unit, onProblem: (String?) -> Unit
) {
    val walkie = NearbyHub.walkie
    val radio = radioTokens
    val me = channel.members.find { it.you }?.callsign ?: state.callsign
    Readout(
        nearbyPlain(channel.name), "Callsign: ${nearbyPlain(me)}",
        if (channel.joining) "" else "${channel.members.size} in the channel"
    )
    if (channel.joining) {
        Said("Joining…")
    } else {
        if (problem.isNotEmpty()) Said(problem, radio.amber)
        Section("Members")
        for (member in channel.members) {
            Text(
                nearbyPlain(member.callsign) + if (member.you) " (you)" else "",
                Modifier.fillMaxWidth(), style = MaterialTheme.typography.titleSmall
            )
        }
        var inviting by rememberSaveable { mutableStateOf(false) }
        RadioButton(if (inviting) "Close the invitations" else "Invite") { inviting = !inviting }
        if (inviting) Invitees(onProblem)
        Row(
            Modifier.fillMaxWidth().tvFocus().heightIn(min = 48.dp).toggleable(volume, role = Role.Switch, onValueChange = onVolume),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Text("Volume key talks", Modifier.weight(1f), style = MaterialTheme.typography.titleSmall)
            Switch(
                volume, null,
                colors = SwitchDefaults.colors(
                    checkedThumbColor = radio.well, checkedTrackColor = radio.amber, checkedBorderColor = radio.amber,
                    uncheckedThumbColor = radio.muted, uncheckedTrackColor = radio.well, uncheckedBorderColor = radio.muted
                )
            )
        }
    }
    RadioButton("Leave") { walkie.leave() }
}

/** Own devices and friends that are here. */
@Composable
private fun Invitees(onProblem: (String?) -> Unit) {
    val devices by NearbyHub.devices.collectAsState()
    val paired by NearbyHub.pairedDevices.collectAsState()
    val friends by NearbyHub.friends.collectAsState()
    val known = devices.filter { device -> paired.any { it.id == device.id } || friends.any { it.id == device.id } }
    if (known.isEmpty()) Said("No device or friend is online.", radioTokens.muted)
    for (device in known) Line(nearbyPlain(device.name), "", "Invite") { onProblem(NearbyHub.walkie.invite(device.id)) }
}
