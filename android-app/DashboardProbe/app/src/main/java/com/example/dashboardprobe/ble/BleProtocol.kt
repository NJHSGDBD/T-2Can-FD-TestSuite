package com.example.dashboardprobe.ble

/**
 * T-2CAN-FD 仪表盘 BLE 协议，见 `t2can-fd/BLE-PROTOCOL.md`。
 *
 * 8 字节小端：
 *  - 0..1 车速，uint16，×0.01 → km/h
 *  - 2..3 转速，uint16，×0.25 → rpm
 *  - 4    标志位：bit0 左转、bit1 右转、bit2 双闪、bit3 数据有效
 *  - 5    序号，0..255 循环
 *  - 6..7 预留
 *
 * 解析单独放一个文件、不碰 Android API，这样能在 JVM 单元测试里直接验。
 */
data class DashPacket(
    /** 原始值，×0.01 = km/h */
    val speedRaw: Int,
    /** 原始值，×0.25 = rpm */
    val rpmRaw: Int,
    val left: Boolean,
    val right: Boolean,
    val hazard: Boolean,
    /** 固件认为车速/转速都还新鲜。刚上电、车没通电、线接错时是 false。 */
    val valid: Boolean,
    val seq: Int,
) {
    val speedKmh: Float get() = speedRaw * 0.01f
    val rpm: Float get() = rpmRaw * 0.25f
}

object BleProtocol {

    const val DEVICE_NAME = "T2CAN-VW"
    const val SERVICE_UUID = "0000ffe0-0000-1000-8000-00805f9b34fb"
    const val DATA_UUID = "0000ffe1-0000-1000-8000-00805f9b34fb"

    /** 固定 8 字节。收到更短的包直接丢掉。 */
    const val PACKET_SIZE = 8

    private const val FLAG_LEFT = 0x01
    private const val FLAG_RIGHT = 0x02
    private const val FLAG_HAZARD = 0x04
    private const val FLAG_VALID = 0x08

    /** @return 解析结果；长度不够时返回 null。 */
    fun parse(data: ByteArray): DashPacket? {
        if (data.size < PACKET_SIZE) return null

        val speed = u16le(data, 0)
        val rpm = u16le(data, 2)
        val flags = data[4].toInt() and 0xFF

        return DashPacket(
            speedRaw = speed,
            rpmRaw = rpm,
            left = flags and FLAG_LEFT != 0,
            right = flags and FLAG_RIGHT != 0,
            hazard = flags and FLAG_HAZARD != 0,
            valid = flags and FLAG_VALID != 0,
            seq = data[5].toInt() and 0xFF,
        )
    }

    private fun u16le(data: ByteArray, offset: Int): Int =
        (data[offset].toInt() and 0xFF) or ((data[offset + 1].toInt() and 0xFF) shl 8)

    /**
     * 丢包数：按序号推算。正常相邻两包差 1（255 之后回到 0）。
     * 第一次收到包（[lastSeq] < 0）不算丢包。
     */
    fun missedBetween(lastSeq: Int, seq: Int): Int {
        if (lastSeq < 0) return 0
        val step = (seq - lastSeq + 256) and 0xFF
        return if (step == 0) 0 else step - 1
    }
}
