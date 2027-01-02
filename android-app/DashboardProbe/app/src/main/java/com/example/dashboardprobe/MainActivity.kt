package com.example.dashboardprobe

import android.Manifest
import android.content.pm.ActivityInfo
import android.content.pm.PackageManager
import android.graphics.Color
import android.os.Build
import android.os.Bundle
import android.view.WindowManager
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.activity.viewModels
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.core.content.ContextCompat
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import com.example.dashboardprobe.ui.DashboardRoot
import com.example.dashboardprobe.ui.DashboardTheme
import com.example.dashboardprobe.ui.DashboardViewModel
import com.example.dashboardprobe.ui.DisplayMode
import com.example.dashboardprobe.ui.DisplayOrientation
import com.example.dashboardprobe.ui.SettingsScreen
import com.example.dashboardprobe.ui.formatDuration
import com.example.dashboardprobe.ui.readMode
import com.example.dashboardprobe.ui.readOrientation
import com.example.dashboardprobe.ui.writeMode
import com.example.dashboardprobe.ui.writeOrientation
import com.example.dashboardprobe.record.Recorder
import com.example.dashboardprobe.record.RecorderState

class MainActivity : ComponentActivity() {

    /** 只用来申请通知权限（Android 13+ 前台服务通知需要）。 */
    private val blePermissionLauncher =
        registerForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) { }

    // 放在 Activity 的 ViewModel 里，屏幕旋转（Activity 重建）时 BLE 连接和
    // 转向灯迟滞状态都不用从头开始。
    private val viewModel: DashboardViewModel by viewModels()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        // 仪表盘要画到屏幕边缘：系统栏完全透明、图标保持亮色（黑底上才看得见）
        enableEdgeToEdge(
            statusBarStyle = SystemBarStyle.dark(Color.TRANSPARENT),
            navigationBarStyle = SystemBarStyle.dark(Color.TRANSPARENT),
        )
        // 开车时屏幕不能自己灭
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)

        // 显示设置都从 SharedPreferences 读：App 不再跟随手机传感器旋转，
        // 方向只用设置里选的（竖屏 / 横屏）；HUD 上下翻转也在设置里切。
        val startOrientation = readOrientation(this)
        val startMode = readMode(this)
        requestedOrientation = orientationFlag(startOrientation)
        applyHudChrome(startMode != DisplayMode.NORMAL)

        ensureNotificationPermission()

        setContent {
            DashboardTheme {
                // 显示设置：在设置页「显示」里改；App 不再跟随手机旋转
                var displayMode by remember { mutableStateOf(startMode) }
                var orientation by remember { mutableStateOf(startOrientation) }

                // 数据只来自 WiFi 帧流（T-2CAN-FD）。没有实时数据时界面显示 "--"，不做任何模拟。
                val state by viewModel.state.collectAsState()
                val rec by Recorder.state.collectAsState()
                var showSettings by remember { mutableStateOf(false) }

                if (showSettings) {
                    SettingsScreen(
                        rec = rec,
                        orientation = orientation,
                        mode = displayMode,
                        onOrientation = { o ->
                            orientation = o
                            writeOrientation(this@MainActivity, o)
                            requestedOrientation = orientationFlag(o)
                        },
                        onMode = { m ->
                            displayMode = m
                            writeMode(this@MainActivity, m)
                            applyHudChrome(m != DisplayMode.NORMAL)
                        },
                        onStart = { Recorder.start(this@MainActivity) },
                        onStop = { Recorder.stop(this@MainActivity) },
                        onBack = { showSettings = false },
                    )
                } else {
                    DashboardRoot(
                        state = state,
                        mode = displayMode,
                        onOpenSettings = { showSettings = true },
                        recording = rec.active,
                        recordingText = if (rec.active) {
                            "● REC " + formatDuration(rec.elapsedMs) + " · " + rec.frames + " 帧"
                        } else {
                            ""
                        },
                    )
                }
            }
        }
    }

    /**
     * 只申请通知权限（Android 13+ 的前台服务常驻通知需要）。
     *
     * 2027-01-02 起不再用 BLE —— 蓝牙扫描/连接权限都不需要了。
     * 拒绝通知权限也不崩：前台服务仍能跑，只是通知栏不显示。
     */
    private fun ensureNotificationPermission() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU) return
        val perm = Manifest.permission.POST_NOTIFICATIONS
        if (ContextCompat.checkSelfPermission(this, perm) != PackageManager.PERMISSION_GRANTED) {
            blePermissionLauncher.launch(arrayOf(perm))
        }
    }

    // 退到后台断开 WiFi 链路（除非正在全量记录），回前台自动重连。
    override fun onStart() {
        super.onStart()
        viewModel.setForeground(true)
    }

    override fun onStop() {
        viewModel.setForeground(false)
        super.onStop()
    }

    /**
     * HUD 模式下把系统栏藏掉。
     *
     * 系统栏是系统画的，**不参与我们的上下翻转**，所以在挡风玻璃的反射里会出现
     * "倒着的表盘 + 正着的状态栏"，那排亮图标正好横在视野里。藏掉既去干扰，也省下一条高度。
     * 需要临时看状态栏时，从边缘划一下还能唤出来。
     */
    private fun applyHudChrome(hud: Boolean) {
        val controller = WindowCompat.getInsetsController(window, window.decorView)
        controller.systemBarsBehavior =
            WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        if (hud) {
            controller.hide(WindowInsetsCompat.Type.systemBars())
        } else {
            controller.show(WindowInsetsCompat.Type.systemBars())
        }
    }

    /** 屏幕方向设置 → ActivityInfo 的锁定值。 */
    private fun orientationFlag(o: DisplayOrientation): Int = when (o) {
        DisplayOrientation.PORTRAIT -> ActivityInfo.SCREEN_ORIENTATION_PORTRAIT
        DisplayOrientation.LANDSCAPE -> ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE
    }
}
