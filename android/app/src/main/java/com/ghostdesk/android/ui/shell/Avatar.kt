package com.ghostdesk.android.ui.shell

import android.util.LruCache
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.produceState
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.face.faceShown
import com.ghostdesk.android.theme.LocalAppTokens
import com.ghostdesk.android.theme.hairlineBorder
import java.text.BreakIterator
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

/** The first sign of a name as one grapheme: an emoji or a letter with its marks stays whole. */
internal fun initial(name: String): String {
    val trimmed = name.trim()
    if (trimmed.isEmpty()) return ""
    val at = BreakIterator.getCharacterInstance().apply { setText(trimmed) }
    at.first()
    return trimmed.substring(0, at.next()).uppercase()
}

/** The decoded pictures, by sha. */
private val pictures by lazy { LruCache<String, ImageBitmap>(64) }

/** The picture of [person]; null until it is decoded, or without one. */
@Composable
private fun picture(person: String): ImageBitmap? {
    val service = faceShown.collectAsState().value
    if (person.isEmpty() || service == null) return null
    val sha = service.faces.collectAsState().value[person] ?: return null
    val decoded by produceState<Pair<String, ImageBitmap?>?>(null, sha) {
        value = sha to (pictures.get(sha) ?: withContext(Dispatchers.IO) {
            service.bitmap(person)?.asImageBitmap()?.also { pictures.put(sha, it) }
        })
    }
    return decoded?.takeIf { it.first == sha }?.second
}

/**
 * A person, with a dot for whether they are in reach; null for no dot. The name stands beside it, the picture of
 * [person] fills the circle, and the first letter stands for one who has none.
 */
@Composable
internal fun Avatar(name: String, online: Boolean?, size: Dp, modifier: Modifier = Modifier, person: String = "") {
    val face = picture(person)
    val colors = MaterialTheme.colorScheme
    Box(modifier.size(size).clearAndSetSemantics {}) {
        Box(
            Modifier.size(size).background(colors.primaryContainer, CircleShape).border(hairlineBorder(), CircleShape),
            contentAlignment = Alignment.Center
        ) {
            if (face == null) Text(
                initial(name), style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.SemiBold, color = colors.onSurface
            ) else Image(face, null, Modifier.size(size).clip(CircleShape).border(hairlineBorder(), CircleShape), contentScale = ContentScale.Crop)
        }
        if (online != null) Box(
            Modifier.align(Alignment.BottomEnd).offset(2.dp, 2.dp).size(12.dp).background(colors.surface, CircleShape),
            contentAlignment = Alignment.Center
        ) {
            Box(Modifier.size(8.dp).background(if (online) LocalAppTokens.current.success else colors.onSurfaceVariant, CircleShape))
        }
    }
}
