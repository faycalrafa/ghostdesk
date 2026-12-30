package com.ghostdesk.android.ui.shell

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.IntrinsicSize
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material.icons.automirrored.outlined.KeyboardArrowRight
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.theme.panelEdge
import com.ghostdesk.android.theme.tvFocus

/**
 * The bar of every page and part of the app; [onBack] only where there is a page below. [lead] stands before the title,
 * [state] in a line under it.
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun PageBar(
    title: String, onBack: (() -> Unit)? = null, lead: (@Composable () -> Unit)? = null, state: String? = null,
    actions: @Composable RowScope.() -> Unit = {}
) = TopAppBar(
    modifier = Modifier.panelEdge(atTop = false),
    colors = TopAppBarDefaults.topAppBarColors(
        containerColor = MaterialTheme.colorScheme.surface, titleContentColor = MaterialTheme.colorScheme.onSurface
    ),
    title = {
        Row(verticalAlignment = Alignment.CenterVertically) {
            if (lead != null) {
                lead()
                Spacer(Modifier.width(12.dp))
            }
            Column {
                Text(
                    title, style = MaterialTheme.typography.titleLarge, maxLines = 1, overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.semantics { heading() }
                )
                if (state != null) Text(
                    state, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 1
                )
            }
        }
    },
    navigationIcon = {
        if (onBack != null) IconButton(onBack, Modifier.tvFocus()) {
            Icon(Icons.AutoMirrored.Outlined.ArrowBack, contentDescription = "Back")
        }
    },
    actions = actions
)

/** The picture at the start of a card or row. */
@Composable
internal fun IconTile(icon: ImageVector, modifier: Modifier = Modifier, tint: Color = MaterialTheme.colorScheme.onSurface) =
    Box(modifier.size(40.dp).background(MaterialTheme.colorScheme.primaryContainer, MaterialTheme.shapes.small), contentAlignment = Alignment.Center) {
        Icon(icon, contentDescription = null, tint = tint, modifier = Modifier.size(20.dp))
    }

/** A card with a picture, a title and lines below it, which opens something. Without [onClick] it is there but cannot be used. */
@Composable
internal fun PageRow(
    icon: ImageVector, title: String, onClick: (() -> Unit)?, modifier: Modifier = Modifier, tint: Color = MaterialTheme.colorScheme.onSurface,
    trailing: (@Composable () -> Unit)? = if (onClick != null) ({ Chevron() }) else null, lines: @Composable ColumnScope.() -> Unit = {}
) = Surface(
    modifier.fillMaxWidth().tvFocus(MaterialTheme.shapes.medium).clip(MaterialTheme.shapes.medium)
        .clickable(enabled = onClick != null, role = Role.Button) { onClick?.invoke() },
    shape = MaterialTheme.shapes.medium, color = MaterialTheme.colorScheme.surfaceContainer, border = hairlineBorder()
) {
    Row(
        Modifier.heightIn(min = 72.dp).padding(start = 16.dp, end = 12.dp, top = 12.dp, bottom = 12.dp).alpha(if (onClick == null) 0.6f else 1f),
        verticalAlignment = Alignment.CenterVertically
    ) {
        IconTile(icon, tint = tint)
        Spacer(Modifier.width(14.dp))
        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
            Text(
                title, style = MaterialTheme.typography.titleMedium, color = MaterialTheme.colorScheme.onSurface, maxLines = 2,
                overflow = TextOverflow.Ellipsis
            )
            lines()
        }
        if (trailing != null) {
            Spacer(Modifier.width(8.dp))
            trailing()
        }
    }
}

@Composable
internal fun RowLine(text: String, color: Color = MaterialTheme.colorScheme.onSurfaceVariant, lines: Int = 2) =
    Text(text, style = MaterialTheme.typography.bodySmall, color = color, maxLines = lines, overflow = TextOverflow.Ellipsis)

@Composable
private fun Chevron() = Icon(
    Icons.AutoMirrored.Outlined.KeyboardArrowRight, contentDescription = null, tint = MaterialTheme.colorScheme.onSurfaceVariant,
    modifier = Modifier.size(20.dp)
)

/** One of a few, side by side and equally large, also where one of them needs two lines. */
@Composable
internal fun Segments(choices: List<String>, chosen: Int, modifier: Modifier = Modifier, onChoose: (Int) -> Unit) {
    val colors = MaterialTheme.colorScheme
    Row(
        modifier.fillMaxWidth().height(IntrinsicSize.Min).background(colors.surfaceContainer, MaterialTheme.shapes.medium)
            .border(hairlineBorder(), MaterialTheme.shapes.medium).padding(4.dp).selectableGroup(),
        horizontalArrangement = Arrangement.spacedBy(4.dp)
    ) {
        for ((at, title) in choices.withIndex()) Box(
            Modifier.weight(1f).fillMaxHeight().heightIn(min = 48.dp).tvFocus().clip(MaterialTheme.shapes.small)
                .background(if (at == chosen) colors.primaryContainer else Color.Transparent)
                .selectable(at == chosen, role = Role.Tab) { onChoose(at) }.padding(horizontal = 6.dp, vertical = 4.dp),
            contentAlignment = Alignment.Center
        ) {
            Text(
                title, style = MaterialTheme.typography.labelLarge, textAlign = TextAlign.Center,
                color = if (at == chosen) colors.onSurface else colors.onSurfaceVariant
            )
        }
    }
}
