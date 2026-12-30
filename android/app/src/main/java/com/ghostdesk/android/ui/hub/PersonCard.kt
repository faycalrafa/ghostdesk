package com.ghostdesk.android.ui.hub

import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.background
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Check
import androidx.compose.material.icons.outlined.Close
import androidx.compose.material.icons.outlined.PersonAdd
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.data.MachineStatus
import com.ghostdesk.android.theme.CodeTextStyle
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.theme.ltr
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.ui.shell.Avatar

/** What a person's card and sheet do; [onAdd] is null while nobody can be asked. */
data class PersonActions(
    val onStranger: () -> Unit = {},
    val onAdd: (() -> Unit)? = null,
    val onAccept: () -> Unit = {},
    val onRefuse: () -> Unit = {},
    val onTakeBack: () -> Unit = {},
    val onChat: () -> Unit = {},
    val onCall: () -> Unit = {},
    val onControl: (Boolean) -> Unit = {},
    val onEnd: () -> Unit = {}
)

/** The one line under a person's name; empty when the code alone is shown. */
internal fun personStatus(person: HubPerson, waiting: Boolean): String = when {
    person.asked == Ask.GOT -> "Wants to be friends"
    person.asked == Ask.SENT -> "Asked · waits for an answer"
    waiting -> "Connecting…"
    person.friend && person.online && person.way.isNotEmpty() -> "Online · ${person.way}"
    !person.friend && person.code.isNotEmpty() -> ""
    person.online -> "Online"
    else -> "Offline"
}

/** A dot for whether the person is in reach, and one line about them. */
@Composable
internal fun PersonLine(online: Boolean, text: String) = Row(verticalAlignment = Alignment.CenterVertically) {
    val dim = MaterialTheme.colorScheme.onSurfaceVariant
    Box(Modifier.size(7.dp).clip(CircleShape).background(if (online) LocalAppTokens.current.success else dim))
    Spacer(Modifier.width(6.dp))
    Text(text, style = MaterialTheme.typography.labelSmall, color = dim, maxLines = 3, overflow = TextOverflow.Ellipsis)
}

/** A friend, somebody who asks, or a stranger nearby. */
@Composable
internal fun PersonCard(
    person: HubPerson, statuses: Map<String, MachineStatus>, waiting: Set<String>, actionsFor: (HubItem) -> HubActions,
    actions: PersonActions,
    /** A device of theirs has a walkie-talkie channel open. */
    radio: Boolean = false
) {
    var sheet by remember { mutableStateOf(false) }
    if (sheet) PersonSheet(person, statuses, waiting, actionsFor, actions) { sheet = false }
    val open: () -> Unit = { if (person.friend) sheet = true else actions.onStranger() }
    val longTarget = person.items.firstOrNull { it.device != null } ?: person.items.firstOrNull()
    val longAction = longTarget?.let { actionsFor(it).onConnection }
    Surface(
        modifier = @OptIn(ExperimentalFoundationApi::class) Modifier.fillMaxWidth().tvFocus(MaterialTheme.shapes.medium).clip(MaterialTheme.shapes.medium)
            .combinedClickable(onLongClickLabel = "Connection", onLongClick = longAction, onClick = open),
        shape = MaterialTheme.shapes.medium,
        color = MaterialTheme.colorScheme.surfaceContainer,
        border = hairlineBorder()
    ) {
        Row(
            modifier = Modifier.fillMaxWidth().padding(start = 16.dp, top = 12.dp, bottom = 12.dp, end = 6.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Avatar(person.name, null, 44.dp, person = person.key)
            Spacer(Modifier.width(14.dp))
            Column(Modifier.weight(1f)) {
                Text(
                    person.name, style = MaterialTheme.typography.titleMedium, color = MaterialTheme.colorScheme.onSurface,
                    maxLines = 2, overflow = TextOverflow.Ellipsis
                )
                val status = personStatus(person, person.items.any { it.key in waiting })
                if (status != "Wants to be friends" && person.asked != Ask.SENT && person.code.isNotEmpty()) {
                    Spacer(Modifier.height(2.dp))
                    Text(person.code, style = CodeTextStyle.ltr(), color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 3, overflow = TextOverflow.Ellipsis)
                }
                if (status.isNotEmpty()) {
                    Spacer(Modifier.height(4.dp))
                    PersonLine(person.online, status)
                }
            }
            if (radio) RadioMark()
            when {
                person.asked == Ask.GOT -> {
                    PersonButton(Icons.Outlined.Check, "Accept ${person.name}", actions.onAccept)
                    PersonButton(Icons.Outlined.Close, "Refuse ${person.name}", actions.onRefuse)
                }
                person.asked == Ask.SENT -> PersonButton(Icons.Outlined.Close, "Take the request back", actions.onTakeBack)
                !person.friend -> actions.onAdd?.let { PersonButton(Icons.Outlined.PersonAdd, "Add ${person.name} as a friend", it) }
            }
        }
    }
}

@Composable
private fun PersonButton(icon: ImageVector, name: String, onClick: () -> Unit) = IconButton(onClick, Modifier.tvFocus(CircleShape)) {
    Icon(icon, contentDescription = name, tint = MaterialTheme.colorScheme.onSurfaceVariant)
}
