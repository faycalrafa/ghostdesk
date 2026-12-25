package com.ghostdesk.android.ui.remote

import android.app.Activity
import android.content.Context
import android.content.pm.ActivityInfo
import android.hardware.input.InputManager
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.displayCutout
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.min
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.remote.ControllerSnapshot
import com.ghostdesk.android.remote.GamepadPacer
import com.ghostdesk.android.remote.GamepadState
import com.ghostdesk.android.remote.PadBits
import com.ghostdesk.android.remote.RemoteKeys
import com.ghostdesk.android.remote.RemoteOutput
import com.ghostdesk.android.ui.viewer.ControllerAxes
import com.ghostdesk.android.ui.viewer.ControllerState
import com.ghostdesk.android.ui.viewer.ViewerHaptics
import kotlinx.coroutines.delay

private class PadLabels(
    val name: String, val faces: List<String>, val shoulders: List<String>, val select: String, val start: String,
    val guide: String
)

/** Faces are south, east, west, north; shoulders are L1, L2, L3, R1, R2, R3. */
private val XBOX = PadLabels("Xbox", listOf("A", "B", "X", "Y"), listOf("LB", "LT", "LS", "RB", "RT", "RS"), "View", "Menu", "Xbox")
private val PLAYSTATION = PadLabels(
    "PlayStation", listOf("✕", "○", "□", "△"), listOf("L1", "L2", "L3", "R1", "R2", "R3"), "Share", "Options", "PS"
)

/** A controller paired with this phone. The first one pressed is used until it goes away. Main thread. */
private class PhysicalPad(private val changed: (ControllerSnapshot) -> Unit, private val active: (Boolean) -> Unit) :
    InputManager.InputDeviceListener {
    private var id: Int? = null
    private var state: ControllerState? = null

    private fun isController(device: InputDevice) = !device.isVirtual &&
        (device.supportsSource(InputDevice.SOURCE_GAMEPAD) || device.supportsSource(InputDevice.SOURCE_JOYSTICK))

    private fun stateOf(device: InputDevice) = ControllerState(
        ControllerAxes { device.getMotionRange(it, InputDevice.SOURCE_JOYSTICK) != null }
    )

    private fun take(device: InputDevice, next: ControllerState) {
        if (id == null) {
            id = device.id
            state = next
            active(true)
        }
        if (id == device.id) changed(next.snapshot())
    }

    /** True when the key is a controller's, so it must not act on this phone. */
    fun key(event: KeyEvent): Boolean {
        if (!ControllerState.handles(event.keyCode)) return false
        val device = event.device?.takeIf(::isController) ?: return false
        val down = event.action == KeyEvent.ACTION_DOWN
        if (event.repeatCount > 0 || id == null && !down || id != null && id != device.id) return true
        val current = state ?: stateOf(device)
        current.key(event.keyCode, down)
        take(device, current)
        return true
    }

    fun motion(event: MotionEvent): Boolean {
        if (!event.isFromSource(InputDevice.SOURCE_JOYSTICK)) return false
        val device = event.device?.takeIf(::isController) ?: return false
        if (id != null && id != device.id) return true
        val current = state ?: stateOf(device)
        when (event.actionMasked) {
            MotionEvent.ACTION_MOVE -> current.motion(event::getAxisValue)
            MotionEvent.ACTION_CANCEL -> current.motion { 0f }
            else -> return true
        }
        // A stick that drifts does not take over.
        if (id != null || current.snapshot() != ControllerSnapshot()) take(device, current)
        return true
    }

    override fun onInputDeviceAdded(deviceId: Int) = Unit
    override fun onInputDeviceChanged(deviceId: Int) = Unit
    override fun onInputDeviceRemoved(deviceId: Int) {
        if (deviceId != id) return
        id = null
        state = null
        changed(ControllerSnapshot())
        active(false)
    }
}

/** Sideways and without the system bars while the pad is on the screen. */
@Composable
private fun WholeScreen() {
    val view = LocalView.current
    DisposableEffect(view) {
        val activity = view.context as? Activity
        val before = activity?.requestedOrientation
        val bars = activity?.let { WindowCompat.getInsetsController(it.window, view) }
        activity?.requestedOrientation = ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE
        bars?.systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        bars?.hide(WindowInsetsCompat.Type.systemBars())
        onDispose {
            if (before != null) activity.requestedOrientation = before
            bars?.show(WindowInsetsCompat.Type.systemBars())
        }
    }
}

