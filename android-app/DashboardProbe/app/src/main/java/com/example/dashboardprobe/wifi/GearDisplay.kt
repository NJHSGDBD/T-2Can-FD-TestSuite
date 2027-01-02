package com.example.dashboardprobe.wifi

/**
 * 挡位显示解码（0x440 Getriebe_1，DBC 有明确值表）。
 *
 * 字节 1（小端 4 bit + 4 bit）：
 *   - 低 4 位 `GE1_Zielgang`：当前/目标挡（DBC: 0=P, 1..5=1..5 挡, 7=R,
 *     8=6 挡, 9=7 挡, 10=8 挡; 14/15=无效/故障; 6="1m Gear" 不明确，先不显示）
 *   - 高 4 位 `GE1_Wahl_Pos`：选择杆位置/驾驶程序（DBC: 8=P, 7=R, 6=N, 5=D, 12=S）
 *
 * 显示成 `D1`、`S2` 这种形式；P / R / N 只显示字母。
 * 值不在 DBC 表里的（14/15）或不认识的，一律 null → 界面显示 "--"。
 *
 * 说明：这个 0x440 在 2027-01-02 的静态抓包里没出现过，所以是**默认候选信号源**，
 * 还要等一次挂 D/S 实际行驶的抓包来确认。
 */
object GearDisplay {
    fun fromGetriebe1(aimGear: Int, wahlPos: Int): String? {
        // GE1_Zielgang: 只有这些值有明确含义
        val gearNumber: String? = when (aimGear) {
            1 -> "1"
            2 -> "2"
            3 -> "3"
            4 -> "4"
            5 -> "5"
            8 -> "6"
            9 -> "7"
            10 -> "8"
            else -> null
        }
        // 15 = "Failure"：明确是故障值，不能当成普通未知值去配 D/S 字母
        if (aimGear == 15) return null

        val program: String? = when (wahlPos) {
            8 -> "P"
            7 -> "R"
            6 -> "N"
            5 -> "D"
            9 -> "U"
            12 -> "S"
            10, 11, 14 -> "M"
            else -> null
        }
        if (program == null) return gearNumber
        if (program == "P" || program == "R" || program == "N") return program
        return if (gearNumber == null) program else program + gearNumber
    }
}
