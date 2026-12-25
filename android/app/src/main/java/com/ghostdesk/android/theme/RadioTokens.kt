package com.ghostdesk.android.theme

import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.Immutable
import androidx.compose.runtime.ReadOnlyComposable
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.luminance

/** The colours of the walkie-talkie, a matte olive radio; dark as web/hub/walkie.css. */
@Immutable
data class RadioTokens(
    val panel: Color, val edge: Color, val well: Color, val ink: Color, val muted: Color, val amber: Color,
    val red: Color
)

private val DarkRadioTokens = RadioTokens(
    panel = Color(0xFF2B3026), edge = Color(0xFF3C4433), well = Color(0xFF1E221A), ink = Color(0xFFE8EADF),
    muted = Color(0xFFB7BCA9), amber = Color(0xFFD9A85B), red = Color(0xFFF87171)
)

private val LightRadioTokens = RadioTokens(
    panel = Color(0xFFDDE0D0), edge = Color(0xFFB4BAA2), well = Color(0xFFF0F1E8), ink = Color(0xFF22261D),
    muted = Color(0xFF454B38), amber = Color(0xFF704A0E), red = Color(0xFFB42318)
)

/** Follows the theme chosen in the app, not the one of the system. */
val radioTokens: RadioTokens
    @Composable @ReadOnlyComposable
    get() = if (MaterialTheme.colorScheme.background.luminance() < 0.5f) DarkRadioTokens else LightRadioTokens
