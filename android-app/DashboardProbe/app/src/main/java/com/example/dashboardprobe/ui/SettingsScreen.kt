package com.example.dashboardprobe.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.example.dashboardprobe.record.RecorderState

/**
 * 设置页：「显示」（屏幕方向 / HUD 上下翻转）+「全量 CAN 记录」的开始/停止按钮和状态。
 *
 * 入口：仪表盘左上角的状态角标，或右上角的小齿轮。
 * 记录跑在 [com.example.dashboardprobe.record.RecordingService] 前台服务里，
 * 所以从这里点开始之后，切后台 / 息屏都会继续；回来点「停止记录」才停。
 */
@Composable
fun SettingsScreen(
    rec: RecorderState,
    orientation: DisplayOrientation = DisplayOrientation.PORTRAIT,
    mode: DisplayMode = DisplayMode.NORMAL,
    onOrientation: (DisplayOrientation) -> Unit = {},
    onMode: (DisplayMode) -> Unit = {},
    onStart: () -> Unit,
    onStop: () -> Unit,
    onBack: () -> Unit,
    modifier: Modifier = Modifier,
) {
    BackHandler(onBack = onBack)

    Column(
        modifier = modifier
            .fillMaxSize()
            .background(DashColors.Background)
            .windowInsetsPadding(WindowInsets.safeDrawing)
            .padding(horizontal = 20.dp, vertical = 10.dp),
    ) {
        Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
            Text(
                "设置",
                color = DashColors.TextPrimary,
                fontSize = 26.sp,
                fontWeight = FontWeight.Bold,
            )
            Spacer(Modifier.weight(1f))
            Text(
                "返回仪表",
                color = DashColors.Accent,
                fontSize = 18.sp,
                fontWeight = FontWeight.Medium,
                modifier = Modifier
                    .clip(RoundedCornerShape(50))
                    .clickable(onClick = onBack)
                    .padding(horizontal = 14.dp, vertical = 8.dp),
            )
        }

        Spacer(Modifier.height(14.dp))

        Column(
            modifier = Modifier
                .weight(1f)
                .verticalScroll(rememberScrollState()),
        ) {
            DisplayCard(orientation, mode, onOrientation, onMode)
            Spacer(Modifier.height(14.dp))
            RecordingCard(rec, onStart, onStop)
            Spacer(Modifier.height(14.dp))
            InfoCard()
            Spacer(Modifier.height(10.dp))
        }
    }
}

/**
 * 显示设置：原来“跟随系统旋转 + 右下角长按 1.5 秒翻转”的隐式操作都拿掉了，
 * 现在是这里的显式选项。
 */
@Composable
private fun DisplayCard(
    orientation: DisplayOrientation,
    mode: DisplayMode,
    onOrientation: (DisplayOrientation) -> Unit,
    onMode: (DisplayMode) -> Unit,
) {
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(12.dp))
            .background(DashColors.Track)
            .padding(16.dp),
    ) {
        Text(
            "显示",
            color = DashColors.TextPrimary,
            fontSize = 20.sp,
            fontWeight = FontWeight.SemiBold,
        )
        Spacer(Modifier.height(10.dp))

        Text("屏幕方向", color = DashColors.TextSecondary, fontSize = 14.sp)
        Spacer(Modifier.height(6.dp))
        Row(Modifier.fillMaxWidth()) {
            ChoiceChip("竖屏", orientation == DisplayOrientation.PORTRAIT, Modifier.weight(1f)) {
                onOrientation(DisplayOrientation.PORTRAIT)
            }
            Spacer(Modifier.width(10.dp))
            ChoiceChip("横屏", orientation == DisplayOrientation.LANDSCAPE, Modifier.weight(1f)) {
                onOrientation(DisplayOrientation.LANDSCAPE)
            }
        }

        Spacer(Modifier.height(12.dp))
        Text("画面", color = DashColors.TextSecondary, fontSize = 14.sp)
        Spacer(Modifier.height(6.dp))
        Row(Modifier.fillMaxWidth()) {
            ChoiceChip("正常", mode == DisplayMode.NORMAL, Modifier.weight(1f)) {
                onMode(DisplayMode.NORMAL)
            }
            Spacer(Modifier.width(10.dp))
            ChoiceChip("上下翻转（HUD）", mode == DisplayMode.FLIPPED_VERTICAL, Modifier.weight(1f)) {
                onMode(DisplayMode.FLIPPED_VERTICAL)
            }
        }

        Spacer(Modifier.height(8.dp))
        Text(
            "App 不再跟随手机转动，方向固定按这里选的。上下翻转给挡风玻璃 HUD 用" +
                "（同时提亮配色、隐藏系统栏）。",
            color = DashColors.TextSecondary,
            fontSize = 14.sp,
            lineHeight = 20.sp,
        )
    }
}

