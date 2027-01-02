package com.example.dashboardprobe.ui

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.compositionLocalOf
import androidx.compose.ui.graphics.Color

/**
 * 当前是不是 HUD 模式。
 *
 * 挡风玻璃反射会把暗色和细线糊掉，所以 HUD 下要用一档更亮的配色、更粗的线。
 * 用 CompositionLocal 传下去，省得每个组件都加参数。
 */
val LocalHudMode = compositionLocalOf { false }

/** 车载场景配色：近黑底 + 高明度前景，白天强光下也要看得清。 */
object DashColors {
    val Background = Color(0xFF04060A)
    val TextPrimary = Color(0xFFF2F6FF)
    val TextSecondary = Color(0xFF7E8899)

    /** 车速 / 正常转速弧的主色 */
    val Accent = Color(0xFF4FD8FF)

    /** 转向灯、高转速提示 */
    val Warning = Color(0xFFFFB020)

    /** 红线区 */
    val Redline = Color(0xFFFF3B30)

    /** 表盘未点亮部分 */
    val Track = Color(0xFF11161F)

    val TickMajor = Color(0xFF7B8698)
    val TickMinor = Color(0xFF39414F)

    /** 转向灯熄灭时的轮廓 */
    val ArrowIdle = Color(0xFF2A3140)

    // ---- HUD 反射专用：整体提亮一档，细线加粗 ----
    // 屏幕上 #7E8899 看着正好，反射到玻璃上基本就没了。
    val TextSecondaryHud = Color(0xFFD5DEEC)
    val TickMajorHud = Color(0xFFB7C2D4)
    val TickMinorHud = Color(0xFF6A7488)
    val TrackHud = Color(0xFF1A2231)
    val ArrowIdleHud = Color(0xFF4A5468)
}

@Composable
fun DashboardTheme(content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = darkColorScheme(
            background = DashColors.Background,
            surface = DashColors.Background,
            onBackground = DashColors.TextPrimary,
            onSurface = DashColors.TextPrimary,
            primary = DashColors.Accent,
            secondary = DashColors.Warning,
        ),
        content = content,
    )
}
