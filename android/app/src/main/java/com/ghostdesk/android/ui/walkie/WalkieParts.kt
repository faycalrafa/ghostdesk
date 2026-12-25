package com.ghostdesk.android.ui.walkie

import android.content.Context
import android.os.VibrationEffect
import android.os.Vibrator
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.SettingsInputAntenna
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.onClick
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.ExperimentalTextApi
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.DeviceFontFamilyName
import androidx.compose.ui.text.font.Font
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.em
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.repeatOnLifecycle
import com.ghostdesk.android.theme.hairlineBorder
import com.ghostdesk.android.theme.radioTokens
import com.ghostdesk.android.walkie.SCAN_MS
import com.ghostdesk.android.walkie.WalkieState
import kotlinx.coroutines.delay

/** What the key shows. */
enum class TalkKeyState { READY, ASKING, AIR, RECEIVING, BUSY, WAIT }

/** As radioState of web/hub/walkie-model.js; [holding] says whether the key is down here. */
internal fun talkKeyState(state: WalkieState, holding: Boolean): TalkKeyState {
    val channel = state.channel ?: return TalkKeyState.READY
    val me = channel.members.find { it.you }?.n
    val other = channel.floor != 0 && channel.floor != me
    return when {
        channel.talking -> TalkKeyState.AIR
        other -> if (holding) TalkKeyState.BUSY else TalkKeyState.RECEIVING
        !holding -> TalkKeyState.READY
        state.note == "busy" -> TalkKeyState.BUSY
        state.note == "wait" -> TalkKeyState.WAIT
        else -> TalkKeyState.ASKING
    }
}

/**
 * The key is down while any of its sources (finger, volume key, a double tap of TalkBack) is.
 * [send] is called once per change.
 */
internal class TalkHold(private val send: (Boolean) -> Unit) {
    private var sources by mutableStateOf(emptySet<String>())
    val held get() = sources.isNotEmpty()
    fun has(source: String) = source in sources

    fun press(source: String) {
        val idle = sources.isEmpty()
        sources = sources + source
        if (idle) send(true)
    }

    fun release(source: String) {
        if (source !in sources) return
        sources = sources - source
        if (sources.isEmpty()) send(false)
    }

    fun releaseAll() {
        if (sources.isEmpty()) return
        sources = emptySet()
        send(false)
    }
}

/** The volume-down key as the talk key, while the walkie-talkie screen asks for it. */
object WalkieKeys {
    var talk: ((Boolean) -> Unit)? = null
}

/** One strong buzz when the floor is ours, two when it is refused. */
internal fun walkieBuzz(context: Context, refused: Boolean) {
    try {
        val vibrator = context.getSystemService(Vibrator::class.java) ?: return
        vibrator.vibrate(
            if (refused) VibrationEffect.createWaveform(longArrayOf(0, 90, 90, 90), intArrayOf(0, 255, 0, 255), -1)
            else VibrationEffect.createOneShot(120, 255)
        )
    } catch (_: RuntimeException) {
    }
}

@OptIn(ExperimentalTextApi::class)
private val Condensed = FontFamily(Font(DeviceFontFamilyName("sans-serif-condensed"), FontWeight.Bold))

/** Capitals in a condensed face, spaced as if sprayed through a stencil. */
@Composable
fun StencilText(
    text: String,
    modifier: Modifier = Modifier,
    color: Color = radioTokens.ink,
    style: TextStyle = MaterialTheme.typography.titleMedium,
    align: TextAlign = TextAlign.Center
) {
    Text(
        text.uppercase(), modifier, color = color, textAlign = align,
        style = style.copy(fontFamily = Condensed, fontWeight = FontWeight.Bold, letterSpacing = 0.12.em)
    )
}

/** The amber display: channel name, callsign, member count. */
@Composable
fun Readout(name: String, callsign: String, count: String, modifier: Modifier = Modifier) {
    val radio = radioTokens
    Surface(
        modifier = modifier.fillMaxWidth().semantics(mergeDescendants = true) {},
        shape = MaterialTheme.shapes.small,
        color = radio.well,
        border = androidx.compose.foundation.BorderStroke(1.dp, radio.edge)
    ) {
        androidx.compose.foundation.layout.Column(
            Modifier.padding(12.dp), horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.spacedBy(4.dp)
        ) {
            StencilText(name, color = radio.amber, style = MaterialTheme.typography.titleLarge)
            StencilText(callsign, color = radio.amber, style = MaterialTheme.typography.bodyMedium)
            if (count.isNotEmpty()) StencilText(count, color = radio.amber, style = MaterialTheme.typography.bodyMedium)
        }
    }
}