@Composable
private fun ChoiceChip(
    text: String,
    selected: Boolean,
    modifier: Modifier = Modifier,
    onClick: () -> Unit,
) {
    Box(
        modifier = modifier
            .height(44.dp)
            .clip(RoundedCornerShape(50))
            .background(if (selected) DashColors.Accent else DashColors.Background)
            .clickable(onClick = onClick)
            .padding(horizontal = 12.dp),
        contentAlignment = Alignment.Center,
    ) {
        Text(
            text,
            color = if (selected) DashColors.Background else DashColors.TextSecondary,
            fontSize = 16.sp,
            fontWeight = FontWeight.Medium,
        )
    }
}

@Composable
private fun RecordingCard(rec: RecorderState, onStart: () -> Unit, onStop: () -> Unit) {
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(12.dp))
            .background(DashColors.Track)
            .padding(16.dp),
    ) {
        Text(
            "全量 CAN 记录",
            color = DashColors.TextPrimary,
            fontSize = 20.sp,
            fontWeight = FontWeight.SemiBold,
        )
        Spacer(Modifier.height(8.dp))

        val stateText = when {
            rec.active && rec.connected -> "记录中 — 正在收板子的全量帧"
            rec.active -> "已开始，等待板子…"
            else -> "未记录"
        }
        Text(
            stateText,
            color = if (rec.active) DashColors.Accent else DashColors.TextSecondary,
            fontSize = 17.sp,
            fontWeight = FontWeight.Medium,
        )
        rec.boardIp?.let { ip ->
            Text("板子: $ip:3333", color = DashColors.TextSecondary, fontSize = 14.sp)
        }

        Spacer(Modifier.height(8.dp))
        Text(
            "时长 ${formatDuration(rec.elapsedMs)} · ${rec.frames} 帧 · ${formatBytes(rec.bytes)} · 丢帧 ${rec.gaps}",
            color = DashColors.TextPrimary,
            fontSize = 16.sp,
        )
        rec.filePath?.let { path ->
            Text(
                "文件: ${path.substringAfterLast('/')}",
                color = DashColors.TextSecondary,
                fontSize = 13.sp,
            )
        }
        rec.lastError?.let { err ->
            Spacer(Modifier.height(4.dp))
            Text("最近错误: $err", color = DashColors.Warning, fontSize = 13.sp)
        }

        Spacer(Modifier.height(12.dp))
        Button(
            onClick = if (rec.active) onStop else onStart,
            colors = ButtonDefaults.buttonColors(
                containerColor = if (rec.active) DashColors.Redline else DashColors.Accent,
                contentColor = DashColors.Background,
            ),
            modifier = Modifier.fillMaxWidth().height(52.dp),
        ) {
            Text(
                if (rec.active) "停止全量记录" else "开始全量记录",
                fontSize = 19.sp,
                fontWeight = FontWeight.SemiBold,
            )
        }

        Spacer(Modifier.height(8.dp))
        Text(
            "点「开始」后：手机开热点（Xiaomi 14）→ 板子上电自动连入 → 本 App 收到它的 UDP 广播就开始收。\n" +
                "记录写手机存储，息屏/切后台继续（前台服务 + 常驻通知）；只有点「停止」才停。",
            color = DashColors.TextSecondary,
            fontSize = 14.sp,
            lineHeight = 20.sp,
        )
    }
}

@Composable
private fun InfoCard() {
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(12.dp))
            .background(DashColors.Track)
            .padding(16.dp),
    ) {
        Text("数据格式 / 导出", color = DashColors.TextPrimary, fontSize = 17.sp, fontWeight = FontWeight.SemiBold)
        Spacer(Modifier.height(6.dp))
        Text(
            "记录文件在手机应用私有目录 recordings/ 下（.vcan 二进制，24 字节/帧：seq、time_ms、id、len、flags、8 字节数据）。\n" +
                "按实测 835 帧/秒 ≈ 20 KB/s ≈ 72 MB/小时。\n" +
                "导出：adb pull /sdcard/Android/data/com.example.dashboardprobe/files/recordings/\n" +
                "准备分析时把 .vcan 转成 CSV 也行（每帧 24 字节解析即可）。",
            color = DashColors.TextSecondary,
            fontSize = 14.sp,
            lineHeight = 20.sp,
        )
    }
}

fun formatDuration(ms: Long): String {
    val total = (ms / 1000).coerceAtLeast(0)
    val h = total / 3600
    val m = (total % 3600) / 60
    val s = total % 60
    return if (h > 0) String.format("%d:%02d:%02d", h, m, s) else String.format("%02d:%02d", m, s)
}

fun formatBytes(bytes: Long): String = when {
    bytes < 1024 -> "$bytes B"
    bytes < 1024 * 1024 -> String.format("%.1f KB", bytes / 1024.0)
    else -> String.format("%.1f MB", bytes / (1024.0 * 1024.0))
}
