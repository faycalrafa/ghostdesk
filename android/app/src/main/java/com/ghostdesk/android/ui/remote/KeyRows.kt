package com.ghostdesk.android.ui.remote

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.KeyboardArrowLeft
import androidx.compose.material.icons.automirrored.outlined.KeyboardArrowRight
import androidx.compose.material.icons.outlined.KeyboardArrowDown
import androidx.compose.material.icons.outlined.KeyboardArrowUp
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.remote.RemoteOutput
import com.ghostdesk.android.remote.RemoteWire
import com.ghostdesk.android.remote.StickyKeys
import com.ghostdesk.android.remote.StickyState
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.ui.viewer.ViewerHaptics
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

/** A key by its DOM code. [name] is read aloud, [label] or [icon] is drawn. */
internal class KeySpec(val code: String, val label: String, val name: String = label, val icon: ImageVector? = null)

/** What the upper row shows. */
internal enum class KeyMode { NORMAL, FN, F }

private val NORMAL = listOf(
    KeySpec("Escape", "Esc", "Escape"), KeySpec("Tab", "Tab"),
    KeySpec("ArrowLeft", "", "Left arrow", Icons.AutoMirrored.Outlined.KeyboardArrowLeft),
    KeySpec("ArrowUp", "", "Up arrow", Icons.Outlined.KeyboardArrowUp),
    KeySpec("ArrowDown", "", "Down arrow", Icons.Outlined.KeyboardArrowDown),
    KeySpec("ArrowRight", "", "Right arrow", Icons.AutoMirrored.Outlined.KeyboardArrowRight),
    KeySpec("Delete", "Del", "Delete")
)
private val FUNCTION = listOf(
    KeySpec("Home", "Home"), KeySpec("End", "End"), KeySpec("PageUp", "PgUp", "Page up"), KeySpec("PageDown", "PgDn", "Page down"),
    KeySpec("Insert", "Ins", "Insert"), KeySpec("PrintScreen", "PrtSc", "Print screen"), KeySpec("Backspace", "Bksp", "Backspace")
)
private val F_KEYS = (1..12).map { KeySpec("F$it", "F$it") }

private val MODIFIERS = listOf(
    Triple(RemoteWire.CTRL, "Ctrl", "Control"), Triple(RemoteWire.ALT, "Alt", "Alt"), Triple(RemoteWire.SHIFT, "Shift", "Shift"),
    Triple(RemoteWire.META, "Super", "Super")
)

private val REPEATED = setOf("ArrowLeft", "ArrowUp", "ArrowDown", "ArrowRight", "Delete", "Backspace")
private val CAP = 48.dp // what a finger can hit; 44 dp of it are drawn
private val CAP_GAP = 2.dp
private const val LABEL_SCALE = 1.15f

/** The keys of [KeyRows] that are down. Each keeps the modifiers it went down with. Main thread. */
internal class KeyPresser(
    private val scope: CoroutineScope, private val output: RemoteOutput, private val sticky: StickyKeys, private val buzz: () -> Unit
) {
    private class Down(val mods: Int, val repeat: Job?)

    private val pressed = mutableMapOf<String, Down>()

    fun hold(code: String, down: Boolean) = if (down) press(code) else release(code)

    private fun press(code: String) {
        if (code in pressed) return
        buzz()
        val mods = sticky.mods
        output.key(code, mods, true)
        pressed[code] = Down(mods, if (code !in REPEATED) null else scope.launch {
            delay(FIRST_REPEAT_MS)
            while (true) {
                output.key(code, mods, false)
                output.key(code, mods, true)
                delay(NEXT_REPEAT_MS)
            }
        })
    }

    private fun release(code: String) {
        val down = pressed.remove(code) ?: return
        down.repeat?.cancel()
        output.key(code, down.mods, false)
        sticky.used()
    }

    fun releaseAll() = pressed.keys.toList().forEach(::release)
}

