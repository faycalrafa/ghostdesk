package com.ghostdesk.android.ui.ghost

import android.provider.Settings
import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.RepeatMode
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.runtime.Composable
import androidx.compose.runtime.State
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Paint
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.clipPath
import androidx.compose.ui.graphics.drawscope.clipRect
import androidx.compose.ui.graphics.drawscope.drawIntoCanvas
import androidx.compose.ui.graphics.drawscope.rotate
import androidx.compose.ui.graphics.drawscope.scale
import androidx.compose.ui.graphics.drawscope.translate
import androidx.compose.ui.platform.LocalContext
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.sin

private val MainBrush = Brush.linearGradient(
    0f to Color(0xFF38BDF8), 0.55f to Color(0xFF0284C7), 1f to Color(0xFF1D4ED8),
    start = Offset(8f, 6f), end = Offset(54f, 58f)
)
private val FacetBrush = Brush.linearGradient(
    0f to Color(0xFF7DD3FC), 1f to Color(0xFF2563EB),
    start = Offset(20f, 6f), end = Offset(56f, 48f)
)
private val ShadeNavy = Color(0xFF1E3A8A)
private val ArmLeftColor = Color(0xFF1E8FD0)
private val ArmRightColor = Color(0xFF2563EB)
private val PeekEdge = Color(0xFF93C5FD)

/** The loop of the time source, long enough that its restart is not seen. */
private const val LOOP_SECONDS = 3600

private fun GhostMood.dances() = this == GhostMood.HAPPY || this == GhostMood.HELD

/** False when the system's animations are switched off. */
@Composable
private fun animationsOn(): Boolean {
    val resolver = LocalContext.current.contentResolver
    return remember(resolver) { Settings.Global.getFloat(resolver, Settings.Global.ANIMATOR_DURATION_SCALE, 1f) != 0f }
}

/** Seconds since this mood appeared, or null for the still frame. */
@Composable
private fun ghostSeconds(animate: Boolean): State<Float>? {
    if (!animate) return null
    val transition = rememberInfiniteTransition(label = "ghost")
    return transition.animateFloat(
        initialValue = 0f,
        targetValue = LOOP_SECONDS.toFloat(),
        animationSpec = infiniteRepeatable(tween(LOOP_SECONDS * 1000, easing = LinearEasing), RepeatMode.Restart),
        label = "seconds"
    )
}

/** The mascot in a 64 x 64 box; halo, ring, umbrella and letters reach outside it. Decorative: say the state in text. */
@Composable
fun GhostCanvas(mood: GhostMood, modifier: Modifier = Modifier, animate: Boolean = animationsOn()) {
    key(mood) { // a new mood starts its motion from the beginning
        val seconds = ghostSeconds(animate)
        val still = remember { mutableFloatStateOf(0f) }
        val body = remember { Path() }
        Canvas(modifier) {
            val unit = size.minDimension / 64f
            val time = (seconds ?: still).value
            translate((size.width - 64f * unit) / 2f, (size.height - 64f * unit) / 2f) {
                scale(unit, unit, pivot = Offset.Zero) { drawGhost(mood, time, seconds != null, body) }
            }
        }
    }
}

/** The body outline with its three-scallop hem at [t] seconds. */
fun ghostBodyPath(t: Float, amplitude: Float, target: Path = Path()): Path {
    fun y(x: Float, base: Float): Float = base + sin(t * 4.2f + x * 0.2f) * amplitude
    target.reset()
    target.moveTo(32f, 5f)
    target.cubicTo(18.75f, 5f, 8f, 15.75f, 8f, 29f)
    target.lineTo(8f, y(8f, 54.2f))
    target.cubicTo(8f, y(8f, 57.05f), 11.12f, y(11f, 58.8f), 13.55f, y(13.5f, 57.32f))
    target.lineTo(19.1f, y(19f, 53.92f))
    target.cubicTo(20.88f, y(21f, 52.83f), 23.12f, y(23f, 52.83f), 24.9f, y(25f, 53.92f))
    target.lineTo(29.1f, y(29f, 56.5f))
    target.cubicTo(30.88f, y(31f, 57.59f), 33.12f, y(33f, 57.59f), 34.9f, y(35f, 56.5f))
    target.lineTo(39.1f, y(39f, 53.92f))
    target.cubicTo(40.88f, y(41f, 52.83f), 43.12f, y(43f, 52.83f), 44.9f, y(45f, 53.92f))
    target.lineTo(50.45f, y(50.5f, 57.32f))
    target.cubicTo(52.88f, y(53f, 58.8f), 56f, y(56f, 57.05f), 56f, y(56f, 54.2f))
    target.lineTo(56f, 29f)
    target.cubicTo(56f, 15.75f, 45.25f, 5f, 32f, 5f)
    target.close()
    return target
}

