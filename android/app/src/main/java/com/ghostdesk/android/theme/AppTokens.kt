package com.ghostdesk.android.theme

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.border
import androidx.compose.material3.FloatingActionButtonDefaults
import androidx.compose.material3.FloatingActionButtonElevation
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.SwitchColors
import androidx.compose.material3.SwitchDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.Immutable
import androidx.compose.runtime.ReadOnlyComposable
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawWithContent
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp

@Immutable
data class AppTokens(
    val hairline: Color,
    val panelDivider: Color,
    val codeBackground: Color,
    val codeText: Color,
    val success: Color,
    val successMuted: Color,
    val warning: Color,
    val danger: Color
)

internal val DarkAppTokens = AppTokens(
    hairline = White8,
    panelDivider = White6,
    codeBackground = White7,
    codeText = DarkCodeText,
    success = DarkSuccess,
    successMuted = DarkSuccessMuted,
    warning = DarkWarning,
    danger = DarkDanger
)

internal val LightAppTokens = AppTokens(
    hairline = Black8,
    panelDivider = Black6,
    codeBackground = Black5,
    codeText = LightCodeText,
    success = LightSuccess,
    successMuted = LightSuccessMuted,
    warning = LightWarning,
    danger = LightDanger
)

val LocalAppTokens = staticCompositionLocalOf { DarkAppTokens }

@Composable
@ReadOnlyComposable
fun hairlineBorder(): BorderStroke = BorderStroke(1.dp, LocalAppTokens.current.hairline)

@Composable
fun Modifier.dialogHairline(): Modifier = border(hairlineBorder(), MaterialTheme.shapes.extraLarge)

@Composable
fun Modifier.panelEdge(atTop: Boolean = false): Modifier {
    val color = LocalAppTokens.current.panelDivider
    return drawWithContent {
        drawContent()
        val y = if (atTop) 0.5.dp.toPx() else size.height - 0.5.dp.toPx()
        drawLine(color, Offset(0f, y), Offset(size.width, y), strokeWidth = 1.dp.toPx())
    }
}

@Composable
fun flatFabElevation(): FloatingActionButtonElevation =
    FloatingActionButtonDefaults.elevation(0.dp, 0.dp, 0.dp, 0.dp)

@Composable
fun appSwitchColors(): SwitchColors = SwitchDefaults.colors(
    uncheckedThumbColor = MaterialTheme.colorScheme.onSurfaceVariant,
    uncheckedBorderColor = MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.5f)
)