/** Ten bars, lit up to [level] of 100. Only a picture: the state is said in words. */
@Composable
fun LevelBars(level: Int, modifier: Modifier = Modifier) {
    val radio = radioTokens
    val lit = (level.coerceIn(0, 100) + 9) / 10
    Row(modifier.height(24.dp), horizontalArrangement = Arrangement.spacedBy(3.dp), verticalAlignment = Alignment.Bottom) {
        repeat(10) { i ->
            Box(Modifier.width(8.dp).height(if (i < lit) 24.dp else 6.dp).background(if (i < lit) radio.amber else radio.edge))
        }
    }
}

/**
 * The round push-to-talk key: down while the finger is. A screen reader cannot hold, so its click starts the talk
 * and the next one ends it.
 */
@Composable
fun TalkKey(
    state: TalkKeyState, pressed: Boolean, words: String,
    onDown: () -> Unit, onUp: () -> Unit, onToggle: () -> Unit, modifier: Modifier = Modifier
) {
    val radio = radioTokens
    val down by rememberUpdatedState(onDown)
    val up by rememberUpdatedState(onUp)
    val toggle by rememberUpdatedState(onToggle)
    val ring = when (state) {
        TalkKeyState.READY -> radio.muted
        TalkKeyState.AIR -> radio.red
        else -> radio.amber
    }
    val dashed = state == TalkKeyState.BUSY || state == TalkKeyState.WAIT
    Box(
        modifier
            .size(200.dp)
            .clip(CircleShape)
            .background(if (pressed) radio.well else radio.edge)
            .pointerInput(Unit) {
                detectTapGestures(onPress = {
                    down()
                    try {
                        tryAwaitRelease()
                    } finally {
                        up()
                    }
                })
            }
            .semantics(mergeDescendants = true) {
                role = Role.Button
                contentDescription = "Talk key"
                stateDescription = words
                onClick(if (pressed) "stop talking" else "start talking") {
                    toggle()
                    true
                }
            },
        contentAlignment = Alignment.Center
    ) {
        Canvas(Modifier.fillMaxSize()) {
            val width = 3.dp.toPx()
            val dash = if (dashed) PathEffect.dashPathEffect(floatArrayOf(14.dp.toPx(), 8.dp.toPx())) else null
            for (inset in listOf(width / 2, width * 2.5f)) {
                drawCircle(ring, size.minDimension / 2 - inset, style = Stroke(width, pathEffect = dash))
            }
        }
        StencilText("Hold to talk", Modifier.padding(24.dp), style = MaterialTheme.typography.titleLarge)
    }
}

/** The corner screws and the hatched strip of the case. */
@Composable
fun RadioHatch(modifier: Modifier = Modifier) {
    val radio = radioTokens
    Canvas(modifier.fillMaxWidth().height(8.dp).clip(androidx.compose.ui.graphics.RectangleShape)) {
        val step = 16.dp.toPx()
        var x = 4.dp.toPx()
        while (x < size.width) {
            drawLine(radio.edge, Offset(x, size.height), Offset(x + size.height * 0.7f, 0f), 7.dp.toPx())
            x += step
        }
    }
}

@Composable
fun RadioScrew(modifier: Modifier = Modifier) {
    val radio = radioTokens
    Canvas(modifier.size(10.dp)) {
        drawCircle(radio.edge)
        drawCircle(radio.muted, style = Stroke(1.dp.toPx()))
        drawLine(radio.well, Offset(size.width * 0.25f, size.height * 0.25f), Offset(size.width * 0.75f, size.height * 0.75f), 2.dp.toPx())
    }
}

/**
 * The line of the hub that opens the walkie-talkie. While it is on screen and the walkie-talkie is on, channels are
 * looked for, so that the radio marks on the device cards are true.
 */
@Composable
fun WalkieEntry(state: WalkieState, onOpen: () -> Unit, onScan: () -> Unit) {
    val owner = LocalLifecycleOwner.current
    val scan by rememberUpdatedState(onScan)
    LaunchedEffect(owner, state.on) {
        if (state.on) owner.repeatOnLifecycle(Lifecycle.State.RESUMED) {
            while (true) {
                scan()
                delay(SCAN_MS)
            }
        }
    }
    val channel = state.channel
    val line = "Walkie-talkie · " + when {
        !state.on -> "off"
        channel == null -> "on"
        channel.joining -> "joining channel ${channel.name}"
        else -> "channel ${channel.name}, ${channel.members.size} on air"
    }
    Surface(
        modifier = Modifier.fillMaxWidth().clip(MaterialTheme.shapes.medium).clickable(onClickLabel = "Open", onClick = onOpen),
        shape = MaterialTheme.shapes.medium,
        color = MaterialTheme.colorScheme.surfaceContainer,
        border = hairlineBorder()
    ) {
        Row(Modifier.padding(horizontal = 16.dp, vertical = 14.dp), verticalAlignment = Alignment.CenterVertically) {
            Icon(Icons.Outlined.SettingsInputAntenna, contentDescription = null, modifier = Modifier.size(20.dp))
            Spacer(Modifier.width(14.dp))
            Text(line, style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.onSurface)
        }
    }
}
