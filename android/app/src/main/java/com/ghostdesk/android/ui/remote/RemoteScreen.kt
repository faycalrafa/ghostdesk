package com.ghostdesk.android.ui.remote

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.os.Build
import android.view.KeyEvent
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.focusable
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
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Tab
import androidx.compose.material3.TabRow
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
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
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.input.key.onKeyEvent
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.LifecycleStartEffect
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.remote.RemoteAction
import com.ghostdesk.android.remote.RemoteKeys
import com.ghostdesk.android.remote.RemoteNetworkOutput
import com.ghostdesk.android.remote.RemoteOutput
import com.ghostdesk.android.remote.RemotePhase
import com.ghostdesk.android.remote.RemoteState
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.ltr
import com.ghostdesk.android.theme.panelEdge
import com.ghostdesk.android.tv.LocalTv
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState
import com.ghostdesk.android.ui.viewer.ViewerHaptics

private const val UINPUT_COMMAND =
    "echo 'KERNEL==\"uinput\", SUBSYSTEM==\"misc\", TAG+=\"uaccess\", OPTIONS+=\"static_node=uinput\"' | " +
        "sudo tee /etc/udev/rules.d/60-ghostdesk-uinput.rules && sudo modprobe uinput && " +
        "sudo udevadm control --reload && sudo udevadm trigger --sysname-match=uinput"

private enum class RemoteTab(val title: String) { REMOTE("Remote"), TRACKPAD("Trackpad"), KEYBOARD("Keyboard"), GAMEPAD("Gamepad") }

private const val OTHER_LAYOUT = "The other device decides the keyboard layout. Keys are sent as on a US keyboard."

/**
 * Controls the device [id] over Wi-Fi or Bluetooth; without an id, any device over Bluetooth. The connection lasts
 * as long as the screen is on view.
 */
@OptIn(ExperimentalMaterial3Api::class)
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
        Column(Modifier.fillMaxSize().padding(padding).consumeWindowInsets(padding).imePadding()) {
            if (id != null && !whole && !LocalTv.current) WayChoice(bluetooth) { bluetooth = it }
            Box(Modifier.weight(1f).fillMaxWidth(), contentAlignment = Alignment.Center) {
                val current = output
                val state = current?.state?.collectAsState()?.value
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

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun WayChoice(bluetooth: Boolean, onChoose: (Boolean) -> Unit) {
    SingleChoiceSegmentedButtonRow(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 4.dp)) {
        for ((i, title) in listOf("Wi-Fi", "Bluetooth").withIndex()) {
            SegmentedButton(
                selected = bluetooth == (i == 1), onClick = { onChoose(i == 1) },
                shape = SegmentedButtonDefaults.itemShape(i, 2)
            ) { Text(title) }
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
    Column(Modifier.fillMaxSize()) {
        if (!tv) TabRow(selectedTabIndex = tab.ordinal, containerColor = MaterialTheme.colorScheme.surface) {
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
            when {
                state.untyped == 0L -> null
                bluetooth -> "This character needs the Wi-Fi remote."
                else -> "Characters that could not be typed on $name: ${state.untyped}"
            },
            if (bluetooth && tab == RemoteTab.KEYBOARD) OTHER_LAYOUT else null,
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
            if (tv) TvRemote(presser, name, onLeave) else when (tab) {
                RemoteTab.REMOTE -> RemotePad(presser)
                RemoteTab.TRACKPAD -> TrackpadPane(output)
                RemoteTab.KEYBOARD -> TypingPane(output)
                RemoteTab.GAMEPAD -> Unit // drawn over the whole screen, see above
            }
        }
    }
}

private const val HELD_BACK_MS = 500L

/** The remote of this TV is the remote of the other device. A short Back leaves; a held one goes there. */
@Composable
private fun TvRemote(presser: RemotePresser, name: String, onLeave: () -> Unit) {
    val focus = remember { FocusRequester() }
    var back by remember { mutableStateOf(false) } // the held Back went to the device
    LaunchedEffect(Unit) { runCatching { focus.requestFocus() } }
    Box(
        Modifier.fillMaxSize().focusRequester(focus)
            .onKeyEvent { event ->
                val native = event.nativeKeyEvent
                val down = native.action == KeyEvent.ACTION_DOWN
                if (native.keyCode == KeyEvent.KEYCODE_BACK) {
                    if (down && !back && native.eventTime - native.downTime >= HELD_BACK_MS) {
                        back = true
                        presser.press(RemoteAction.BACK)
                    } else if (!down) {
                        if (back) presser.release(RemoteAction.BACK) else onLeave()
                        back = false
                    }
                    return@onKeyEvent true
                }
                val action = tvAction(native.keyCode) ?: return@onKeyEvent false
                if (!down) presser.release(action) else if (native.repeatCount == 0) presser.press(action)
                true
            }
            .focusable(),
        contentAlignment = Alignment.Center
    ) {
        Text(
            "Your remote controls $name. Hold Back to go back there; press Back to leave.",
            fontSize = 18.sp, color = MaterialTheme.colorScheme.onSurface, modifier = Modifier.padding(32.dp)
        )
    }
}

private fun tvAction(code: Int): RemoteAction? = when (code) {
    KeyEvent.KEYCODE_DPAD_UP -> RemoteAction.UP
    KeyEvent.KEYCODE_DPAD_DOWN -> RemoteAction.DOWN
    KeyEvent.KEYCODE_DPAD_LEFT -> RemoteAction.LEFT
    KeyEvent.KEYCODE_DPAD_RIGHT -> RemoteAction.RIGHT
    KeyEvent.KEYCODE_DPAD_CENTER, KeyEvent.KEYCODE_ENTER -> RemoteAction.OK
    KeyEvent.KEYCODE_MENU -> RemoteAction.MENU
    KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE, KeyEvent.KEYCODE_MEDIA_PLAY, KeyEvent.KEYCODE_MEDIA_PAUSE -> RemoteAction.PLAY_PAUSE
    KeyEvent.KEYCODE_MEDIA_NEXT -> RemoteAction.NEXT
    KeyEvent.KEYCODE_MEDIA_PREVIOUS -> RemoteAction.PREVIOUS
    KeyEvent.KEYCODE_MEDIA_STOP -> RemoteAction.STOP
    KeyEvent.KEYCODE_MEDIA_FAST_FORWARD -> RemoteAction.FORWARD
    KeyEvent.KEYCODE_MEDIA_REWIND -> RemoteAction.REWIND
    else -> null
}
