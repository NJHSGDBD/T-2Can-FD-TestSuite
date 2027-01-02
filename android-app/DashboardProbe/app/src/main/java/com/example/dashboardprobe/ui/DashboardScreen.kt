package com.example.dashboardprobe.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp

/**
 * 仪表盘主界面，横竖屏自适应。
 *
 * 横屏（车机常见姿态）：左转向灯 | 车速 | 转速环 | 右转向灯
 * 竖屏（手持 / 竖装支架）：车速在上，下面一行是 左转向灯 | 转速环 | 右转向灯
 *
 * 判断依据是可用宽高而不是设备类型，平板分屏、折叠屏也能落到合适的布局。
 * 布局用权重而不是固定尺寸，换一台手机 / 平板只需要重新看效果，不用改代码。
 *
 * 左上角那个小标签是数据来源提示：搜索中 / 连接中 / 实时 / 等待数据。开车时它不重要，
 * 但联调阶段能一眼看出"现在看到的是真车数据还是没有数据"。
 *
 * 没有实时数据时，车速和转速显示 "--"（不是 0），免得把"没收到数据"看成"车停着"。
 */
@Composable
fun DashboardScreen(
    state: DashboardState,
    modifier: Modifier = Modifier,
    onOpenSettings: () -> Unit = {},
) {
    BoxWithConstraints(
        modifier = modifier
            .fillMaxSize()
            .background(DashColors.Background)
            .windowInsetsPadding(WindowInsets.safeDrawing)
            .padding(horizontal = 16.dp, vertical = 8.dp),
    ) {
        val isLandscape = maxWidth >= maxHeight
        // 没有实时数据就传 null，读数显示 "--"
        val speed = state.speedKmh.takeIf { state.hasLiveData }
        val rpm = state.rpm.takeIf { state.hasLiveData }
        val gear = state.gear.takeIf { state.hasLiveData }

        if (isLandscape) {
            Row(
                modifier = Modifier.fillMaxSize(),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                TurnSignalArrow(
                    active = state.leftTurn,
                    pointsLeft = true,
                    modifier = Modifier.weight(0.12f).fillMaxHeight(),
                )
                SpeedReadout(
                    speedKmh = speed,
                    modifier = Modifier.weight(0.50f).fillMaxHeight(),
                )
                Tachometer(
                    rpm = rpm,
                    gear = gear,
                    modifier = Modifier.weight(0.44f).fillMaxHeight(),
                )
                TurnSignalArrow(
                    active = state.rightTurn,
                    pointsLeft = false,
                    modifier = Modifier.weight(0.12f).fillMaxHeight(),
                )
            }
        } else {
            Column(
                modifier = Modifier.fillMaxSize(),
                horizontalAlignment = Alignment.CenterHorizontally,
            ) {
                SpeedReadout(
                    speedKmh = speed,
                    modifier = Modifier.fillMaxWidth().weight(0.46f),
                )
                Row(
                    modifier = Modifier.fillMaxWidth().weight(0.54f),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    TurnSignalArrow(
                        active = state.leftTurn,
                        pointsLeft = true,
                        modifier = Modifier.weight(0.13f).fillMaxHeight(),
                    )
                    Tachometer(
                        rpm = rpm,
                        gear = gear,
                        modifier = Modifier.weight(0.74f).fillMaxHeight(),
                    )
                    TurnSignalArrow(
                        active = state.rightTurn,
                        pointsLeft = false,
                        modifier = Modifier.weight(0.13f).fillMaxHeight(),
                    )
                }
            }
        }

        LinkBadge(
            state = state,
            onClick = onOpenSettings,
            modifier = Modifier.align(Alignment.TopStart).padding(top = 4.dp, start = 4.dp),
        )
    }
}

/** 数据来源角标。字体故意小，别抢车速的注意力。 */
@Composable
private fun LinkBadge(
    state: DashboardState,
    modifier: Modifier = Modifier,
    onClick: () -> Unit = {},
) {
    val hud = LocalHudMode.current
    val (text, color) = when (state.link) {
        LinkStatus.LIVE -> if (state.dataValid) {
            "实时" to DashColors.Accent
        } else {
            "等待数据" to DashColors.Warning
        }

        LinkStatus.WAITING_DATA -> "已连接 · 无数据" to DashColors.Warning
        LinkStatus.CONNECTING -> "连接中" to DashColors.Warning
        LinkStatus.SCANNING -> "搜索板子…" to secondary(hud)
    }

    Text(
        text = text,
        color = color,
        fontSize = 13.sp,
        fontWeight = FontWeight.Medium,
        modifier = modifier
            .clip(RoundedCornerShape(50))
            .clickable(onClick = onClick)
            .background(DashColors.Track)
            .padding(horizontal = 10.dp, vertical = 4.dp),
    )
}

private fun secondary(hud: Boolean) =
    if (hud) DashColors.TextSecondaryHud else DashColors.TextSecondary
