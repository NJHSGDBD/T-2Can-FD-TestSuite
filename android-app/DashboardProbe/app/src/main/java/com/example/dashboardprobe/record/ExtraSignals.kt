package com.example.dashboardprobe.record

/**
 * 仪表盘 P1 的 7 个扩展状态。
 *
 * 目前只解码、只放进 [RecorderState.extra] —— 不渲染到仪表盘。
 * 等以后定好怎么显示再接到 UI。
 *
 * 位号全部来自本车 DBC (`dbc/vw_cross_golf_pq35_2011.dbc`) 或 2027-01-02 实车抓包：
 *   brakePedal      0x1AC Bremse_8   BR8_Fa_bremst       bit 46
 *   brakeLightSwitch 0x1A0 Bremse_1  BR1_Lichtschalt     bit 11
 *   chargeLamp      0x470 BSG_Kombi  Lade_Kontrollampe   bit 7
 *   coolantTempC    0x288 Motor_2    MO2_Kuehlm_T        bit 8, 8 位, x0.75 - 48
 *   fuelLiters      0x320 Kombi_1    Tankinhalt          bit 16, 7 位
 *   outsideTempC    0x420 Kombi_2    Aussentemp ungefiltert bit 16, 8 位, x0.5 - 50
 *   driverDoorOpen  0x320 Kombi_1    Fahrertuer_4_1      bit 0
 *   oilPressureOk   0x320 Kombi_1    Oeldruck            bit 2
 */
data class ExtraSignals(
    val brakePedal: Boolean? = null,
    val brakeLightSwitch: Boolean? = null,
    val chargeLamp: Boolean? = null,
    val coolantTempC: Float? = null,
    val fuelLiters: Int? = null,
    val outsideTempC: Float? = null,
    val driverDoorOpen: Boolean? = null,
    val oilPressureOk: Boolean? = null,
)

object ExtraSignalsDecoder {

    /** 用一条新收到的帧更新状态；不相关的帧原样返回。 */
    fun apply(cur: ExtraSignals, rec: StreamProtocol.FrameRecord): ExtraSignals {
        if (rec.extended) return cur
        val d = rec.data
        val dlc = rec.dlc.coerceAtMost(8)
        return when (rec.id) {
            0x1AC -> if (dlc >= 6) cur.copy(brakePedal = bit(d, 46)) else cur
            0x1A0 -> if (dlc >= 2) cur.copy(brakeLightSwitch = bit(d, 11)) else cur
            0x470 -> if (dlc >= 1) cur.copy(chargeLamp = bit(d, 7)) else cur
            0x288 -> if (dlc >= 2) {
                cur.copy(coolantTempC = intelBits(d, 8, 8).toFloat() * 0.75f - 48f)
            } else cur

            0x320 -> if (dlc >= 3) {
                cur.copy(
                    fuelLiters = intelBits(d, 16, 7).toInt(),
                    driverDoorOpen = bit(d, 0),
                    oilPressureOk = bit(d, 2),
                )
            } else cur

            0x420 -> if (dlc >= 3) {
                cur.copy(outsideTempC = intelBits(d, 16, 8).toFloat() * 0.5f - 50f)
            } else cur

            else -> cur
        }
    }

    private fun bit(data: ByteArray, n: Int): Boolean =
        ((data[n / 8].toInt() and 0xFF) ushr (n % 8)) and 1 == 1

    private fun intelBits(data: ByteArray, start: Int, len: Int): Long {
        val bytes = (start + len + 7) / 8
        var v = 0L
        for (i in 0 until bytes) {
            v = v or ((data[i].toLong() and 0xFF) shl (8 * i))
        }
        return (v ushr start) and ((1L shl len) - 1L)
    }
}
