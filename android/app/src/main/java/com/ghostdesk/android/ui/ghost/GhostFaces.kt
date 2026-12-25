package com.ghostdesk.android.ui.ghost

import android.graphics.Typeface
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.scale
import androidx.compose.ui.graphics.drawscope.translate
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.graphics.toArgb
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.sin

private val Ink = Color(0xFF0F1626)
private val Sky = Color(0xFF38BDF8)
private val Paper = Color(0xFFF4F4F5)
private val Stick = Color(0xFFE4E4E7)
private val Rib = Color(0xFF111113)
private val Pink = Color(0xFFF9A8D4)
private val Mist = Color(0xFF93C5FD)
private val Fill = Color(0xFF7DD3FC)
private val RingBrush = Brush.linearGradient(
    0f to Sky, 0.5f to Color(0xFF1D4ED8), 1f to Fill,
    start = Offset(-4f, -4f), end = Offset(68f, 68f)
)

private fun line(width: Float) = Stroke(width = width, cap = StrokeCap.Round)

/** Ring, halo and arcs: behind the ghost, and they stay still while it moves. */
internal fun DrawScope.drawBehind(mood: GhostMood, t: Float, moving: Boolean) {
    when (mood) {
        GhostMood.THINKING -> drawRing(if (moving) 360f * cycle(t, 1.9f) else 0f, 110f)
        GhostMood.WORKING -> drawRing(-90f, 360f * if (moving) cycle(t, 2.4f) else 0.65f)
        GhostMood.LISTENING -> drawHalo(t, moving)
        GhostMood.SEARCHING -> drawRadar(t, moving)
        GhostMood.TALKING -> drawVoice(t, moving)
        else -> Unit
    }
}

/** Cheeks, eyes, glasses, mouth and what is held in front. */
internal fun DrawScope.drawFace(mood: GhostMood, t: Float, moving: Boolean) {
    when (mood) {
        GhostMood.HAPPY, GhostMood.HELD -> {
            drawCheeks()
            drawHappyEyes()
        }
        GhostMood.UMBRELLA, GhostMood.CASTING -> drawHappyEyes()
        GhostMood.SLEEP -> drawClosedEyes()
        GhostMood.OFFLINE -> drawHalfEyes()
        else -> drawOpenEyes(mood, t, moving)
    }
    if (mood == GhostMood.READ) drawGlasses()
    drawMouth(mood, t, moving)
    if (mood == GhostMood.SLEEP) drawLetters(t, moving)
    if (mood == GhostMood.CASTING) drawCastScreen(t, moving)
}

private fun DrawScope.drawCheeks() {
    drawOval(Pink, Offset(12.4f, 39f), Size(7.2f, 4f))
    drawOval(Pink, Offset(44.4f, 39f), Size(7.2f, 4f))
}

private fun DrawScope.drawHappyEyes() {
    val eyes = Path().apply {
        moveTo(17.5f, 33f); cubicTo(19f, 28f, 26f, 28f, 27.5f, 33f)
        moveTo(36.5f, 33f); cubicTo(38f, 28f, 45f, 28f, 46.5f, 33f)
    }
    drawPath(eyes, Ink, style = line(3f))
}

private fun DrawScope.drawClosedEyes() {
    val eyes = Path().apply {
        moveTo(17.5f, 32f); cubicTo(20f, 35f, 25f, 35f, 27.5f, 32f)
        moveTo(36.5f, 32f); cubicTo(39f, 35f, 44f, 35f, 46.5f, 32f)
    }
    drawPath(eyes, Ink, style = line(2.6f))
}

private fun DrawScope.drawHalfEyes() {
    for (x in floatArrayOf(17f, 36f)) {
        val eye = Path().apply {
            moveTo(x, 31f); lineTo(x + 11f, 31f); lineTo(x + 11f, 33f)
            cubicTo(x + 11f, 40.33f, x, 40.33f, x, 33f)
            close()
        }
        drawPath(eye, Ink)
        drawCircle(Color.White, radius = 1.8f, center = Offset(x + 5.5f, 34f))
    }
}

