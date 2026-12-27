package com.ghostdesk.android.ui.nearby

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.DialogProperties
import com.ghostdesk.android.nearby.NEARBY_OWN_USER_WARNING
import com.ghostdesk.android.nearby.NearbyHub
import com.ghostdesk.android.nearby.NearbyPrompt
import com.ghostdesk.android.nearby.NearbyRelation
import com.ghostdesk.android.nearby.nearbyCode
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.nearby.nearbyPromptButtons
import com.ghostdesk.android.nearby.nearbyPromptHint
import com.ghostdesk.android.nearby.nearbyPromptSentence
import com.ghostdesk.android.nearby.nearbySameUser
import com.ghostdesk.android.nearby.nearbyVia
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.dialogHairline
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.tv.LocalTv
import com.ghostdesk.android.ui.ghost.GhostCanvas
import com.ghostdesk.android.ui.ghost.GhostMood
import kotlinx.serialization.json.JsonPrimitive

/** A request for a service. As [NearbyRequestDialog], it leaves only through its buttons, or when it ends by itself. */
@Composable
fun PromptDialog(prompt: NearbyPrompt, ownUser: String?, onAnswer: (accept: Boolean) -> Unit) {
    // A request to join names the channel, which only this device knows.
    val joins = prompt.service == "walkie" && (prompt.peer.args["op"] as? JsonPrimitive)?.content == "join"
    val channel = remember(prompt.id) { if (joins) NearbyHub.walkie.state.value.channel?.name.orEmpty() else "" }
    var ready by rememberSettled(prompt.id)
    val cover = remember { DialogCover() }
    val peer = prompt.peer
    val (yes, no) = if (joins) "Let in" to "Refuse" else nearbyPromptButtons(prompt.service)
    val tv = LocalTv.current
    val refuse = remember { FocusRequester() }
    // A button that cannot be pressed yet takes no focus.
    if (tv) LaunchedEffect(prompt.id, ready) { if (ready) runCatching { refuse.requestFocus() } }
    fun answer(accept: Boolean) {
        ready = false
        onAnswer(accept)
    }
    AlertDialog(
        modifier = Modifier.dialogHairline(),
        containerColor = MaterialTheme.colorScheme.surfaceContainer,
        tonalElevation = 0.dp,
        shape = MaterialTheme.shapes.extraLarge,
        properties = DialogProperties(dismissOnBackPress = false, dismissOnClickOutside = false),
        onDismissRequest = {},
        // The room above is for what reaches outside the ghost's box.
        icon = { GhostCanvas(GhostMood.CALM, Modifier.padding(top = 12.dp).size(72.dp)) },
        title = {
            Text(
                text = if (joins) {
                    val callsign = (peer.args["callsign"] as? JsonPrimitive)?.content.orEmpty()
                    "${nearbyPlain(callsign).ifEmpty { nearbyPlain(peer.name) }} wants to join ${nearbyPlain(channel).ifEmpty { "your channel" }}"
                } else "${nearbyPlain(peer.name)} ${nearbyPromptSentence(prompt)}",
                style = MaterialTheme.typography.titleLarge
            )
        },
        text = {
            Column(
                modifier = Modifier.verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(12.dp),
                horizontalAlignment = Alignment.Start
            ) {
                Column {
                    if (peer.user.isNotEmpty()) {
                        Text(
                            text = "Username ${nearbyPlain(peer.user)}",
                            style = MaterialTheme.typography.bodyMedium,
                            color = MaterialTheme.colorScheme.onSurface
                        )
                    }
                    Text(
                        text = "Code ${nearbyCode(peer.id).orEmpty()}${nearbyVia(peer.overTailnet)}",
                        style = CodeTextStyle,
                        color = MaterialTheme.colorScheme.onSurface
                    )
                    Text(
                        text = "The code must match the one on the other device. Anyone can use any name.",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant
                    )
                }
                nearbyPromptHint(prompt.service)?.let {
                    Text(it, style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurface)
                }
                cover.Notice()
                if (peer.relation != NearbyRelation.OWN && nearbySameUser(peer.user, ownUser)) {
                    Text(
                        text = NEARBY_OWN_USER_WARNING,
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.error
                    )
                }
            }
        },
        dismissButton = {
            OutlinedButton(
                onClick = { answer(false) },
                enabled = ready,
                modifier = Modifier.focusRequester(refuse).tvFocus().heightIn(min = 48.dp),
                shape = MaterialTheme.shapes.small,
                border = hairlineBorder()
            ) { Text(no) }
        },
        confirmButton = {
            Button(
                onClick = { answer(true) },
                enabled = ready,
                modifier = cover.uncovered().tvFocus().heightIn(min = 48.dp),
                shape = MaterialTheme.shapes.small
            ) { Text(yes) }
        }
    )
}
