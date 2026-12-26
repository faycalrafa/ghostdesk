package com.ghostdesk.android.ui.remote

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.os.Build
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.isImeVisible
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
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
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.LifecycleStartEffect
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.remote.RemoteKeys
import com.ghostdesk.android.remote.RemoteNetworkOutput
import com.ghostdesk.android.remote.RemoteOutput
import com.ghostdesk.android.remote.RemotePhase
import com.ghostdesk.android.remote.RemoteState
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.ltr
import com.ghostdesk.android.tv.LocalTv
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState
import com.ghostdesk.android.ui.viewer.ViewerHaptics

private const val UINPUT_COMMAND =
    "echo 'KERNEL==\"uinput\", SUBSYSTEM==\"misc\", TAG+=\"uaccess\", OPTIONS+=\"static_node=uinput\"' | " +
        "sudo tee /etc/udev/rules.d/60-ghostdesk-uinput.rules && sudo modprobe uinput && " +
        "sudo udevadm control --reload && sudo udevadm trigger --sysname-match=uinput"

private const val OTHER_LAYOUT = "The other device decides the keyboard layout. Keys are sent as on a US keyboard."

/**
 * Controls the device [id] over Wi-Fi or Bluetooth; without an id, any device over Bluetooth. The connection lasts
 * as long as the screen is on view.
 */
@Composable
fun RemoteScreen(id: String?, onBack: () -> Unit) {
    val devices by NearbyHub.devices.collectAsState()
    val paired by NearbyHub.pairedDevices.collectAsState()
    val friends by NearbyHub.friends.collectAsState()
    val device = devices.find { it.id == id }
    var known by remember(id) { mutableStateOf(device) }
    SideEffect { if (device != null) known = device }
    val wifiName = paired.find { it.id == id }?.name ?: known?.name ?: friends.find { it.id == id }?.name ?: "The device"
    val desktop = known?.type != "phone"

    var attempt by remember(id) { mutableIntStateOf(0) }
    var bluetooth by rememberSaveable(id) { mutableStateOf(id == null) }
    var network by remember(id) { mutableStateOf<RemoteOutput?>(null) }
    LifecycleStartEffect(id, known != null, attempt, bluetooth) {
        val made = known?.takeUnless { bluetooth }?.let { RemoteNetworkOutput(NearbyHub.services, it) }
        network = made
        onStopOrDispose {
            made?.close()
            network = null
        }
    }
    val setup = rememberBluetooth(bluetooth)
    val host = if (Build.VERSION.SDK_INT >= 28) setup.remote?.link?.collectAsState()?.value?.host.orEmpty() else ""
    val output = if (bluetooth) setup.remote else network
    val name = if (!bluetooth) wifiName else host.ifEmpty { if (id == null) "Bluetooth remote" else wifiName }
    val view = LocalView.current
    DisposableEffect(view) {
        view.keepScreenOn = true
        onDispose { view.keepScreenOn = false }
    }

    var tab by rememberSaveable(id) { mutableStateOf(RemoteTab.REMOTE) }
    val shown = output?.state?.collectAsState()?.value
    // The pad takes the whole screen, unless there is something to tell instead.
    val whole = tab == RemoteTab.GAMEPAD && shown?.phase == RemotePhase.OPEN && shown.gamepad && shown.need != "uinput"

    Scaffold(
        containerColor = MaterialTheme.colorScheme.background,
        topBar = {
            if (!whole && !crowded(tab, FLAT_SCREEN)) RemoteTopBar(name, statusLine(shown, bluetooth), statusColor(shown), onBack) {
                if (id != null && !LocalTv.current) WayButton(bluetooth) { bluetooth = it }
            }
        }
    ) { padding ->
        Column(Modifier.fillMaxSize().padding(padding).consumeWindowInsets(padding).imePadding()) {
            Box(Modifier.weight(1f).fillMaxWidth(), contentAlignment = Alignment.Center) {
                val current = output
                val state = shown
                val retry = @Composable { Button(onClick = { attempt++ }) { Text("Try again") } }
                // A phone takes a game controller only over Bluetooth.
                val select: (RemoteTab) -> Unit = {
                    if (it == RemoteTab.GAMEPAD && it != tab && !desktop) bluetooth = true
                    tab = it
                }
                if (bluetooth && (current == null || state?.phase != RemotePhase.OPEN)) {
                    BluetoothPane(setup)
                } else if (current == null || state == null) {
                    GhostState(GhostMood.OFFLINE, "Offline", "$name is not nearby.", Modifier.padding(24.dp), retry)
                } else {
                    when (state.phase) {
                        RemotePhase.CONNECTING -> GhostState(
                            GhostMood.WORKING, "Connecting", "Waiting for $name…", Modifier.padding(24.dp)
                        )
                        RemotePhase.OPEN -> Controls(current, state, name, bluetooth, tab, whole, select, onBack)
                        RemotePhase.CLOSED -> Closed(state.why, name, desktop, retry)
                    }
                }
            }
        }
    }
}

