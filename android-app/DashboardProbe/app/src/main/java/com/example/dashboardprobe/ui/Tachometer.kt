package com.example.dashboardprobe.ui

import androidx.compose.animation.core.FastOutSlowInEasing
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.rotate
import androidx.compose.ui.text.TextMeasurer
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.drawText
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.unit.em
import kotlin.math.cos
import kotlin.math.min
import kotlin.math.sin

/** 表盘满量程：PQ35 转速信号 0–16256 rpm，仪表盘做到 8000 就够用。 */
private const val MAX_RPM = 8000f

/** 红线起点：高尔夫 6 约 6500 rpm。 */
private const val REDLINE_RPM = 6500f

/** 表盘从 135°（左下）顺时针扫 270°，底部留 90° 缺口。 */
private const val START_ANGLE = 135f
private const val SWEEP_ANGLE = 270f

/**
 * 转速环形表：轨道 + 红区 + 当前转速弧 + 刻度 + 指针 + 数字读数。
 * 读数下面原来写 "RPM" 的字样，2027-01-02 起改成挡位（`D1` / `S2` / `P` …）。
 *
 * 数字读数放在表盘底部 90° 缺口里（也就是圆弧两头之间），而不是圆心——
 * 指针从圆心扫出来会压住圆心，但扫不到缺口深处。
 */
@Composable
fun Tachometer(rpm: Int?, gear: String? = null, modifier: Modifier = Modifier) {
    // 没有实时数据时传 null：指针落回 0，数字显示 "--"
    val clampedRpm = rpm?.coerceIn(0, MAX_RPM.toInt()) ?: 0
    val needleRpm by animateFloatAsState(
        targetValue = clampedRpm.toFloat(),
        animationSpec = tween(durationMillis = 180, easing = FastOutSlowInEasing),
        label = "needleRpm",
    )

    val measurer = rememberTextMeasurer()
    val hud = LocalHudMode.current

    Canvas(modifier) {
        drawTachometer(
            measurer = measurer,
            rpm = needleRpm,
            rpmText = if (rpm == null) "--" else clampedRpm.toString(),
            gearText = gear ?: "--",
            hud = hud,
        )
    }
}

