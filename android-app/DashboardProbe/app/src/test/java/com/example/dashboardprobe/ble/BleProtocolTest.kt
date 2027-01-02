package com.example.dashboardprobe.ble

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * 协议解析的单元测试。
 *
 * 用例值直接取自 `t2can-fd/BLE-PROTOCOL.md` 的示例包，
 * 这样固件和 App 的换算一旦有一边改错，这里就会红。
 */
class BleProtocolTest {

    private fun bytes(vararg v: Int) = ByteArray(v.size) { v[it].toByte() }

    @Test
    fun `文档示例包解析正确`() {
        // 38 18 | 50 2D | 0A | 2A | 00 00
        // 车速 0x1838 = 6200 → 62.00 km/h
        // 转速 0x2D50 = 11600 → 2900 rpm
        // flags 0x0A = 右转 + 有效
        val p = BleProtocol.parse(bytes(0x38, 0x18, 0x50, 0x2D, 0x0A, 0x2A, 0x00, 0x00))!!

        assertEquals(6200, p.speedRaw)
        assertEquals(62.00f, p.speedKmh, 0.001f)
        assertEquals(11600, p.rpmRaw)
        assertEquals(2900f, p.rpm, 0.001f)
        assertFalse(p.left)
        assertTrue(p.right)
        assertFalse(p.hazard)
        assertTrue(p.valid)
        assertEquals(0x2A, p.seq)
    }

    @Test
    fun `全零包不报有效`() {
        // 刚上电、车没通电时固件发这个：数值 0，但 valid=0
        val p = BleProtocol.parse(bytes(0, 0, 0, 0, 0, 0, 0, 0))!!
        assertEquals(0f, p.speedKmh, 0.001f)
        assertEquals(0f, p.rpm, 0.001f)
        assertFalse(p.valid)
    }

    @Test
    fun `标志位逐位解析`() {
        val left = BleProtocol.parse(bytes(0, 0, 0, 0, 0x01, 0, 0, 0))!!
        assertTrue(left.left)
        assertFalse(left.right)

        val right = BleProtocol.parse(bytes(0, 0, 0, 0, 0x02, 0, 0, 0))!!
        assertFalse(right.left)
        assertTrue(right.right)

        val hazard = BleProtocol.parse(bytes(0, 0, 0, 0, 0x04, 0, 0, 0))!!
        assertTrue(hazard.hazard)

        val all = BleProtocol.parse(bytes(0, 0, 0, 0, 0x0F, 0, 0, 0))!!
        assertTrue(all.left && all.right && all.hazard && all.valid)
    }

    @Test
    fun `小端字节序`() {
        // 0x01 0x02 小端 = 0x0201 = 513 → 5.13 km/h
        val p = BleProtocol.parse(bytes(0x01, 0x02, 0, 0, 0, 0, 0, 0))!!
        assertEquals(513, p.speedRaw)
        assertEquals(5.13f, p.speedKmh, 0.001f)
    }

    @Test
    fun `超过 0x7F 的字节按无符号处理`() {
        // 后半字节最高位是 1，Java 的 Byte 是有符号的，最容易在这里出错
        // 0xFF 0xFF = 65535 → 655.35 km/h；转速 65535 × 0.25 = 16383.75
        val p = BleProtocol.parse(bytes(0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF))!!
        assertEquals(65535, p.speedRaw)
        assertEquals(655.35f, p.speedKmh, 0.01f)
        assertEquals(65535, p.rpmRaw)
        assertEquals(16383.75f, p.rpm, 0.01f)
        assertEquals(255, p.seq)
    }

    @Test
    fun `长度不足返回 null`() {
        assertNull(BleProtocol.parse(bytes(1, 2, 3, 4, 5, 6, 7)))
        assertNull(BleProtocol.parse(ByteArray(0)))
    }

    @Test
    fun `多余字节不影响解析`() {
        // 有些机型会在后面追零，不该因此解析失败
        val p = BleProtocol.parse(bytes(0x38, 0x18, 0x50, 0x2D, 0x0A, 0x2A, 0, 0, 0xAA, 0xBB))!!
        assertEquals(62.00f, p.speedKmh, 0.001f)
    }

    @Test
    fun `丢包统计`() {
        assertEquals(0, BleProtocol.missedBetween(-1, 10))   // 第一包
        assertEquals(0, BleProtocol.missedBetween(10, 11))   // 连续
        assertEquals(3, BleProtocol.missedBetween(10, 14))   // 中间丢 3 个
        assertEquals(0, BleProtocol.missedBetween(255, 0))   // 序号回卷
        assertEquals(0, BleProtocol.missedBetween(10, 10))   // 重复包
    }
}
