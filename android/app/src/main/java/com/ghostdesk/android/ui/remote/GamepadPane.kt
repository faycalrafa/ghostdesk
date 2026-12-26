package com.ghostdesk.android.ui.remote

import android.app.Activity
import android.content.Context
import android.content.pm.ActivityInfo
import android.hardware.input.InputManager
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.displayCutout
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.unit.dp
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.remote.ControllerSnapshot
import com.ghostdesk.android.remote.GamepadPacer
import com.ghostdesk.android.remote.RemoteKeys
import com.ghostdesk.android.remote.RemoteOutput
import com.ghostdesk.android.theme.DarkCanvas
import com.ghostdesk.android.theme.GhostDeskTheme
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState
import com.ghostdesk.android.ui.viewer.ViewerHaptics
import kotlinx.coroutines.delay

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

/** The keys and mouse buttons of the Generic gamepad, so that none stays down on the other device. */
internal class PadHeld(private val output: RemoteOutput) {
    private val keys = mutableSetOf<String>()
    private val buttons = mutableSetOf<Int>()

    fun key(code: String, down: Boolean) {
        if (if (down) keys.add(code) else keys.remove(code)) output.key(code, 0, down)
    }

    fun mouse(button: Int, down: Boolean) {
        if (if (down) buttons.add(button) else buttons.remove(button)) output.button(button, down)
    }

    fun releaseAll() {
        keys.toList().forEach { key(it, false) }
        buttons.toList().forEach { mouse(it, false) }
    }
}

/** The controller to be on the other device; null for none. A real one has no keys, so it goes as an Xbox one. */
internal fun virtualPad(type: Int, physical: Boolean): Int? = when {
    type != PAD_GENERIC -> if (type == 2) 2 else 1
    physical -> 1
    else -> null
}

/** The viewer's game controller on the whole screen. [onExit] goes back to the other controls. */
@Composable
fun GamepadPane(output: RemoteOutput, onExit: () -> Unit) {
    val context = LocalContext.current
    val repository = remember { NearbyHub.settings(context) }
    val settings by repository.settings.collectAsState()
    val pacer = remember(output) { GamepadPacer() }
    val held = remember(output) { PadHeld(output) }
    val link = remember { PadPageLink() }
    var physical by remember(output) { mutableStateOf(false) }
    var failed by remember { mutableStateOf(false) }
    val exit by rememberUpdatedState(onExit)
    val type = virtualPad(settings.gamepadType, physical)
    WholeScreen()
    BackHandler { if (failed) onExit() else link.back(onExit) }

    DisposableEffect(pacer) {
        val pad = PhysicalPad(pacer::offer) { physical = it }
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
        if (type == null) return@LaunchedEffect
        // The other device makes the controller at the first state.
        var state: ControllerSnapshot? = pacer.next(SystemClock.uptimeMillis()) ?: ControllerSnapshot()
        while (true) {
            state?.let { output.gamepad(it, type) }
            delay(GamepadPacer.MIN_GAP_MS)
            state = pacer.next(SystemClock.uptimeMillis())
        }
    }
    DisposableEffect(output, type) {
        onDispose {
            if (type != null) {
                output.gamepad(ControllerSnapshot(), type)
                output.gamepad(null, type)
            }
        }
    }
    DisposableEffect(held) { onDispose { held.releaseAll() } }

    val events = remember(pacer, held) {
        object : PadEvents {
            private val haptics = ViewerHaptics(context)
            override fun pad(state: ControllerSnapshot) {
                if (!physical) pacer.offer(state)
            }
            override fun key(code: String, down: Boolean) = held.key(code, down)
            override fun mouse(button: Int, down: Boolean) = held.mouse(button, down)
            override fun vibrate(ms: Int) = haptics.vibrate(ms)
            override fun preset(type: Int) {
                if (type != repository.settings.value.gamepadType) repository.update { it.copy(gamepadType = type) }
            }
            override fun close() = exit()
        }
    }
    // The page is dark like the viewer, also when the app is light.
    GhostDeskTheme {
        Box(Modifier.fillMaxSize().background(DarkCanvas), contentAlignment = Alignment.Center) {
            if (failed) {
                GhostState(
                    GhostMood.CALM, "No gamepad", "The gamepad could not be shown.",
                    Modifier.verticalScroll(rememberScrollState()).padding(24.dp)
                ) { Button(onClick = onExit) { Text("Close") } }
            } else {
                PadPage(
                    settings.gamepadType.coerceIn(1, PAD_GENERIC), physical, link, events, onFailed = { failed = true },
                    modifier = Modifier.fillMaxSize().windowInsetsPadding(WindowInsets.displayCutout)
                )
            }
        }
    }
}
