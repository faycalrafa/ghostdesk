package com.ghostdesk.android.ui.walkie

import android.Manifest
import android.os.SystemClock
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material.icons.outlined.Tune
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LocalContentColor
import androidx.compose.material3.Switch
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.input.key.key
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalWindowInfo
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LifecycleEventEffect
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.repeatOnLifecycle
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.theme.radioTokens
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.theme.tvPadding
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.walkie.SCAN_MS
import com.ghostdesk.android.walkie.WalkieMic
import com.ghostdesk.android.walkie.WalkieState
import kotlinx.coroutines.delay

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

    var inviting by rememberSaveable(channel?.id) { mutableStateOf(false) } // ends with the channel
    var options by rememberSaveable { mutableStateOf(false) }
    val invited = remember(channel?.id) { mutableStateMapOf<String, Long>() }
    val note = problem.ifEmpty { if (state.note == "permission" && mic != WalkieMic.READY) "" else noteWords(state.note) }
    Column(Modifier.fillMaxSize().background(radioTokens.panel).tvPadding().safeDrawingPadding()) {
        RadioBar(state, onBack, onOptions = { options = true }, onSwitch = walkie::setOn)
        CompositionLocalProvider(LocalContentColor provides radioTokens.ink) {
            when {
                channel != null -> ChannelView(
                    state, channel, note,
                    TalkControls(
                        hold.held, mic, asked, refused, onDown = { press("pointer") }, onUp = { hold.release("pointer") },
                        onToggle = { if (hold.has("click")) hold.release("click") else press("click") }
                    ),
                    onInvite = { inviting = true }, onLeave = walkie::leave
                )
                state.channel != null -> JoiningView(state.channel!!.name, walkie::leave)
                else -> LobbyView(
                    state, note, onJoin = { problem = walkie.join(it.device, it.channel).orEmpty() },
                    onOpen = { problem = walkie.create(it).orEmpty() }, onTurnOn = { walkie.setOn(true) }
                )
            }
        }
    }
    if (options) WalkieOptions(state.callsign, settings.walkieVolumeKey, { on -> repository.update { it.copy(walkieVolumeKey = on) } }) { options = false }
    if (inviting && channel != null) {
        val devices by NearbyHub.devices.collectAsState()
        val paired by NearbyHub.pairedDevices.collectAsState()
        val friends by NearbyHub.friends.collectAsState()
        LaunchedEffect(invited.size) {
            while (invited.isNotEmpty()) {
                delay(1000)
                invited.entries.removeAll { SystemClock.elapsedRealtime() > it.value }
            }
        }
        InviteSheet(
            channel.name, inviteRows(devices, paired, friends, channel.members, invited.keys.toSet()),
            onInvite = { id -> walkie.invite(id).also { if (it == null) invited[id] = SystemClock.elapsedRealtime() + INVITED_MS } }
        ) { inviting = false }
    }
}

private const val INVITED_MS = 60_000L

/** Back, where the radio is, its options and its switch. */
@Composable
internal fun RadioBar(state: WalkieState, onBack: () -> Unit, onOptions: () -> Unit, onSwitch: (Boolean) -> Unit) {
    val radio = radioTokens
    Row(
        Modifier.fillMaxWidth().heightIn(min = 56.dp).padding(start = 4.dp, end = 16.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        IconButton(onBack, Modifier.tvFocus()) { Icon(Icons.AutoMirrored.Outlined.ArrowBack, contentDescription = "Back", tint = radio.ink) }
        StencilText(
            state.channel?.let { nearbyPlain(it.name) } ?: "Walkie-talkie",
            Modifier.weight(1f).padding(horizontal = 4.dp).semantics { heading() },
            align = TextAlign.Start, lines = 1
        )
        IconButton(onOptions, Modifier.tvFocus()) { Icon(Icons.Outlined.Tune, contentDescription = "Walkie-talkie options", tint = radio.muted) }
        Spacer(Modifier.width(4.dp))
        Switch(state.on, onSwitch, Modifier.tvFocus().semantics { contentDescription = "Walkie-talkie" }, colors = radioSwitchColors())
    }
    HorizontalDivider(color = radio.edge)
}

@Composable
private fun JoiningView(name: String, onLeave: () -> Unit) = Column(
    Modifier.fillMaxSize().padding(16.dp), horizontalAlignment = Alignment.CenterHorizontally
) {
    Quiet(GhostMood.SEARCHING, "Joining…", "Waiting to be let into ${nearbyPlain(name)}.", Modifier.weight(1f))
    BigButton("Cancel", Modifier.widthIn(max = WIDEST).fillMaxWidth(), onClick = onLeave)
}
