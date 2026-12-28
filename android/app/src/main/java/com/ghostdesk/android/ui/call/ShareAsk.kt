package com.ghostdesk.android.ui.call

import android.content.Context
import android.content.Intent
import android.media.projection.MediaProjectionManager
import android.os.Build
import android.os.Bundle
import android.provider.Settings
import androidx.activity.ComponentActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Column
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.DialogProperties
import androidx.lifecycle.compose.LifecycleResumeEffect
import com.ghostdesk.android.call.CallPhase
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.remote.RemoteAccessibilityService
import com.ghostdesk.android.theme.GhostDeskTheme
import com.ghostdesk.android.theme.dialogHairline
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.ui.nearby.DialogCover
import com.ghostdesk.android.ui.nearby.rememberSettled

/** Android's own question for the screen; [result] gets null when it was refused. */
@Composable
internal fun rememberProjection(result: (Intent?) -> Unit): () -> Unit {
    val context = LocalContext.current
    val launcher = rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) {
        result(it.data.takeIf { _ -> it.resultCode == android.app.Activity.RESULT_OK })
    }
    return { launcher.launch(context.getSystemService(MediaProjectionManager::class.java).createScreenCaptureIntent()) }
}

/** The other side of a call asks for this screen, or for this screen and control of it. */
@Composable
internal fun ShareAsk() {
    val calls = NearbyHub.calls
    val state by calls.state.collectAsState()
    val view by calls.view.collectAsState()
    val what = state.ask
    if (what.isEmpty()) return
    val name = nearbyPlain(state.name)
    val control = what == "control"
    var explain by rememberSaveable(state.id, what) { mutableStateOf(false) }
    var hands by rememberSaveable { mutableStateOf(RemoteAccessibilityService.hands() != null) }
    LifecycleResumeEffect(Unit) {
        hands = RemoteAccessibilityService.hands() != null
        onPauseOrDispose {}
    }
    val projection = rememberProjection { data ->
        if (data == null) calls.say(what, false) else calls.share(data) { calls.say(what, true) }
    }
    fun allow() {
        calls.agreeing(what)
        if (control && !hands) explain = true
        else if (view.screen) calls.say(what, true)
        else projection()
    }
    // Switched on while the page was open: the question goes on.
    LaunchedEffect(explain, hands) {
        if (explain && hands) {
            explain = false
            allow()
        }
    }
    // A look from an own device asks nothing but this.
    val look = state.screenMode && state.incoming
    LaunchedEffect(look, hands) { if (look && control && hands && view.screen) calls.say(what, true) }
    if (look && !explain && !(control && !hands)) return
    if (explain || look) Explain(name, { calls.agreeing(what) }) { calls.say(what, false) } else Question(
        if (control) "$name wants to see and control your screen." else "$name wants to see your screen.",
        if (control) "Allow control" else "Share screen", state.id + what, { calls.say(what, false) }, ::allow
    )
}

@Composable
private fun Question(title: String, yes: String, key: String, refuse: () -> Unit, allow: () -> Unit) {
    val ready by rememberSettled(key)
    val cover = DialogCover()
    AlertDialog(
        onDismissRequest = {},
        modifier = Modifier.dialogHairline(),
        containerColor = MaterialTheme.colorScheme.surfaceContainer,
        tonalElevation = 0.dp,
        shape = MaterialTheme.shapes.extraLarge,
        properties = DialogProperties(dismissOnBackPress = false, dismissOnClickOutside = false),
        title = { Text(title) },
        text = { Column { cover.Notice() } },
        dismissButton = { TextButton(refuse, Modifier.tvFocus(), enabled = ready) { Text("Not now") } },
        confirmButton = { TextButton(allow, cover.uncovered().tvFocus(), enabled = ready) { Text(yes) } }
    )
}

@Composable
private fun Explain(name: String, opening: () -> Unit, close: () -> Unit) {
    val context = LocalContext.current
    AlertDialog(
        onDismissRequest = close,
        modifier = Modifier.dialogHairline(),
        containerColor = MaterialTheme.colorScheme.surfaceContainer,
        tonalElevation = 0.dp,
        shape = MaterialTheme.shapes.extraLarge,
        title = { Text("To let $name control this phone, turn on Lightsout under Accessibility.") },
        text = {
            if (Build.VERSION.SDK_INT >= 33) Text("If it is greyed out: App info → ⋮ → Allow restricted settings.")
        },
        dismissButton = { TextButton(close, Modifier.tvFocus()) { Text("Cancel") } },
        confirmButton = { TextButton({ opening(); openAccessibility(context) }, Modifier.tvFocus()) { Text("Open settings") } }
    )
}

private fun openAccessibility(context: Context) {
    runCatching { context.startActivity(Intent(Settings.ACTION_ACCESSIBILITY_SETTINGS).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)) }
}

/** What the notification of a question about this screen opens. */
class CallShareActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val settings = NearbyHub.settings(this).settings.value
        setContent {
            GhostDeskTheme(themeMode = settings.themeMode) {
                val calls = NearbyHub.calls
                val state by calls.state.collectAsState()
                val view by calls.view.collectAsState()
                var started by rememberSaveable { mutableStateOf(false) }
                // A look: the notification was the question, Android's is the answer.
                val look = state.screenMode && state.phase == CallPhase.RINGING_IN
                val projection = rememberProjection { data -> if (data == null) calls.hangUp() else calls.share(data) }
                LaunchedEffect(look) {
                    if (look && !started) {
                        started = true
                        projection()
                    }
                }
                LaunchedEffect(state.phase, state.ask, view.screen) {
                    if (state.phase == CallPhase.IDLE || state.phase == CallPhase.OPEN && state.ask.isEmpty() && (view.screen || !started)) finish()
                }
                ShareAsk()
            }
        }
    }

    override fun onStart() {
        super.onStart()
        NearbyHub.appStarted(this)
    }

    override fun onStop() {
        NearbyHub.appStopped()
        super.onStop()
    }
}
