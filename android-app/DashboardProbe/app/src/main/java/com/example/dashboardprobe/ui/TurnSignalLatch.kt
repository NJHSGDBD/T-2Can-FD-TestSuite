package com.example.dashboardprobe.ui

/**
 * 转向灯迟滞。
 *
 * 真车转向灯是 0/1 交替闪烁（约 1.5 Hz），直接拿去控制画面会跟着闪，所以：
 *  - 检测到第一次亮 → 立刻认为"在转向"
 *  - 持续熄灭超过 [holdMillis]（默认 1.5 s）→ 才认为"转向结束"
 *
 * 这样 CAN 上 333 ms 的通断不会穿透到 UI；信号真停了 1.5 s 之后箭头才关。
 *
 * 放在 App 侧而不是固件里，是因为迟滞时长以后可能要跟盲区摄像头联动，
 * 改 App 比重新烧固件方便。
 */
class TurnSignalLatch(private val holdMillis: Long = 1_500L) {
    private var latched = false
    private var lastOnMillis = 0L

    fun update(raw: Boolean, nowMillis: Long): Boolean {
        if (raw) {
            latched = true
            lastOnMillis = nowMillis
        } else if (latched && nowMillis - lastOnMillis > holdMillis) {
            latched = false
        }
        return latched
    }
}