private fun DrawScope.drawOpenEyes(mood: GhostMood, t: Float, moving: Boolean) {
    val open = if (moving) track(cycle(t, 4.6f), 0.94f to 1f, 0.97f to 0.08f, 1f to 1f) else 1f
    val gaze = when {
        !moving -> Offset.Zero
        mood == GhostMood.READ -> Offset(lerp(-1.43f, 1.43f, swing(t, 2f)), 2f)
        mood == GhostMood.SEARCHING -> Offset(lerp(-3f, 3f, swing(t, 1.6f)), 0f)
        else -> Offset.Zero
    }
    scale(1f, open, pivot = Offset(32f, 31f)) {
        for (x in floatArrayOf(17f, 36f)) {
            drawRoundRect(Ink, Offset(x, 23.5f), Size(11f, 15f), CornerRadius(5.5f, 5.5f))
            drawCircle(Color.White, radius = 2.3f, center = Offset(x + 5.5f, 31f) + gaze)
        }
    }
}

private fun DrawScope.drawGlasses() {
    for (x in floatArrayOf(22.5f, 41.5f)) {
        drawCircle(Color.White.copy(alpha = 0.12f), radius = 9f, center = Offset(x, 31f))
        drawCircle(Paper, radius = 9f, center = Offset(x, 31f), style = Stroke(width = 1.8f))
    }
    val bridge = Path().apply { moveTo(31f, 30.5f); cubicTo(31.6f, 29.6f, 32.4f, 29.6f, 33f, 30.5f) }
    drawPath(bridge, Paper, style = line(1.8f))
}

private fun DrawScope.drawMouth(mood: GhostMood, t: Float, moving: Boolean) {
    when (mood) {
        GhostMood.BOO -> drawOval(Ink, Offset(27.4f, 39.4f), Size(9.2f, 11.2f))
        GhostMood.OFFLINE -> drawLine(Ink, Offset(30f, 43f), Offset(34f, 43f), strokeWidth = 2f, cap = StrokeCap.Round)
        GhostMood.TALKING -> {
            val half = if (moving) lerp(1f, 4f, swing(t, 0.36f)) else 2.5f
            drawOval(Ink, Offset(28.6f, 43.5f - half), Size(6.8f, half * 2f))
        }
        else -> {
            val smile = Path().apply { moveTo(29.5f, 41.5f); cubicTo(30.5f, 43.6f, 33.5f, 43.6f, 34.5f, 41.5f) }
            drawPath(smile, Ink, style = line(2f))
        }
    }
}

private fun DrawScope.drawRing(start: Float, sweep: Float) {
    drawCircle(Sky.copy(alpha = 0.16f), radius = 36f, center = Offset(32f, 32f), style = Stroke(width = 2.6f))
    drawArc(RingBrush, start, sweep, useCenter = false, topLeft = Offset(-4f, -4f), size = Size(72f, 72f), style = line(2.8f))
}

private fun DrawScope.drawHalo(t: Float, moving: Boolean) {
    val p = cycle(t, 1.18f)
    val radius = if (moving) lerp(28f, 44f, p) else 36f
    val alpha = if (moving) lerp(0.45f, 0f, p) else 0.22f
    drawCircle(Sky.copy(alpha = alpha), radius = radius, center = Offset(32f, 32f), style = Stroke(width = 2.2f))
    val glow = if (moving) lerp(0.2f, 0.32f, swing(t, 0.98f)) else 0.26f
    drawCircle(Mist.copy(alpha = glow), radius = 33f, center = Offset(32f, 32f), style = Stroke(width = 1.4f))
}

private fun DrawScope.drawRadar(t: Float, moving: Boolean) {
    floatArrayOf(5f, 9f, 13f).forEachIndexed { i, r ->
        val p = cycle((t - i * 0.4f).coerceAtLeast(0f), 1.2f)
        val alpha = if (moving) track(p, 0f to 0.25f, 0.1f to 1f, 0.33f to 1f, 0.45f to 0.25f) else 1f
        drawArc(
            Sky.copy(alpha = alpha), 219.8f, 100.4f, useCenter = false,
            topLeft = Offset(32f - r, 2f - r), size = Size(r * 2f, r * 2f), style = line(2f)
        )
    }
}

