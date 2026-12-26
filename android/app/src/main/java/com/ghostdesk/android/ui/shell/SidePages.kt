package com.ghostdesk.android.ui.shell

import androidx.activity.compose.BackHandler
import androidx.compose.animation.core.animateDpAsState
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.tween
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsPressedAsState
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.pager.HorizontalPager
import androidx.compose.foundation.pager.PagerDefaults
import androidx.compose.foundation.pager.rememberPagerState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.systemGestureExclusion
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.SettingsInputAntenna
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.input.nestedscroll.NestedScrollConnection
import androidx.compose.ui.input.nestedscroll.NestedScrollSource
import androidx.compose.ui.input.nestedscroll.nestedScroll
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import com.ghostdesk.android.theme.LocalAppTokens
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

private const val SLIDE_MS = 250
private const val SIDE = 0
private const val MAIN = 1

/** The part of a page that has to be pulled in before letting go finishes the turn. */
private const val TURN = 0.3f

/**
 * [content] with a page to its left, which a swipe to the right or the handle brings in. [side] exists only while it is at
 * least partly on view, and gets the way back. The handle is handed to [content], which puts it at its left edge.
 * No swipe turns the page while [locked], nor while not [enabled].
 */
@Composable
internal fun SidePages(
    enabled: Boolean, locked: Boolean, channelOpen: Boolean, side: @Composable (back: () -> Unit) -> Unit,
    content: @Composable (handle: @Composable BoxScope.() -> Unit) -> Unit
) {
    val pager = rememberPagerState(MAIN) { 2 }
    val scope = rememberCoroutineScope()
    // Without animations in the system's settings Compose jumps by itself.
    fun turn(page: Int) {
        scope.launch { pager.animateScrollToPage(page, animationSpec = tween(SLIDE_MS)) }
    }
    BackHandler(enabled = pager.targetPage == SIDE) { turn(MAIN) }

    var moves by remember { mutableIntStateOf(0) }
    var scrolling by remember { mutableStateOf(false) }
    LaunchedEffect(moves) {
        if (moves == 0) return@LaunchedEffect
        scrolling = true
        delay(REST_MS)
        scrolling = false
    }
    val watch = remember {
        object : NestedScrollConnection {
            override fun onPreScroll(available: Offset, source: NestedScrollSource): Offset {
                if (available.y != 0f) moves++
                return Offset.Zero
            }
        }
    }
    HorizontalPager(
        pager, Modifier.fillMaxSize().nestedScroll(watch), userScrollEnabled = enabled && !locked,
        flingBehavior = PagerDefaults.flingBehavior(pager, snapPositionalThreshold = TURN), key = { it }
    ) { page ->
        if (page == SIDE) side { turn(MAIN) }
        else content { if (enabled) EdgeHandle(channelOpen, scrolling, Modifier.align(Alignment.CenterStart)) { turn(SIDE) } }
    }
}

private const val REST_MS = 400L
private val HANDLE_SHAPE = RoundedCornerShape(topEnd = 12.dp, bottomEnd = 12.dp)

/** The small tab at the left edge. The edge above and below it stays Android's Back. */
@Composable
internal fun EdgeHandle(channelOpen: Boolean, faded: Boolean, modifier: Modifier = Modifier, onClick: () -> Unit) {
    val colors = MaterialTheme.colorScheme
    val touch = remember { MutableInteractionSource() }
    val pressed by touch.collectIsPressedAsState()
    val alpha by animateFloatAsState(if (faded) 0.4f else 1f, label = "handle")
    val width by animateDpAsState(if (pressed) 28.dp else 20.dp, label = "handle")
    Box(
        modifier.size(48.dp, 96.dp).systemGestureExclusion()
            .clickable(touch, indication = null, role = Role.Button, onClick = onClick)
            .semantics { contentDescription = if (channelOpen) "Walkie-talkie, channel open" else "Walkie-talkie" },
        contentAlignment = Alignment.CenterStart
    ) {
        Box(
            Modifier.alpha(alpha).width(width).height(64.dp)
                .background(colors.primaryContainer, HANDLE_SHAPE) // lighter than the cards it lies on
                .border(1.dp, colors.outline, HANDLE_SHAPE),
            contentAlignment = Alignment.Center
        ) {
            Icon(Icons.Outlined.SettingsInputAntenna, contentDescription = null, tint = colors.onSurface, modifier = Modifier.size(14.dp))
            if (channelOpen) Box(
                Modifier.align(Alignment.TopCenter).padding(top = 8.dp).size(8.dp).background(LocalAppTokens.current.success, CircleShape)
            )
        }
    }
}
