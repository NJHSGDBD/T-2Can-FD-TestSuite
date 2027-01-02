package com.example.dashboardprobe.ui

import android.content.Context
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp

/**
 * 画面方向。本车的 HUD 实测只需要把上下翻过来（左右不动），所以只留两态。
 *
 * 2027-01-02: 原来“右下角 160dp 隐形热区，长按 1.5 s 切换”的入口已经拿掉；
 * 现在在「设置 → 显示」里切换。
 */
enum class DisplayMode(val scaleY: Float) {
    NORMAL(1f),
    FLIPPED_VERTICAL(-1f),
}

/** 屏幕方向。App 不再跟随手机传感器自动旋转；只认设置里选的这一个。 */
enum class DisplayOrientation { PORTRAIT, LANDSCAPE }

/**
 * 仪表盘根容器：按 [mode] 做上下翻转，然后把画面交给 [DashboardScreen]。
 *
 * 显示设置全部在「设置 → 显示」里调：
 *  - 屏幕方向：竖屏 / 横屏（App 不再跟随手机旋转，锁在所选方向）
 *  - HUD 上下翻转：正常 / 上下翻转（翻转时顺带用 HUD 专用配色、隐藏系统栏）
 *
 * 状态存在 SharedPreferences（dashboard_display），退出重进都保持。
 *
 * @param mode 由 MainActivity 从设置里读出来并传进来
 */
@Composable
fun DashboardRoot(
    state: DashboardState,
    mode: DisplayMode,
    modifier: Modifier = Modifier,
    onOpenSettings: () -> Unit = {},
    recording: Boolean = false,
    recordingText: String = "",
) {
    Box(modifier.fillMaxSize()) {
        CompositionLocalProvider(LocalHudMode provides (mode != DisplayMode.NORMAL)) {
            DashboardScreen(
                state = state,
                onOpenSettings = onOpenSettings,
                modifier = Modifier
                    .fillMaxSize()
                    .graphicsLayer {
                        // 只翻绘制：命中测试仍按原坐标算。
                        scaleY = mode.scaleY
                    },
            )
        }

        // 记录中的指示条（不翻转，方便一眼看到）；点了也进设置
        if (recording && recordingText.isNotEmpty()) {
            Text(
                text = recordingText,
                color = DashColors.Warning,
                fontSize = 15.sp,
                fontWeight = FontWeight.Medium,
                modifier = Modifier
                    .align(Alignment.TopCenter)
                    .windowInsetsPadding(WindowInsets.safeDrawing)
                    .padding(top = 10.dp)
                    .clip(RoundedCornerShape(50))
                    .clickable(onClick = onOpenSettings)
                    .background(DashColors.Track)
                    .padding(horizontal = 14.dp, vertical = 5.dp),
            )
        }

        // 右上角小齿轮：进设置页（同样不翻转）
        Box(
            modifier = Modifier
                .align(Alignment.TopEnd)
                .windowInsetsPadding(WindowInsets.safeDrawing)
                .padding(top = 4.dp, end = 8.dp)
                .clip(RoundedCornerShape(50))
                .clickable(onClick = onOpenSettings)
                .padding(horizontal = 10.dp, vertical = 4.dp),
        ) {
            Text("⚙", color = DashColors.TextSecondary, fontSize = 20.sp)
        }
    }
}

private const val PREFS_NAME = "dashboard_display"
private const val KEY_MODE = "mode"
private const val KEY_ORIENTATION = "orientation"

/** 迁移用的旧键：早期版本存布尔 `mirrored`，后来存过四选一的 `transform`。 */
private const val LEGACY_KEY_MIRRORED = "mirrored"
private const val LEGACY_KEY_TRANSFORM = "transform"

fun readMode(context: Context): DisplayMode {
    val prefs = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)

    prefs.getString(KEY_MODE, null)?.let { saved ->
        if (saved == DisplayMode.NORMAL.name) return DisplayMode.NORMAL
        if (saved == DisplayMode.FLIPPED_VERTICAL.name) return DisplayMode.FLIPPED_VERTICAL
    }

    // 迁移：四选一时代的 MIRROR_X / MIRROR_Y / ROTATE_180 一律并到"上下翻转"，
    // 因为本车实测就是这一种（用户校准过的结果不能因为升级丢掉）。
    if (prefs.contains(LEGACY_KEY_TRANSFORM)) return DisplayMode.FLIPPED_VERTICAL
    if (prefs.getBoolean(LEGACY_KEY_MIRRORED, false)) return DisplayMode.FLIPPED_VERTICAL

    return DisplayMode.NORMAL
}

fun writeMode(context: Context, mode: DisplayMode) {
    context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
        .edit()
        .putString(KEY_MODE, mode.name)
        .remove(LEGACY_KEY_TRANSFORM)
        .remove(LEGACY_KEY_MIRRORED)
        .apply()
}

/**
 * 读屏幕方向设置。没存过时迁移旧行为：
 *  - 旧版 HUD 翻转模式当时总是锁横屏 → 迁移成 LANDSCAPE；
 *  - 其它（旧版跟随系统旋转）→ 固定成竖屏 PORTRAIT。
 */
fun readOrientation(context: Context): DisplayOrientation {
    val prefs = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
    return when (prefs.getString(KEY_ORIENTATION, null)) {
        DisplayOrientation.LANDSCAPE.name -> DisplayOrientation.LANDSCAPE
        DisplayOrientation.PORTRAIT.name -> DisplayOrientation.PORTRAIT
        else -> if (readMode(context) == DisplayMode.FLIPPED_VERTICAL) {
            DisplayOrientation.LANDSCAPE
        } else {
            DisplayOrientation.PORTRAIT
        }
    }
}

fun writeOrientation(context: Context, orientation: DisplayOrientation) {
    context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
        .edit()
        .putString(KEY_ORIENTATION, orientation.name)
        .apply()
}
