package com.ghostdesk.android.ui.remote

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material3.Button
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Tab
import androidx.compose.material3.TabRow
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.LifecycleStartEffect
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.remote.RemoteKeys
import com.ghostdesk.android.remote.RemoteNetworkOutput
import com.ghostdesk.android.remote.RemoteOutput
import com.ghostdesk.android.remote.RemotePhase
import com.ghostdesk.android.remote.RemoteState
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.ltr
import com.ghostdesk.android.theme.panelEdge
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState
import com.ghostdesk.android.ui.viewer.ViewerHaptics

private const val UINPUT_COMMAND =
    "echo 'KERNEL==\"uinput\", SUBSYSTEM==\"misc\", TAG+=\"uaccess\", OPTIONS+=\"static_node=uinput\"' | " +
        "sudo tee /etc/udev/rules.d/60-ghostdesk-uinput.rules && sudo modprobe uinput && " +
        "sudo udevadm control --reload && sudo udevadm trigger --sysname-match=uinput"

private enum class RemoteTab(val title: String) { REMOTE("Remote"), TRACKPAD("Trackpad"), KEYBOARD("Keyboard"), GAMEPAD("Gamepad") }

/** Controls the device [id]. The connection lasts as long as the screen is on view. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun RemoteScreen(id: String, onBack: () -> Unit) {
    val devices by NearbyHub.devices.collectAsState()
    val paired by NearbyHub.pairedDevices.collectAsState()
    val friends by NearbyHub.friends.collectAsState()
    val device = devices.find { it.id == id }
    var known by remember(id) { mutableStateOf(device) }
    SideEffect { if (device != null) known = device }
    val name = paired.find { it.id == id }?.name ?: known?.name ?: friends.find { it.id == id }?.name ?: "The device"
    val desktop = known?.type != "phone"

    var attempt by remember(id) { mutableIntStateOf(0) }
    var output by remember(id) { mutableStateOf<RemoteOutput?>(null) }
    LifecycleStartEffect(id, known != null, attempt) {
        val made = known?.let { RemoteNetworkOutput(NearbyHub.services, it) }
        output = made
        onStopOrDispose {
            made?.close()
            output = null
        }
    }
    val view = LocalView.current
    DisposableEffect(view) {
        view.keepScreenOn = true
        onDispose { view.keepScreenOn = false }
    }

    var tab by rememberSaveable(id) { mutableStateOf(RemoteTab.REMOTE) }
    val shown = output?.state?.collectAsState()?.value
    // The pad takes the whole screen, unless there is something to tell instead.
    val whole = tab == RemoteTab.GAMEPAD && shown?.phase == RemotePhase.OPEN && shown.gamepad && shown.need != "uinput"
    BackHandler(enabled = whole) { tab = RemoteTab.REMOTE }

    Scaffold(
        containerColor = MaterialTheme.colorScheme.background,
        topBar = {
            if (!whole) TopAppBar(
                modifier = Modifier.panelEdge(atTop = false),
                colors = TopAppBarDefaults.topAppBarColors(containerColor = MaterialTheme.colorScheme.surface),
                title = { Text(name, style = MaterialTheme.typography.titleLarge, maxLines = 1, overflow = TextOverflow.Ellipsis) },
                navigationIcon = {
                    IconButton(onClick = onBack) { Icon(Icons.AutoMirrored.Outlined.ArrowBack, contentDescription = "Back") }
                }
            )
        }
    ) { padding ->
        Box(
            Modifier.fillMaxSize().padding(padding).consumeWindowInsets(padding).imePadding(),
            contentAlignment = Alignment.Center
        ) {
            val current = output
            val retry = @Composable { Button(onClick = { attempt++ }) { Text("Try again") } }
            if (current == null) {
                GhostState(GhostMood.OFFLINE, "Offline", "$name is not nearby.", Modifier.padding(24.dp), retry)
            } else {
                val state by current.state.collectAsState()
                when (state.phase) {
                    RemotePhase.CONNECTING -> GhostState(
                        GhostMood.WORKING, "Connecting", "Waiting for $name…", Modifier.padding(24.dp)
                    )
                    RemotePhase.OPEN -> Controls(current, state, name, tab, whole) { tab = it }
                    RemotePhase.CLOSED -> Closed(state.why, name, desktop, retry)
                }
            }
        }
    }
}

@Composable
private fun Closed(why: String, name: String, desktop: Boolean, retry: @Composable () -> Unit) {
    val (mood, title, text) = when (why) {
        "off" -> Triple(GhostMood.SLEEP, "Switched off", "Switch on remote control on $name, then try again.")
        "permission" -> Triple(GhostMood.READ, "Not allowed", "Allow this phone to control it on $name, then try again.")
        "declined" -> Triple(GhostMood.CALM, "Not allowed", "$name did not allow it.")
        "unpaired" -> Triple(GhostMood.CALM, "Not allowed", "Only your own devices and friends can be controlled.")
        "unavailable" -> Triple(
            GhostMood.CALM, "Not available",
            if (desktop) "$name cannot be controlled right now. On Linux, run this there:" else "$name cannot be controlled right now."
        )
        "full" -> Triple(GhostMood.CALM, "Busy", "$name is already controlled by too many devices.")
        "invalid" -> Triple(GhostMood.CALM, "Update needed", "Update GhostDesk on $name.")
        else -> Triple(GhostMood.OFFLINE, "Connection lost", "The connection to $name ended.")
    }
    GhostState(mood, title, text, Modifier.padding(24.dp)) {
        Column(horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(8.dp)) {
            if (why == "unavailable" && desktop) UinputCommand()
            retry()
        }
    }
}

@Composable
private fun UinputCommand() {
    val context = LocalContext.current
    Text(UINPUT_COMMAND, style = CodeTextStyle.ltr(), color = MaterialTheme.colorScheme.onSurfaceVariant)
    TextButton(onClick = {
        (context.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager)
            .setPrimaryClip(ClipData.newPlainText("Command", UINPUT_COMMAND))
    }) { Text("Copy command") }
}

@Composable
private fun Controls(
    output: RemoteOutput, state: RemoteState, name: String, tab: RemoteTab, whole: Boolean, onTab: (RemoteTab) -> Unit
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val presser = remember(output) { RemotePresser(scope, output) { ViewerHaptics(context).vibrate(10) } }
    DisposableEffect(presser) {
        RemoteKeys.volume = { action, down -> if (down) presser.press(action) else presser.release(action) }
        onDispose {
            RemoteKeys.volume = null
            presser.releaseAll()
        }
    }
    if (whole) return GamepadPane(output) { onTab(RemoteTab.REMOTE) }
    Column(Modifier.fillMaxSize()) {
        TabRow(selectedTabIndex = tab.ordinal, containerColor = MaterialTheme.colorScheme.surface) {
            for (entry in RemoteTab.entries) {
                Tab(selected = entry == tab, onClick = { presser.releaseAll(); onTab(entry) }, text = { Text(entry.title) })
            }
        }
        val notes = listOfNotNull(
            when (state.need) {
                "accessibility" -> "Turn on the GhostDesk accessibility service on $name."
                "bluetooth" -> "Allow Bluetooth for GhostDesk on $name."
                "uinput" -> "$name does not allow GhostDesk to create input devices (/dev/uinput)."
                else -> null
            },
            if (state.untyped > 0) "Characters that could not be typed on $name: ${state.untyped}" else null,
            if (tab == RemoteTab.TRACKPAD && !state.pointer) "$name has no pointer." else null,
            if (tab == RemoteTab.KEYBOARD && !state.text) "$name does not take typed text." else null,
            if (tab == RemoteTab.GAMEPAD && !state.gamepad) "$name does not take a game controller." else null
        )
        for (note in notes) {
            Text(
                note, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp)
            )
        }
        if (state.need == "uinput") Column(Modifier.padding(horizontal = 16.dp)) { UinputCommand() }
        Box(Modifier.weight(1f).fillMaxWidth()) {
            when (tab) {
                RemoteTab.REMOTE -> RemotePad(presser)
                RemoteTab.TRACKPAD -> TrackpadPane(output)
                RemoteTab.KEYBOARD -> TypingPane(output)
                RemoteTab.GAMEPAD -> Unit // drawn over the whole screen, see above
            }
        }
    }
}
