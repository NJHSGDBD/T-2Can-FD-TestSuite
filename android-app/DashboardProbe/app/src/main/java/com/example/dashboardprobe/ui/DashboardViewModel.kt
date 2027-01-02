package com.example.dashboardprobe.ui

import android.app.Application
import android.os.SystemClock
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.example.dashboardprobe.wifi.WifiCanLink
import com.example.dashboardprobe.wifi.WifiLinkState
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlin.math.roundToInt

/**
 * 仪表盘状态源：**只输出真实数据，没有任何仿真兜底**。
 *
 * 数据来自 WiFi（2027-01-02 起 BLE 全部不用了）：
 *  [WifiCanLink] 用 TCP 收板子的全量帧流，在手机端解出 0x320 车速 / 0x280 转速 /
 *  0x531 转向灯。这里每 50 ms 采一次它的最新读数，做取整和转向灯迟滞。
 *
 *  - 有新鲜读数 → [LinkStatus.LIVE]（dataValid 由 0x320+0x280 最近 2 s 都出现过决定）
 *  - 连上但没数据 → 显示 "--" + 「已连接 · 无数据」
 *  - 没连上 → 显示 "--" + 「搜索板子… / 连接中」
 */
class DashboardViewModel(app: Application) : AndroidViewModel(app) {

    private val _state = MutableStateFlow(DashboardState(link = LinkStatus.SCANNING))
    val state: StateFlow<DashboardState> = _state.asStateFlow()

    private val leftLatch = TurnSignalLatch()
    private val rightLatch = TurnSignalLatch()

    /** App 在前台才刷新；退到后台就停（记录服务不受影响）。 */
    @Volatile
    private var foreground = true

    init {
        WifiCanLink.bind(app)
        // 前台默认 true：VM 创建（Activity onCreate）时就把 WiFi 链路的「有人要数据」置上。
        WifiCanLink.setForeground(app, true)
    }

    private val ticker: Job = viewModelScope.launch {
        while (isActive) {
            // 后台不采样也不重排 UI，等回前台
            if (!foreground) {
                delay(200L)
                continue
            }
            val now = SystemClock.elapsedRealtime()
            val live = WifiCanLink.reading
            val fresh = live != null && now - live.atMillis <= LIVE_STALE_MILLIS

            _state.value = if (fresh && live != null) {
                DashboardState(
                    speedKmh = live.speedKmh.roundToInt(),
                    // 转速取整到百位，跟真车仪表一致（APP-BRIEF 七：不显示小数）
                    rpm = (live.rpm / 100f).roundToInt() * 100,
                    leftTurn = leftLatch.update(live.left, now),
                    rightTurn = rightLatch.update(live.right, now),
                    gear = live.gear,
                    dataValid = live.valid,
                    link = LinkStatus.LIVE,
                )
            } else {
                // 没有实时数据：不猜、不模拟。数值留 0，但 dataValid=false，
                // 界面据此显示 "--"，不会让人误以为车停着。
                DashboardState(
                    speedKmh = 0,
                    rpm = 0,
                    leftTurn = leftLatch.update(false, now),
                    rightTurn = rightLatch.update(false, now),
                    gear = null,
                    dataValid = false,
                    link = linkStatusOf(WifiCanLink.linkState),
                )
            }

            delay(UPDATE_PERIOD_MILLIS)
        }
    }

    override fun onCleared() {
        ticker.cancel()
        WifiCanLink.setForeground(getApplication(), false)
        super.onCleared()
    }

    /** 由 Activity 的 onStart / onStop 调用。 */
    fun setForeground(nowForeground: Boolean) {
        if (foreground == nowForeground) return
        foreground = nowForeground
        WifiCanLink.setForeground(getApplication(), nowForeground)
    }

    private fun linkStatusOf(s: WifiLinkState): LinkStatus = when (s) {
        WifiLinkState.IDLE, WifiLinkState.SCANNING, WifiLinkState.RETRYING -> LinkStatus.SCANNING
        WifiLinkState.CONNECTING -> LinkStatus.CONNECTING
        WifiLinkState.CONNECTED -> LinkStatus.WAITING_DATA
    }

    companion object {
        /** 20 Hz，对应 50 ms 采样。 */
        const val UPDATE_PERIOD_MILLIS = 50L

        /** 多久没收到新读数就认为链路失效。 */
        const val LIVE_STALE_MILLIS = 1_000L
    }
}