/** A game controller on the whole screen. [onExit] goes back to the other controls. */
@Composable
fun GamepadPane(output: RemoteOutput, onExit: () -> Unit) {
    val context = LocalContext.current
    val repository = remember { NearbyHub.settings(context) }
    val settings by repository.settings.collectAsState()
    val type = if (settings.gamepadType == 2) 2 else 1
    val labels = if (type == 2) PLAYSTATION else XBOX
    val fingers = remember { GamepadState() }
    val pacer = remember(output) { GamepadPacer() }
    val haptics = remember { ViewerHaptics(context) }
    var physical by remember(output) { mutableStateOf(false) }
    WholeScreen()

    DisposableEffect(pacer) {
        val pad = PhysicalPad(pacer::offer) { taken ->
            physical = taken
            if (taken) fingers.clear()
        }
        val inputs = context.getSystemService(Context.INPUT_SERVICE) as InputManager
        inputs.registerInputDeviceListener(pad, Handler(Looper.getMainLooper()))
        RemoteKeys.padKey = pad::key
        RemoteKeys.padMotion = pad::motion
        onDispose {
            RemoteKeys.padKey = null
            RemoteKeys.padMotion = null
            inputs.unregisterInputDeviceListener(pad)
        }
    }
    LaunchedEffect(pacer, type) {
        // The other device makes the controller at the first state.
        var state: ControllerSnapshot? = pacer.next(SystemClock.uptimeMillis()) ?: fingers.snapshot()
        while (true) {
            state?.let { output.gamepad(it, type) }
            delay(GamepadPacer.MIN_GAP_MS)
            state = pacer.next(SystemClock.uptimeMillis())
        }
    }
    DisposableEffect(output) {
        onDispose {
            output.gamepad(ControllerSnapshot(), type)
            output.gamepad(null, type)
        }
    }

    fun changed() {
        if (!physical) pacer.offer(fingers.snapshot())
    }
    fun press(bit: Int): (Boolean) -> Unit = { down ->
        if (down) haptics.vibrate(10)
        fingers.button(bit, down)
        changed()
    }
    fun pull(right: Boolean): (Boolean) -> Unit = { down ->
        if (down) haptics.vibrate(10)
        fingers.trigger(right, down)
        changed()
    }

    // A controller does not turn around with the language.
    CompositionLocalProvider(LocalLayoutDirection provides LayoutDirection.Ltr) {
        BoxWithConstraints(
            Modifier.fillMaxSize().windowInsetsPadding(WindowInsets.displayCutout).padding(8.dp),
            contentAlignment = Alignment.Center
        ) {
            val u: Dp = min(min(maxWidth / 720, maxHeight / 340), 1.3.dp)
            AnimatedVisibility(!physical, enter = fadeIn(), exit = fadeOut()) {
                Row(Modifier.fillMaxSize(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                    Box(Modifier.size(u * 270, u * 340)) {
                        Trigger(labels.shoulders[1], Modifier.place(u, 0, 0, 90, 52), pull(false))
                        Trigger(labels.shoulders[0], Modifier.place(u, 100, 0, 90, 52), press(PadBits.L1))
                        PadButton(labels.shoulders[2], "Left stick button", Modifier.place(u, 204, 0, 54), press = press(PadBits.L3))
                        Stick("Left stick", u, Modifier.place(u, 0, 66, 140)) { x, y -> fingers.stick(false, x, y); changed() }
                        DPad(Modifier.place(u, 128, 200, 138)) { x, y -> fingers.dpad(x, y); changed() }
                    }
                    Box(Modifier.size(u * 270, u * 340)) {
                        PadButton(labels.shoulders[5], "Right stick button", Modifier.place(u, 12, 0, 54), press = press(PadBits.R3))
                        Trigger(labels.shoulders[3], Modifier.place(u, 80, 0, 90, 52), press(PadBits.R1))
                        Trigger(labels.shoulders[4], Modifier.place(u, 180, 0, 90, 52), pull(true))
                        val face = labels.faces
                        PadButton(face[3], face[3], Modifier.place(u, 172, 60, 54), press = press(PadBits.NORTH))
                        PadButton(face[2], face[2], Modifier.place(u, 118, 114, 54), press = press(PadBits.WEST))
                        PadButton(face[1], face[1], Modifier.place(u, 216, 114, 54), press = press(PadBits.EAST))
                        PadButton(face[0], face[0], Modifier.place(u, 172, 168, 54), press = press(PadBits.SOUTH))
                        Stick("Right stick", u, Modifier.place(u, 6, 196, 140)) { x, y -> fingers.stick(true, x, y); changed() }
                    }
                }
            }
            Column(
                Modifier.size(u * 180, u * 340),
                verticalArrangement = Arrangement.spacedBy(8.dp, Alignment.CenterVertically),
                horizontalAlignment = Alignment.CenterHorizontally
            ) {
                TextButton(onClick = onExit) { Text("Close") }
                TextButton(onClick = { repository.update { it.copy(gamepadType = 3 - type) } }) { Text(labels.name) }
                if (physical) {
                    Text("Controller in use", color = MaterialTheme.colorScheme.onSurfaceVariant)
                } else {
                    val small = MaterialTheme.shapes.small
                    Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                        PadButton(labels.select, labels.select, Modifier.size(u * 56, u * 48), small, press(PadBits.SELECT))
                        PadButton(labels.guide, "Guide", Modifier.size(u * 56, u * 48), small, press(PadBits.GUIDE))
                        PadButton(labels.start, labels.start, Modifier.size(u * 56, u * 48), small, press(PadBits.START))
                    }
                }
            }
        }
    }
}
