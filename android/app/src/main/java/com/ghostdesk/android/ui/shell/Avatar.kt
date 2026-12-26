package com.ghostdesk.android.ui.shell

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.hairlineBorder
import java.text.BreakIterator

/** The first sign of a name as one grapheme: an emoji or a letter with its marks stays whole. */
internal fun initial(name: String): String {
    val trimmed = name.trim()
    if (trimmed.isEmpty()) return ""
    val at = BreakIterator.getCharacterInstance().apply { setText(trimmed) }
    at.first()
    return trimmed.substring(0, at.next()).uppercase()
}

/** A person in a chat, with a dot for whether they are in reach; null for no dot. The name stands beside it. */
@Composable
internal fun Avatar(name: String, online: Boolean?, size: Dp, modifier: Modifier = Modifier) {
    val colors = MaterialTheme.colorScheme
    Box(modifier.size(size).clearAndSetSemantics {}) {
        Box(
            Modifier.size(size).background(colors.primaryContainer, CircleShape).border(hairlineBorder(), CircleShape),
            contentAlignment = Alignment.Center
        ) {
            Text(initial(name), style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.SemiBold, color = colors.onSurface)
        }
        if (online != null) Box(
            Modifier.align(Alignment.BottomEnd).offset(2.dp, 2.dp).size(12.dp).background(colors.surface, CircleShape),
            contentAlignment = Alignment.Center
        ) {
            Box(Modifier.size(8.dp).background(if (online) LocalAppTokens.current.success else colors.onSurfaceVariant, CircleShape))
        }
    }
}
