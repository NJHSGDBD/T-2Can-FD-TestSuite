package com.example.dashboardprobe.ui

import androidx.compose.foundation.Canvas
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.RepeatMode
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.keyframes
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.ui.unit.dp
import kotlin.math.min

/**
 * 左右转向灯箭头。
 *
 * 真车转向灯是 1.5 Hz 左右的通断闪烁（周期约 660 ms）。这里只做"亮 → 暗"的
 * 呼吸式闪烁，不看具体波形——第 3 步接上 0x390 后，[active] 由带迟滞的信号驱动，
 * 箭头本身仍然按自己的节奏闪，而不是跟着 CAN 的 0/1 抖。
 *
 * @param active 该侧转向灯当前是否点亮
 * @param pointsLeft true = 左箭头，false = 右箭头
 */
@Composable
fun TurnSignalArrow(
    active: Boolean,
    pointsLeft: Boolean,
    modifier: Modifier = Modifier,
) {
    val transition = rememberInfiniteTransition(label = "turnSignal")
    val blinkAlpha by transition.animateFloat(
        initialValue = 1f,
        targetValue = 1f,
        animationSpec = infiniteRepeatable(
            // 真车继电器式的通断：亮约 300 ms、灭约 320 ms，切换几乎瞬时。
            // 不用 tween 往返是避免"三角波"——那样大部分时间停在中间亮度，
            // 看起来是一团橄榄色，不像闪烁。
            animation = keyframes {
                durationMillis = 660
                1f at 0
                1f at 300
                // 暗相不压到全黑：灯罩还在，全黑会看不清箭头形状
                0.22f at 360 using LinearEasing
                0.22f at 620
                1f at 660
            },
            repeatMode = RepeatMode.Restart,
        ),
        label = "blinkAlpha",
    )

    val alpha = if (active) blinkAlpha else 1f
    val hud = LocalHudMode.current

    Canvas(modifier) {
        // 箭头外形：高约为容器高的 1/4，宽高比 0.62（典型转向灯箭头比例）
        val h = min(size.height * 0.26f, size.width / 0.62f)
        val w = h * 0.62f
        val left = (size.width - w) / 2f
        val top = (size.height - h) / 2f

        // 单位坐标 (u,v) → 画布坐标；pointsLeft 时整体水平镜像
        fun px(u: Float) = left + (if (pointsLeft) (1f - u) else u) * w
        fun py(v: Float) = top + v * h

        // 箭头尖在 u=1，尾部有个内凹缺口，看起来像车上的转向指示灯
        val path = Path().apply {
            moveTo(px(0f), py(0f))
            lineTo(px(1f), py(0.5f))
            lineTo(px(0f), py(1f))
            lineTo(px(0.34f), py(0.5f))
            close()
        }

        if (active) {
            // 用几层低透明度描边假装辉光，成本低，效果够
            drawPath(
                path = path,
                color = DashColors.Warning.copy(alpha = 0.12f * alpha),
                style = Stroke(width = 16.dp.toPx(), join = StrokeJoin.Round, cap = StrokeCap.Round),
            )
            drawPath(
                path = path,
                color = DashColors.Warning.copy(alpha = 0.16f * alpha),
                style = Stroke(width = 10.dp.toPx(), join = StrokeJoin.Round, cap = StrokeCap.Round),
            )
            drawPath(path = path, color = DashColors.Warning.copy(alpha = alpha))
        } else {
            drawPath(
                path = path,
                color = if (hud) DashColors.ArrowIdleHud else DashColors.ArrowIdle,
                style = Stroke(width = 1.6.dp.toPx(), join = StrokeJoin.Round, cap = StrokeCap.Round),
            )
        }
    }
}
