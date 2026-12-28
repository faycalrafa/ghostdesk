package com.ghostdesk.android.ui.link

import android.content.ClipData
import android.content.ClipDescription
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.os.Build
import android.os.PersistableBundle
import android.os.SystemClock
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.link.LinkPhase
import com.ghostdesk.android.link.LinkShown
import com.ghostdesk.android.link.linkQuestion
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.ui.call.Question
import com.ghostdesk.android.ui.call.rememberProjection
import com.ghostdesk.android.ui.settings.SettingsCard
import com.ghostdesk.android.ui.settings.SettingsFrame
import kotlinx.coroutines.delay

private fun endWords(why: String) = when (why) {
    "expired" -> "The link was not used in time."
    "declined" -> "Not allowed. The link no longer works."
    "noway" -> "No direct way to the browser."
    "call" -> "A call ended the link."
    "timeout" -> "No answer in time. The link no longer works."
    "unavailable" -> "The screen cannot be shared."
    "stopped" -> "The link was stopped."
    else -> "The session ended."
}

/** Makes a control link and shows what became of it. */
@Composable
internal fun LinkPage(onBack: () -> Unit) {
    val hub = NearbyHub.extras.link
    val now by hub.shown.collectAsState()
    var wrong by remember { mutableStateOf<String?>(null) }
    SettingsFrame("Share a control link", onBack) {
        SettingsCard {
            Line("Whoever has this link can ask to see and control this phone from a browser. You say yes each time.")
        }
        SettingsCard { Line(wrong ?: stateLine(now)) }
        val context = LocalContext.current
        val button = Modifier.fillMaxWidth().tvFocus().heightIn(min = 48.dp)
        if (now.phase == LinkPhase.OPEN) {
            Button({ copy(context, now.url) }, button, shape = MaterialTheme.shapes.small) { Text("Copy") }
            Quiet("Share", button) { share(context, now.url) }
        }
        if (now.active) Quiet("Stop", button, hub::stop)
        else Button({ wrong = hub.create() }, button, shape = MaterialTheme.shapes.small) { Text("Create link") }
    }
}

@Composable
private fun stateLine(now: LinkShown): String {
    var clock by remember { mutableLongStateOf(SystemClock.elapsedRealtime()) }
    LaunchedEffect(now.phase) {
        while (now.phase == LinkPhase.OPEN) {
            clock = SystemClock.elapsedRealtime()
            delay(1_000)
        }
    }
    return when (now.phase) {
        LinkPhase.NONE -> "There is no link."
        LinkPhase.OPEN -> {
            val left = ((now.until - clock) / 1000).coerceAtLeast(0)
            "Waiting for a browser. The link works for another %d:%02d.".format(left / 60, left % 60)
        }
        LinkPhase.ASKED -> linkQuestion(now.name)
        LinkPhase.LIVE -> "${now.name} controls this phone in a browser."
        LinkPhase.ENDED -> endWords(now.why)
    }
}

@Composable
private fun Line(text: String) = Text(
    text, Modifier.padding(vertical = 12.dp), style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurface
)

@Composable
private fun Quiet(label: String, modifier: Modifier, onClick: () -> Unit) = OutlinedButton(
    onClick, modifier, shape = MaterialTheme.shapes.small, border = hairlineBorder(),
    colors = ButtonDefaults.outlinedButtonColors(contentColor = MaterialTheme.colorScheme.onSurface)
) { Text(label) }

private fun copy(context: Context, url: String) {
    val clip = ClipData.newPlainText("Control link", url)
    if (Build.VERSION.SDK_INT >= 33) {
        clip.description.extras = PersistableBundle().apply { putBoolean(ClipDescription.EXTRA_IS_SENSITIVE, true) }
    }
    context.getSystemService(ClipboardManager::class.java)?.setPrimaryClip(clip)
}

private fun share(context: Context, url: String) {
    val send = Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_TEXT, url)
    runCatching { context.startActivity(Intent.createChooser(send, null)) }
}

/** The question of a browser, above any screen: the owner's yes, then Android's. */
@Composable
internal fun LinkAsk() {
    val hub = NearbyHub.extras.link
    val now by hub.shown.collectAsState()
    // Kept while nothing is asked, so that Android's answer finds it.
    val projection = rememberProjection { data -> if (data != null) hub.share(data) else hub.refuse() }
    if (now.phase != LinkPhase.ASKED || now.agreed) return
    Question(linkQuestion(now.name), "Allow control", "link" + now.name, hub::refuse) {
        hub.agree()
        projection()
    }
}
