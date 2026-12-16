package com.xiaozhi.remote.ui.theme

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color

object AppColors {
    val BgRoot = Color(0xFF030712)      // gray-950
    val BgCard = Color(0xFF111827)      // gray-900
    val BgInput = Color(0xFF1F2937)     // gray-800
    val Border = Color(0xFF374151)      // gray-700
    val BorderSubtle = Color(0xFF1F2937)

    val Brand400 = Color(0xFF22D3EE)    // cyan-400
    val Brand600 = Color(0xFF0891B2)    // cyan-600
    val Brand900 = Color(0xFF164E63)    // cyan-900

    val TextPrimary = Color(0xFFF9FAFB)
    val TextSecondary = Color(0xFFE5E7EB)
    val TextMuted = Color(0xFF9CA3AF)

    val Emerald = Color(0xFF34D399)
    val Sky = Color(0xFF38BDF8)
    val Amber = Color(0xFFFBBF24)
    val Red = Color(0xFFF87171)
    val Purple = Color(0xFFC084FC)
    val Indigo = Color(0xFF818CF8)
    val Yellow = Color(0xFFFDE047)
    val Orange = Color(0xFFFB923C)
    val Pink = Color(0xFFF472B6)
    val Blue = Color(0xFF60A5FA)
}

private val DarkColors = darkColorScheme(
    primary = AppColors.Brand400,
    onPrimary = Color(0xFF042F2E),
    primaryContainer = AppColors.Brand900,
    onPrimaryContainer = AppColors.TextPrimary,
    secondary = AppColors.Brand600,
    background = AppColors.BgRoot,
    onBackground = AppColors.TextSecondary,
    surface = AppColors.BgCard,
    onSurface = AppColors.TextSecondary,
    surfaceVariant = AppColors.BgInput,
    onSurfaceVariant = AppColors.TextMuted,
    outline = AppColors.Border,
    error = AppColors.Red
)

@Composable
fun XiaoZhiRemoteTheme(content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = DarkColors,
        content = content
    )
}