/** Two rows that a phone's keyboard does not have: keys, and below them what changes them. */
@Composable
internal fun KeyRows(
    output: RemoteOutput, sticky: StickyKeys, mode: KeyMode, onMode: (KeyMode) -> Unit, modifier: Modifier = Modifier
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val haptics = remember { ViewerHaptics(context) }
    val presser = remember(output, sticky) { KeyPresser(scope, output, sticky) { haptics.vibrate(8) } }
    DisposableEffect(presser) { onDispose { presser.releaseAll() } }
    fun switch(to: KeyMode) {
        haptics.vibrate(8)
        presser.releaseAll()
        onMode(if (mode == to) KeyMode.NORMAL else to)
    }
    // The arrows and the order of the keys do not turn around with the language.
    // A key has a fixed width, so its label grows only as far as it fits; its name is read aloud in full.
    val density = LocalDensity.current
    CompositionLocalProvider(
        LocalLayoutDirection provides LayoutDirection.Ltr,
        LocalDensity provides Density(density.density, density.fontScale.coerceAtMost(LABEL_SCALE))
    ) {
        Column(modifier) {
            KeyRow(
                when (mode) {
                    KeyMode.NORMAL -> NORMAL
                    KeyMode.FN -> FUNCTION
                    KeyMode.F -> F_KEYS
                },
                presser::hold
            )
            Row(Modifier.fillMaxWidth()) {
                for ((bit, label, name) in MODIFIERS) {
                    val state = sticky[bit]
                    ModeCap(
                        label, name,
                        when (state) {
                            StickyState.OFF -> "Off"
                            StickyState.ONCE -> "Held for the next key"
                            StickyState.LOCKED -> "Held"
                        },
                        on = state != StickyState.OFF, locked = state == StickyState.LOCKED, Modifier.weight(1f)
                    ) {
                        haptics.vibrate(8)
                        sticky.tap(bit)
                    }
                }
                for ((to, label, name) in listOf(Triple(KeyMode.FN, "Fn", "More keys"), Triple(KeyMode.F, "F1–12", "Function keys"))) {
                    ModeCap(label, name, if (mode == to) "Shown" else "Not shown", mode == to, false, Modifier.weight(1f)) { switch(to) }
                }
            }
        }
    }
}

/** The keys side by side, or sideways to scroll when they would be too narrow for a finger. */
@Composable
private fun KeyRow(keys: List<KeySpec>, onHold: (String, Boolean) -> Unit) {
    BoxWithConstraints(Modifier.fillMaxWidth().height(CAP)) {
        if (maxWidth >= CAP * keys.size) {
            Row { for (key in keys) KeyCap(key, Modifier.weight(1f), onHold = { onHold(key.code, it) }) }
        } else {
            val width: Dp = maxOf(CAP, maxWidth / 6.5f) // half a key at the edge shows that there are more
            Row(Modifier.horizontalScroll(rememberScrollState())) {
                for (key in keys) KeyCap(key, Modifier.width(width), scrolls = true, onHold = { onHold(key.code, it) })
            }
        }
    }
}

/** One key. In a row that [scrolls] it goes only when tapped, or each swipe would press it. */
@Composable
private fun KeyCap(key: KeySpec, modifier: Modifier, scrolls: Boolean = false, onHold: (Boolean) -> Unit) {
    val content = @Composable {
        if (key.icon != null) Icon(key.icon, contentDescription = null, Modifier.size(22.dp))
        else Text(key.label, style = MaterialTheme.typography.labelMedium, maxLines = 1, softWrap = false)
    }
    val drawn = Modifier.fillMaxSize().padding(CAP_GAP)
    if (!scrolls) return HoldKey(key.name, onHold, modifier.height(CAP), drawn, MaterialTheme.shapes.small, content = content)
    Surface(
        modifier.height(CAP).padding(CAP_GAP).semantics { contentDescription = key.name }, shape = MaterialTheme.shapes.small,
        color = MaterialTheme.colorScheme.surfaceContainerHigh, contentColor = MaterialTheme.colorScheme.onSurface,
        border = hairlineBorder()
    ) {
        Box(
            Modifier.fillMaxSize().clickable(role = Role.Button) {
                onHold(true)
                onHold(false)
            },
            contentAlignment = Alignment.Center
        ) { content() }
    }
}

/** A key that changes others and stays down by itself: filled while it does, with a line below while it is locked. */
@Composable
private fun ModeCap(label: String, name: String, state: String, on: Boolean, locked: Boolean, modifier: Modifier, onTap: () -> Unit) {
    val colors = MaterialTheme.colorScheme
    val (fill, ink) = when {
        locked -> colors.primary to colors.onPrimary
        on -> colors.primary.copy(alpha = 0.22f) to colors.onSurface
        else -> colors.surfaceContainer to colors.onSurfaceVariant
    }
    Box(
        modifier.height(CAP)
            .clickable(onClick = onTap)
            .semantics(mergeDescendants = true) {
                role = Role.Button
                contentDescription = name
                stateDescription = state
            }
            .padding(CAP_GAP)
    ) {
        Surface(Modifier.fillMaxSize(), shape = MaterialTheme.shapes.small, color = fill, contentColor = ink, border = hairlineBorder()) {
            Box(contentAlignment = Alignment.Center) {
                Text(label, style = MaterialTheme.typography.labelMedium, maxLines = 1, softWrap = false)
                if (on) Box(
                    Modifier.align(Alignment.BottomCenter).padding(bottom = 5.dp)
                        .size(if (locked) 16.dp else 4.dp, if (locked) 2.dp else 4.dp).background(ink, CircleShape)
                )
            }
        }
    }
}
