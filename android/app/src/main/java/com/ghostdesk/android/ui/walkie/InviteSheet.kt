package com.ghostdesk.android.ui.walkie

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Check
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.nearby.NearbyDevice
import com.ghostdesk.android.nearby.NearbyFriend
import com.ghostdesk.android.nearby.NearbyPaired
import com.ghostdesk.android.nearby.nearbyPlain
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.ui.ghost.GhostMood
import com.ghostdesk.android.ui.ghost.GhostState
import com.ghostdesk.android.ui.hub.deviceIcon
import com.ghostdesk.android.ui.shell.AppSheet
import com.ghostdesk.android.walkie.WALKIE_CALLSIGN_MAX
import com.ghostdesk.android.walkie.WalkieMember
import com.ghostdesk.android.walkie.walkieText

/** In the order of the list. */
internal enum class InviteState { CAN, ASKED, INSIDE, OFFLINE }

internal data class InviteRow(val id: String, val name: String, val type: String, val state: InviteState)

/**
 * Own devices and friends, also those that are away, but never this phone nor a stranger. A member is known only by its
 * callsign: when that is not the name of a device, the device can still be invited.
 */
internal fun inviteRows(
    devices: List<NearbyDevice>, paired: List<NearbyPaired>, friends: List<NearbyFriend>, members: List<WalkieMember>, asked: Set<String>
): List<InviteRow> {
    val here = devices.associateBy { it.id }
    val inside = members.filter { !it.you }.map { it.callsign }.toSet()
    val known = paired.map { Triple(it.id, it.name, it.type) } + friends.map { Triple(it.id, it.name, it.type) }
    return known.distinctBy { it.first }.map { (id, stored, type) ->
        val name = here[id]?.name ?: stored
        val state = when {
            walkieText(name, WALKIE_CALLSIGN_MAX).second in inside -> InviteState.INSIDE
            id !in here -> InviteState.OFFLINE
            id in asked -> InviteState.ASKED
            else -> InviteState.CAN
        }
        InviteRow(id, nearbyPlain(name), here[id]?.type ?: type, state)
    }.sortedWith(compareBy({ it.state }, { it.name.lowercase() }))
}

/** [onInvite] returns what is wrong, which is then said in that row. */
@Composable
internal fun InviteSheet(channel: String, rows: List<InviteRow>, onInvite: (String) -> String?, onDismiss: () -> Unit) {
    AppSheet(onDismiss) {
        Text(
            "Invite to ${nearbyPlain(channel)}", Modifier.padding(bottom = 8.dp).semantics { heading() },
            style = MaterialTheme.typography.titleLarge
        )
        if (rows.isEmpty()) GhostState(
            GhostMood.CALM, "Nobody to invite yet", "Pair a device or add a friend first. They then stand here.",
            Modifier.fillMaxWidth().padding(vertical = 16.dp)
        )
        val problems = remember { mutableStateMapOf<String, String>() }
        for (row in rows) key(row.id) {
            InviteLine(row, problems[row.id]) {
                val problem = onInvite(row.id)
                if (problem == null) problems.remove(row.id) else problems[row.id] = problem
            }
        }
    }
}

@Composable
private fun InviteLine(row: InviteRow, problem: String?, onInvite: () -> Unit) {
    val colors = MaterialTheme.colorScheme
    val away = row.state == InviteState.OFFLINE
    Row(
        Modifier.fillMaxWidth().heightIn(min = 56.dp).padding(vertical = 4.dp).alpha(if (away) 0.6f else 1f)
            .semantics(mergeDescendants = row.state != InviteState.CAN) {},
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(14.dp)
    ) {
        Box(Modifier.size(40.dp).background(colors.surfaceContainer, CircleShape), contentAlignment = Alignment.Center) {
            Icon(deviceIcon(row.type), contentDescription = null, tint = if (away) colors.onSurfaceVariant else colors.onSurface, modifier = Modifier.size(20.dp))
        }
        Column(Modifier.weight(1f)) {
            Text(row.name, style = MaterialTheme.typography.titleMedium, maxLines = 2, overflow = TextOverflow.Ellipsis)
            if (problem != null) Text(
                problem, style = MaterialTheme.typography.bodySmall, color = colors.onSurface,
                modifier = Modifier.semantics { liveRegion = LiveRegionMode.Polite }
            )
        }
        when (row.state) {
            InviteState.CAN -> Button(
                onInvite, Modifier.tvFocus().heightIn(min = 48.dp).semantics { contentDescription = "Invite ${row.name}" },
                shape = MaterialTheme.shapes.small, colors = ButtonDefaults.buttonColors()
            ) { Text("Invite") }
            InviteState.ASKED -> Note("Invited", colors.onSurface, Icons.Outlined.Check)
            InviteState.INSIDE -> Note("In the channel", colors.onSurface)
            InviteState.OFFLINE -> Note("Offline", colors.onSurfaceVariant)
        }
    }
}

@Composable
private fun Note(text: String, color: Color, icon: ImageVector? = null) = Row(
    verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)
) {
    if (icon != null) Icon(icon, contentDescription = null, tint = color, modifier = Modifier.size(16.dp))
    Text(text, style = MaterialTheme.typography.labelLarge, color = color)
}
