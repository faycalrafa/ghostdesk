package com.ghostdesk.android.ui.walkie

import android.content.Context
import android.os.VibrationEffect
import android.os.Vibrator
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.sizeIn
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Mic
import androidx.compose.material.icons.outlined.MicOff
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonColors
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.SwitchColors
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.liveRegion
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
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.em
import com.ghostdesk.android.theme.radioTokens
import com.ghostdesk.android.theme.tvFocus
import com.ghostdesk.android.walkie.WalkieState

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
    align: TextAlign = TextAlign.Center,
    lines: Int = Int.MAX_VALUE
) {
    Text(
        text.uppercase(), modifier, color = color, textAlign = align, maxLines = lines, overflow = TextOverflow.Ellipsis,
        style = style.copy(fontFamily = Condensed, fontWeight = FontWeight.Bold, letterSpacing = 0.12.em)
    )
}

/** Bars over the whole width, lit up to [level] of 100. Only a picture: the state is said in words. */
@Composable
fun LevelBars(level: Int, modifier: Modifier = Modifier) {
    val radio = radioTokens
    val shown by animateFloatAsState(level.coerceIn(0, 100) / 100f, tween(120), label = "level")
    Canvas(modifier.height(10.dp)) {
        val step = size.width / BARS
        for (i in 0 until BARS) {
            drawRect(if (i < shown * BARS) radio.amber else radio.edge, Offset(i * step + step * 0.15f, 0f), Size(step * 0.7f, size.height))
        }
    }
}

private const val BARS = 24

/**
 * The round push-to-talk key: down while the finger is. A screen reader cannot hold, so its click starts the talk
 * and the next one ends it.
 */
@Composable
fun TalkKey(
    state: TalkKeyState, pressed: Boolean, mute: Boolean, words: String,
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
            .sizeIn(minWidth = 96.dp, minHeight = 96.dp)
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
        Column(horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Icon(
                if (mute) Icons.Outlined.MicOff else Icons.Outlined.Mic, contentDescription = null,
                tint = if (state == TalkKeyState.READY) radio.ink else ring, modifier = Modifier.size(40.dp)
            )
            StencilText(
                if (state == TalkKeyState.AIR) "On air" else if (mute) "Listen only" else "Hold to talk",
                Modifier.padding(horizontal = 28.dp), lines = 2
            )
        }
    }
}

/** The narrow column of the radio on a wide screen. */
internal val WIDEST = 480.dp

@Composable
internal fun Said(text: String, color: Color = radioTokens.ink, modifier: Modifier = Modifier, style: TextStyle = MaterialTheme.typography.bodyMedium) =
    Text(
        text, color = color, style = style, textAlign = TextAlign.Center,
        modifier = modifier.semantics { liveRegion = LiveRegionMode.Polite }
    )

@Composable
internal fun radioSwitchColors(): SwitchColors {
    val radio = radioTokens
    return SwitchDefaults.colors(
        checkedThumbColor = radio.well, checkedTrackColor = radio.amber, checkedBorderColor = radio.amber,
        uncheckedThumbColor = radio.muted, uncheckedTrackColor = radio.well, uncheckedBorderColor = radio.muted
    )
}

/** Amber, for the one thing to do next. */
@Composable
internal fun radioButtonColors(): ButtonColors {
    val radio = radioTokens
    return ButtonDefaults.buttonColors(
        containerColor = radio.amber, contentColor = radio.well, disabledContainerColor = radio.edge, disabledContentColor = radio.muted
    )
}

@Composable
internal fun BigButton(text: String, modifier: Modifier = Modifier, icon: ImageVector? = null, onClick: () -> Unit) = Button(
    onClick, modifier.tvFocus(MaterialTheme.shapes.medium).heightIn(min = 56.dp), shape = MaterialTheme.shapes.medium, colors = radioButtonColors()
) {
    if (icon != null) {
        Icon(icon, contentDescription = null, modifier = Modifier.size(20.dp))
        Spacer(Modifier.width(8.dp))
    }
    Text(text, style = MaterialTheme.typography.titleMedium)
}
