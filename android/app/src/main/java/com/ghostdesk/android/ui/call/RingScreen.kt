package com.ghostdesk.android.ui.call

import android.content.Context
import android.content.Intent
import android.os.Build
import android.os.Bundle
import android.view.WindowManager
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.call.CallPhase
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.theme.GhostDeskTheme
import com.ghostdesk.android.theme.dialogHairline
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.ui.shell.Avatar

/** Somebody is calling. */
@Composable
internal fun RingScreen(name: String, onAnswer: () -> Unit, onDecline: () -> Unit, person: String = "") =
    Surface(Modifier.fillMaxSize(), color = MaterialTheme.colorScheme.background) {
        Column(
            Modifier.safeDrawingPadding().padding(24.dp), horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.spacedBy(24.dp, Alignment.CenterVertically)
        ) {
            Avatar(name, null, 96.dp, person = person)
            Text(
                "$name is calling", Modifier.semantics { heading() }, style = MaterialTheme.typography.titleLarge,
                textAlign = TextAlign.Center
            )
            Row(horizontalArrangement = Arrangement.spacedBy(16.dp)) {
                TextButton(onDecline, Modifier.tvFocus(), shape = MaterialTheme.shapes.small) { Text("Decline") }
                Button(onAnswer, Modifier.tvFocus(), shape = MaterialTheme.shapes.small) { Text("Answer") }
            }
        }
    }

/** On a TV, which has no ringing screen: a question. */
@Composable
internal fun RingDialog(name: String, onAnswer: () -> Unit, onDecline: () -> Unit) = AlertDialog(
    onDismissRequest = {},
    modifier = Modifier.dialogHairline(),
    containerColor = MaterialTheme.colorScheme.surfaceContainer,
    tonalElevation = 0.dp,
    title = { Text("$name is calling") },
    dismissButton = { TextButton(onDecline, Modifier.tvFocus()) { Text("Decline") } },
    confirmButton = { TextButton(onAnswer, Modifier.tvFocus()) { Text("Answer") } }
)

/** Over the lock screen: what the notification of a ringing call opens, and the call that was answered there. */
class CallRingActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (Build.VERSION.SDK_INT >= 27) {
            setShowWhenLocked(true)
            setTurnScreenOn(true)
        } else {
            @Suppress("DEPRECATION")
            window.addFlags(WindowManager.LayoutParams.FLAG_SHOW_WHEN_LOCKED or WindowManager.LayoutParams.FLAG_TURN_SCREEN_ON)
        }
        val settings = NearbyHub.settings(this).settings.value
        val answering = savedInstanceState == null && intent.getBooleanExtra(ANSWER, false)
        setContent {
            GhostDeskTheme(themeMode = settings.themeMode) {
                val calls = NearbyHub.calls
                val state by calls.state.collectAsState()
                val microphone = askThen()
                fun answer() = microphone { calls.answer() }
                LaunchedEffect(Unit) { if (answering) answer() }
                LaunchedEffect(state.phase) { if (state.phase == CallPhase.IDLE) finish() }
                when (state.phase) {
                    CallPhase.RINGING_IN -> RingScreen(nearbyPlain(state.name), ::answer, calls::hangUp, state.contact)
                    CallPhase.IDLE -> Unit
                    else -> CallScreen(::finish)
                }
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

    companion object {
        private const val ANSWER = "answer"

        fun intent(context: Context, answer: Boolean): Intent = Intent(context, CallRingActivity::class.java)
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_SINGLE_TOP)
            .putExtra(ANSWER, answer)
    }
}