private fun DrawScope.drawTachometer(
    measurer: TextMeasurer,
    rpm: Float,
    rpmText: String,
    gearText: String,
    hud: Boolean,
) {
    // 半径同时受列宽和列高约束，保证数字读数始终能放进缺口
    val radius = min(size.width * 0.4125f, size.height * 0.34f)
    if (radius <= 0f) return

    // HUD 反射会把暗色和细线糊掉，所以这一档统一提亮 + 加粗
    val trackColor = if (hud) DashColors.TrackHud else DashColors.Track
    val tickMajorColor = if (hud) DashColors.TickMajorHud else DashColors.TickMajor
    val tickMinorColor = if (hud) DashColors.TickMinorHud else DashColors.TickMinor
    val labelColor = if (hud) DashColors.TextSecondaryHud else DashColors.TextSecondary

    val bandWidth = radius * (if (hud) 0.23f else 0.20f)
    val numberStyle = TextStyle(
        color = DashColors.TextPrimary,
        fontSize = (radius * 0.34f).toSp(),
        fontWeight = FontWeight.SemiBold,
        fontFeatureSettings = "tnum",
        letterSpacing = (-0.01).em,
    )
    val labelStyle = TextStyle(
        color = labelColor,
        fontSize = (radius * 0.125f).toSp(),
        fontWeight = FontWeight.SemiBold,
        letterSpacing = 0.05.em,
    )
    val number = measurer.measure(rpmText, numberStyle)
    val label = measurer.measure(gearText, labelStyle)
    val readoutHeight = number.size.height + radius * 0.04f + label.size.height

    // 把「表盘 + 数字读数」整体居中：读数占用底部空间，圆心相应上移
    val center = Offset(
        x = size.width / 2f,
        y = size.height / 2f - (readoutHeight - radius * 0.25f) / 2f,
    )

    val arcTopLeft = Offset(center.x - radius, center.y - radius)
    val arcSize = Size(radius * 2f, radius * 2f)
    val progress = (rpm / MAX_RPM).coerceIn(0f, 1f)

    // 1. 未点亮的轨道
    drawArc(
        color = trackColor,
        startAngle = START_ANGLE,
        sweepAngle = SWEEP_ANGLE,
        useCenter = false,
        topLeft = arcTopLeft,
        size = arcSize,
        style = Stroke(width = bandWidth, cap = StrokeCap.Round),
    )

    // 2. 红线区（6500–8000），画在轨道上、当前值弧下面
    drawArc(
        color = DashColors.Redline.copy(alpha = 0.85f),
        startAngle = START_ANGLE + SWEEP_ANGLE * REDLINE_RPM / MAX_RPM,
        sweepAngle = SWEEP_ANGLE * (1f - REDLINE_RPM / MAX_RPM),
        useCenter = false,
        topLeft = arcTopLeft,
        size = arcSize,
        style = Stroke(width = bandWidth * 0.96f, cap = StrokeCap.Butt),
    )

    // 3. 当前转速弧：颜色随转速从青到琥珀再到红
    rotate(degrees = START_ANGLE, pivot = center) {
        drawArc(
            brush = Brush.sweepGradient(
                0f to DashColors.Accent,
                0.55f to DashColors.Accent,
                0.80f to DashColors.Warning,
                1f to DashColors.Redline,
                center = center,
            ),
            startAngle = 0f,
            sweepAngle = SWEEP_ANGLE * progress,
            useCenter = false,
            topLeft = arcTopLeft,
            size = arcSize,
            style = Stroke(width = bandWidth, cap = StrokeCap.Round),
        )
    }

    // 4. 刻度（每 500 小刻度，每 1000 大刻度 + 数字）
    val tickOuter = radius - bandWidth * 0.78f
    val majorLength = radius * 0.075f
    val minorLength = radius * 0.040f
    val labelRadius = tickOuter - majorLength - radius * 0.125f
    val tickLabelStyle = TextStyle(
        color = labelColor,
        fontSize = (radius * (if (hud) 0.150f else 0.135f)).toSp(),
        fontWeight = FontWeight.Medium,
        fontFeatureSettings = "tnum",
    )

    var value = 0
    while (value <= MAX_RPM.toInt()) {
        val isMajor = value % 1000 == 0
        val angle = Math.toRadians((START_ANGLE + SWEEP_ANGLE * value / MAX_RPM).toDouble())
        val dirX = cos(angle).toFloat()
        val dirY = sin(angle).toFloat()
        val length = if (isMajor) majorLength else minorLength

        drawLine(
            color = if (isMajor) tickMajorColor else tickMinorColor,
            start = Offset(center.x + dirX * tickOuter, center.y + dirY * tickOuter),
            end = Offset(center.x + dirX * (tickOuter - length), center.y + dirY * (tickOuter - length)),
            strokeWidth = if (isMajor) {
                radius * (if (hud) 0.034f else 0.026f)
            } else {
                radius * (if (hud) 0.019f else 0.014f)
            },
            cap = StrokeCap.Round,
        )

        if (isMajor) {
            val text = measurer.measure((value / 1000).toString(), tickLabelStyle)
            drawText(
                textLayoutResult = text,
                topLeft = Offset(
                    center.x + dirX * labelRadius - text.size.width / 2f,
                    center.y + dirY * labelRadius - text.size.height / 2f,
                ),
            )
        }
        value += 500
    }

    // 5. 指针
    val needleAngle = Math.toRadians((START_ANGLE + SWEEP_ANGLE * progress).toDouble())
    val dirX = cos(needleAngle).toFloat()
    val dirY = sin(needleAngle).toFloat()
    val tipRadius = radius + bandWidth * 0.55f
    val tip = Offset(center.x + dirX * tipRadius, center.y + dirY * tipRadius)
    val base = Offset(center.x - dirX * radius * 0.075f, center.y - dirY * radius * 0.075f)
    val halfWidth = radius * 0.034f
    val normal = Offset(-dirY, dirX)

    val needle = Path().apply {
        moveTo(base.x + normal.x * halfWidth, base.y + normal.y * halfWidth)
        lineTo(tip.x, tip.y)
        lineTo(base.x - normal.x * halfWidth, base.y - normal.y * halfWidth)
        close()
    }
    drawPath(
        path = needle,
        color = DashColors.TextPrimary.copy(alpha = 0.20f),
        style = Stroke(width = radius * 0.065f, cap = StrokeCap.Round, join = StrokeJoin.Round),
    )
    drawPath(path = needle, color = DashColors.TextPrimary)

    // 6. 中心轴
    drawCircle(color = DashColors.Background, radius = radius * 0.10f, center = center)
    drawCircle(
        color = DashColors.Accent.copy(alpha = 0.85f),
        radius = radius * 0.10f,
        center = center,
        style = Stroke(width = radius * 0.018f),
    )
    drawCircle(color = DashColors.Accent, radius = radius * 0.028f, center = center)

    // 7. 数字读数：落在底部缺口里
    val readoutTop = center.y + radius * 0.86f
    drawText(
        textLayoutResult = number,
        topLeft = Offset(center.x - number.size.width / 2f, readoutTop),
    )
    drawText(
        textLayoutResult = label,
        topLeft = Offset(
            center.x - label.size.width / 2f,
            readoutTop + number.size.height + radius * 0.04f,
        ),
    )
}