/** One or two words for the line under the name. */
private fun statusLine(state: RemoteState?, bluetooth: Boolean): String = when (state?.phase) {
    RemotePhase.OPEN -> "Connected"
    RemotePhase.CONNECTING -> if (bluetooth) "Not connected" else "Connecting…"
    RemotePhase.CLOSED -> closedTitle(state.why)
    null -> if (bluetooth) "Not connected" else "Offline"
}

@Composable
private fun statusColor(state: RemoteState?) = when (state?.phase) {
    RemotePhase.OPEN -> LocalAppTokens.current.success
    RemotePhase.CLOSED -> LocalAppTokens.current.warning
    else -> MaterialTheme.colorScheme.onSurfaceVariant
}

private fun closedTitle(why: String): String = when (why) {
    "off" -> "Switched off"
    "permission", "declined", "unpaired" -> "Not allowed"
    "unavailable" -> "Not available"
    "full" -> "Busy"
    "invalid" -> "Update needed"
    else -> "Connection lost"
}

@Composable
private fun Closed(why: String, name: String, desktop: Boolean, retry: @Composable () -> Unit) {
    val (mood, text) = when (why) {
        "off" -> GhostMood.SLEEP to "Switch on remote control on $name, then try again."
        "permission" -> GhostMood.READ to "Allow this phone to control it on $name, then try again."
        "declined" -> GhostMood.CALM to "$name did not allow it."
        "unpaired" -> GhostMood.CALM to "Only your own devices and friends can be controlled."
        "unavailable" -> GhostMood.CALM to
            if (desktop) "$name cannot be controlled right now. On Linux, run this there:" else "$name cannot be controlled right now."
        "full" -> GhostMood.CALM to "$name is already controlled by too many devices."
        "invalid" -> GhostMood.CALM to "Update GhostDesk on $name."
        else -> GhostMood.OFFLINE to "The connection to $name ended."
    }
    GhostState(mood, closedTitle(why), text, Modifier.verticalScroll(rememberScrollState()).padding(24.dp)) {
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

internal const val LOW_SCREEN = 720 // dp: no room for the row of modes
internal const val FLAT_SCREEN = 480 // dp: nor for the bar

/**
 * True while the phone's keyboard leaves too little room on a screen lower than [below] dp: then the bars give way to the
 * trackpad and the keys. They come back when the keyboard is put away.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun crowded(tab: RemoteTab, below: Int): Boolean =
    tab == RemoteTab.KEYBOARD && WindowInsets.isImeVisible && LocalConfiguration.current.screenHeightDp < below

/** The kinds of control and the chosen one. */
@Composable
internal fun Controls(
    output: RemoteOutput, state: RemoteState, name: String, bluetooth: Boolean, tab: RemoteTab, whole: Boolean,
    onTab: (RemoteTab) -> Unit, onLeave: () -> Unit
) {
    val tv = LocalTv.current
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
    if (tv) return TvRemote(presser, name, onLeave)
    Column(Modifier.fillMaxSize()) {
        if (!crowded(tab, LOW_SCREEN)) ModeRow(tab) { presser.releaseAll(); onTab(it) }
        // Only the first that applies: more lines would push the controls down.
        val (note, warning) = when {
            state.need == "accessibility" -> "Turn on the GhostDesk accessibility service on $name." to true
            state.need == "bluetooth" -> "Allow Bluetooth for GhostDesk on $name." to true
            tab == RemoteTab.KEYBOARD && !state.text -> "$name does not take typed text." to true
            state.untyped > 0 && bluetooth -> "This character needs the Wi-Fi remote." to true
            state.untyped > 0 -> "Characters that could not be typed on $name: ${state.untyped}" to true
            bluetooth && tab == RemoteTab.KEYBOARD -> OTHER_LAYOUT to false
            else -> null to false
        }
        if (note != null) RemoteNote(note, warning)
        Box(Modifier.weight(1f).fillMaxWidth(), contentAlignment = Alignment.Center) {
            when (tab) {
                RemoteTab.REMOTE -> RemotePad(presser)
                RemoteTab.TRACKPAD -> if (state.pointer) TrackpadPane(output) else Unable("No pointer", "$name has no pointer.")
                RemoteTab.KEYBOARD -> TypingPane(output, state.pointer)
                // The pad itself takes the whole screen, see above.
                RemoteTab.GAMEPAD -> if (state.need == "uinput") {
                    Unable("Not allowed", "$name does not allow GhostDesk to create a controller. Run this there once:") { UinputCommand() }
                } else {
                    Unable("No gamepad", "$name does not take a game controller.")
                }
            }
        }
    }
}

/** The other device cannot do what this part is for. */
@Composable
private fun Unable(title: String, text: String, action: (@Composable () -> Unit)? = null) = GhostState(
    GhostMood.CALM, title, text, Modifier.verticalScroll(rememberScrollState()).padding(24.dp),
    action?.let { { Column(horizontalAlignment = Alignment.CenterHorizontally) { it() } } }
)
