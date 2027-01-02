package com.example.dashboardprobe.ui

/**
 * 数据来源状态，给界面角上一层提示用（2027-01-02 起走 WiFi，不再有蓝牙状态）。
 *
 * 只有 [LIVE] + `dataValid` 才是"能显示的真数据"；其余一律当作"没有数据"，
 * 界面上车速/转速显示 "--"。**没有任何仿真状态**——仪表盘上出现假数据比空着更危险。
 */
enum class LinkStatus {
    /** 正在等板子的 UDP 广播（或重连中）。 */
    SCANNING,

    /** 找到设备，正在建连。 */
    CONNECTING,

    /** 连上了，但还没收到新鲜数据（车没通电 / CAN 线没接）。 */
    WAITING_DATA,

    /** 正在收实时数据。 */
    LIVE,

}

/**
 * 仪表盘要显示的全部状态。
 *
 * 字段名对应 APP-BRIEF.md 里定义的信号：
 *  - [speedKmh]  车速，来自 0x320 Kombi_1 / Geschwindigkeit__Kombi_1_（×0.01 km/h）
 *  - [rpm]       转速，来自 0x280 Motor_1 / Motordrehzahl（×0.25 rpm）
 *  - [leftTurn]  左转向灯，来自 0x390 Gate_Komf_1 / GK1_Blinker_li
 *  - [rightTurn] 右转向灯，来自 0x390 Gate_Komf_1 / GK1_Blinker_re
 *  - [gear]      挡位（D1 / S2 / P / R / N…），来自 0x440 Getriebe_1：
 *                GE1_Zielgang（挡位）+ GE1_Wahl_Pos（D/S 等程序）
 *
 * 单位已经在解码阶段换算成 km/h 和 rpm，UI 只负责显示。
 */
data class DashboardState(
    val speedKmh: Int = 0,
    val rpm: Int = 0,
    val leftTurn: Boolean = false,
    val rightTurn: Boolean = false,
    /** 挡位文字：D1 / S2 / P / R / N；没有数据时 null（界面显示 "--"）。 */
    val gear: String? = null,
    /** 固件认为车速/转速还新鲜。false 时 UI 不该把 0 当成"车停着"，应该显示 "--"。 */
    val dataValid: Boolean = false,
    val link: LinkStatus = LinkStatus.SCANNING,
) {
    /** 现在能不能显示具体数值。 */
    val hasLiveData: Boolean get() = link == LinkStatus.LIVE && dataValid
}
