package com.picoquest.bridge.ui.theme

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Typography
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.sp

private val DarkColorScheme = darkColorScheme(
    primary = Color(0xFF4CC2FF),
    onPrimary = Color(0xFF003549),
    primaryContainer = Color(0xFF0F3042),
    onPrimaryContainer = Color(0xFFC2E8FF),
    secondary = Color(0xFF7CE8A8),
    onSecondary = Color(0xFF00391D),
    tertiary = Color(0xFFFFC857),
    background = Color(0xFF0E1116),
    onBackground = Color(0xFFE2E6EC),
    surface = Color(0xFF161B22),
    onSurface = Color(0xFFE2E6EC),
    surfaceVariant = Color(0xFF21262D),
    onSurfaceVariant = Color(0xFF9EA7B3),
    error = Color(0xFFFF6B6B)
)

// Compact typography tuned for PICO OS 2D VR windows
private val CompactTypography = Typography(
    titleLarge = TextStyle(fontSize = 16.sp, lineHeight = 20.sp, fontWeight = FontWeight.SemiBold),
    titleMedium = TextStyle(fontSize = 13.sp, lineHeight = 17.sp, fontWeight = FontWeight.SemiBold),
    titleSmall = TextStyle(fontSize = 12.sp, lineHeight = 16.sp, fontWeight = FontWeight.Medium),
    bodyLarge = TextStyle(fontSize = 13.sp, lineHeight = 17.sp),
    bodyMedium = TextStyle(fontSize = 12.sp, lineHeight = 16.sp),
    bodySmall = TextStyle(fontSize = 11.sp, lineHeight = 14.sp),
    labelLarge = TextStyle(fontSize = 12.sp, lineHeight = 15.sp, fontWeight = FontWeight.Medium),
    labelMedium = TextStyle(fontSize = 11.sp, lineHeight = 14.sp),
    labelSmall = TextStyle(fontSize = 10.sp, lineHeight = 12.sp)
)

@Composable
fun PicoQuestBridgeTheme(content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = DarkColorScheme,
        typography = CompactTypography,
        content = content
    )
}