private fun DrawScope.drawGhost(mood: GhostMood, t: Float, moving: Boolean, body: Path) {
    if (mood == GhostMood.POOF) {
        drawPuffs(t, moving)
        return
    }
    drawBehind(mood, t, moving)
    if (mood == GhostMood.PEEK_KEYBOARD) {
        val down = if (moving) lerp(14f, 20f, swing(t, 3.29f)) else 14f
        clipRect(0f, 0f, 64f, 54f) { translate(top = down) { drawBodyGroup(mood, t, moving, body) } }
        drawLine(PeekEdge, Offset(4f, 55f), Offset(60f, 55f), strokeWidth = 2f, cap = StrokeCap.Round)
    } else {
        drawBodyGroup(mood, t, moving, body)
    }
}

/** How the whole ghost is lifted, tilted and scaled at one instant. */
private class Pose(val lift: Float = 0f, val tilt: Float = 0f, val scaleX: Float = 1f, val scaleY: Float = scaleX)

private fun pose(mood: GhostMood, t: Float, moving: Boolean): Pose = when {
    mood == GhostMood.BOO && !moving -> Pose(tilt = 3f, scaleX = 1.6f)
    !moving -> Pose()
    mood.dances() -> {
        val p = cycle(t, 0.5f)
        Pose(lift = track(p, 0f to 0f, 0.5f to -4f, 1f to 0f), tilt = track(p, 0f to 0f, 0.25f to 5f, 0.75f to -5f, 1f to 0f))
    }
    mood == GhostMood.BOO -> {
        val p = cycle(t, 1.5f)
        Pose(
            tilt = track(p, 0.18f to 0f, 0.45f to 3f, 0.6f to 0f),
            scaleX = track(p, 0f to 0.7f, 0.18f to 1.7f, 0.45f to 1.6f, 0.6f to 1f),
            scaleY = track(p, 0f to 0.6f, 0.18f to 1.7f, 0.45f to 1.6f, 0.6f to 1f)
        )
    }
    mood == GhostMood.POP -> Pose(scaleX = track(cycle(t, 1.26f), 0f to 0f, 0.24f to 1.13f, 0.4f to 1f))
    else -> Pose()
}

private fun DrawScope.drawBodyGroup(mood: GhostMood, t: Float, moving: Boolean, body: Path) {
    val pose = pose(mood, t, moving)
    val pivot = Offset(32f, 38.4f)
    translate(top = pose.lift) {
        rotate(pose.tilt, pivot) {
            scale(pose.scaleX, pose.scaleY, pivot) {
                if (mood == GhostMood.UMBRELLA) drawUmbrella(t, moving)
                if (mood == GhostMood.OFFLINE) {
                    // One layer, so that the arms do not show through the faded body.
                    drawIntoCanvas { it.saveLayer(Rect(-4f, -4f, 68f, 68f), Paint().apply { alpha = 0.55f }) }
                    drawTorso(mood, t, moving, body)
                    drawIntoCanvas { it.restore() }
                } else {
                    drawTorso(mood, t, moving, body)
                }
                drawFace(mood, t, moving)
            }
        }
    }
}

private fun DrawScope.drawTorso(mood: GhostMood, t: Float, moving: Boolean, body: Path) {
    drawArms(mood, t, moving)
    ghostBodyPath(if (moving) t else 0f, if (mood == GhostMood.OFFLINE) 0.5f else 1.5f, body)
    clipPath(body) {
        drawRect(MainBrush, Offset.Zero, Size(64f, 64f))
        drawPath(Path().apply { moveTo(12f, 0f); lineTo(64f, 0f); lineTo(64f, 52f); close() }, FacetBrush, alpha = 0.58f)
        drawPath(Path().apply { moveTo(0f, 34f); lineTo(40f, 64f); lineTo(0f, 64f); close() }, ShadeNavy, alpha = 0.34f)
    }
}

private fun DrawScope.drawArms(mood: GhostMood, t: Float, moving: Boolean) {
    val wave = if (moving) swing(t, 0.72f) else 0f
    val (left, right) = when {
        mood.dances() -> lerp(20f, 62f, wave) to lerp(-20f, -62f, wave)
        mood == GhostMood.BOO -> 60f to -60f
        mood == GhostMood.UMBRELLA -> 0f to -70f
        else -> 0f to 0f
    }
    rotate(left, Offset(11.5f, 36f)) { drawOval(ArmLeftColor, Offset(1.5f, 32.4f), Size(10f, 7.2f)) }
    rotate(right, Offset(52.5f, 36f)) { drawOval(ArmRightColor, Offset(52.5f, 32.4f), Size(10f, 7.2f)) }
}

/** Where [t] is in a loop of [period] seconds, 0 to 1. */
internal fun cycle(t: Float, period: Float): Float = (t % period) / period

/** 0 to 1 and back once per [period], eased. */
internal fun swing(t: Float, period: Float): Float = 0.5f - 0.5f * cos(2f * PI.toFloat() * cycle(t, period))

internal fun lerp(from: Float, to: Float, fraction: Float): Float = from + (to - from) * fraction

/** The value at [p] on straight lines between the keyframes, held before the first and after the last. */
internal fun track(p: Float, vararg frames: Pair<Float, Float>): Float {
    if (p <= frames.first().first) return frames.first().second
    for (i in 1 until frames.size) {
        val (end, value) = frames[i]
        if (p <= end) {
            val (start, before) = frames[i - 1]
            return lerp(before, value, (p - start) / (end - start))
        }
    }
    return frames.last().second
}