private fun DrawScope.drawVoice(t: Float, moving: Boolean) {
    listOf(60f to 6f, 65f to 10f).forEachIndexed { i, (x, half) ->
        val p = cycle((t - i * 0.18f).coerceAtLeast(0f), 0.72f)
        val alpha = if (moving) track(p, 0f to 0f, 0.4f to 1f, 1f to 0f) else 1f
        val arc = Path().apply { moveTo(x, 36f - half); quadraticTo(x + 5f, 36f, x, 36f + half) }
        translate(left = if (moving) lerp(-2f, 3f, p) else 0f) { drawPath(arc, Sky.copy(alpha = alpha), style = line(2f)) }
    }
}

internal fun DrawScope.drawUmbrella(t: Float, moving: Boolean) {
    val open = if (moving) track(cycle(t, 7f), 0f to 0.1f, 0.05f to 1.1f, 0.064f to 1f) else 1f
    scale(open, open, pivot = Offset(36f, 8f)) {
        drawLine(Stick, Offset(36f, -20f), Offset(36f, 8f), strokeWidth = 2f, cap = StrokeCap.Round)
        val canopy = Path().apply {
            moveTo(4f, -8f)
            cubicTo(6f, -25f, 22f, -31f, 36f, -31f)
            cubicTo(50f, -31f, 66f, -25f, 68f, -8f)
            cubicTo(63f, -12f, 57f, -12f, 52f, -8f)
            cubicTo(47f, -12f, 41f, -12f, 36f, -8f)
            cubicTo(31f, -12f, 25f, -12f, 20f, -8f)
            cubicTo(15f, -12f, 9f, -12f, 4f, -8f)
            close()
        }
        drawPath(canopy, Paper)
        val ribs = Path().apply {
            moveTo(20f, -8f); cubicTo(22f, -20f, 28f, -28f, 36f, -31f)
            cubicTo(44f, -28f, 50f, -20f, 52f, -8f)
        }
        drawPath(ribs, Rib.copy(alpha = 0.25f), style = Stroke(width = 1.2f))
    }
}

private fun DrawScope.drawLetters(t: Float, moving: Boolean) {
    val paint = android.graphics.Paint(android.graphics.Paint.ANTI_ALIAS_FLAG).apply {
        color = Stick.toArgb()
        typeface = Typeface.create(Typeface.MONOSPACE, Typeface.BOLD)
    }
    listOf(Triple(50f, 8f, 11f), Triple(58f, -2f, 9f)).forEachIndexed { i, (x, y, size) ->
        val p = cycle((t - i * 0.6f).coerceAtLeast(0f), 2.4f)
        paint.textSize = size
        paint.alpha = ((if (moving) track(p, 0f to 0f, 0.5f to 1f, 1f to 0f) else 1f) * 255).toInt()
        drawContext.canvas.nativeCanvas.drawText("z", x, y + if (moving) lerp(6f, -6f, p) else 0f, paint)
    }
}

private fun DrawScope.drawCastScreen(t: Float, moving: Boolean) {
    drawRoundRect(Ink, Offset(19f, 45f), Size(26f, 14f), CornerRadius(2f, 2f))
    drawRoundRect(Paper, Offset(19f, 45f), Size(26f, 14f), CornerRadius(2f, 2f), style = Stroke(width = 1.6f))
    drawRect(Fill, Offset(21f, 47f), Size(22f * if (moving) cycle(t, 1.8f) else 0.5f, 10f))
}

/** Leaving: six puffs and no ghost. */
internal fun DrawScope.drawPuffs(t: Float, moving: Boolean) {
    val p = (cycle(t, 1.7f) / 0.25f).coerceAtMost(1f)
    val eased = 1f - (1f - p) * (1f - p)
    val distance = if (moving) 34f * eased else 25.5f
    val radius = if (moving) lerp(4f, 0.4f, eased) else 1.6f
    val color = Mist.copy(alpha = if (moving) 1f - eased else 1f)
    for (i in 0 until 6) {
        val angle = i * PI.toFloat() / 3f
        drawCircle(color, radius = radius, center = Offset(32f + cos(angle) * distance, 32f + sin(angle) * distance))
    }
}
