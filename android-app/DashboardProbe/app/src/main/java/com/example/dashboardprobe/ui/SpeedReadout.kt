package com.example.dashboardprobe.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.drawText
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.em
import androidx.compose.ui.unit.sp
import kotlin.math.min

/**
 * 车速大字。
 *
 * 字号按容器尺寸反算，保证在任意屏幕上"占屏高 1/3"这条车载可读性要求都成立：
 * 先用 100sp 量一次文本，再按宽/高两个方向的可用空间取缩放比。
 * 数字用 tnum（等宽数字），第 2 步数据动起来时不会左右抖。
 */
@Composable
fun SpeedReadout(speedKmh: Int?, modifier: Modifier = Modifier) {
    val measurer = rememberTextMeasurer()
    val density = LocalDensity.current
    // 没有实时数据时传 null：显示 "--"，别让人把 0 km/h 当成"车停着"
    val text = speedKmh?.coerceIn(0, 999)?.toString() ?: "--"

    BoxWithConstraints(modifier, contentAlignment = Alignment.Center) {
        val widthPx = with(density) { maxWidth.toPx() }
        val heightPx = with(density) { maxHeight.toPx() }

        val digits = remember(text, widthPx, heightPx) {
            val baseStyle = TextStyle(
                color = DashColors.TextPrimary,
                fontWeight = FontWeight.Black,
                fontFeatureSettings = "tnum",
                letterSpacing = (-0.02).em,
            )
            // 字号按"最宽的三位数"来定，而不是按当前数字。
            // 否则 4 → 32 → 128 时字号会跟着变，车一动数字就忽大忽小。
            val probe = measurer.measure("888", baseStyle.copy(fontSize = 100.sp))
            val scale = min(
                widthPx * 0.98f / probe.size.width.coerceAtLeast(1),
                // 0.80 是给下面的 "km/h" 留出空间后的上限
                heightPx * 0.80f / probe.size.height.coerceAtLeast(1),
            )
            measurer.measure(text, baseStyle.copy(fontSize = (100f * scale).sp))
        }

        val unitSize = with(density) { (heightPx * 0.055f).toSp() }

        Column(horizontalAlignment = Alignment.CenterHorizontally) {
            Canvas(
                Modifier
                    .fillMaxWidth()
                    .height(with(density) { digits.size.height.toDp() })
            ) {
                drawText(
                    textLayoutResult = digits,
                    topLeft = Offset((size.width - digits.size.width) / 2f, 0f),
                )
            }
            Spacer(Modifier.height(2.dp))
            Text(
                text = "km/h",
                // HUD 反射下那层灰基本看不见，提亮一档
                color = if (LocalHudMode.current) DashColors.TextSecondaryHud else DashColors.TextSecondary,
                fontSize = unitSize,
                fontWeight = FontWeight.Medium,
                letterSpacing = 0.18.em,
            )
        }
    }
}
