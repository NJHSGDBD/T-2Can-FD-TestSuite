package com.example.dashboardprobe.record

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * 用 2027-01-02 实车抓包里的真实帧，验证 7 个 P1 状态的解码。
 * 这些值目前只解码、不进 UI。
 */
class ExtraSignalsTest {

    private fun hex(s: String): ByteArray {
        val out = ByteArray(s.length / 2)
        for (i in out.indices) out[i] = s.substring(i * 2, i * 2 + 2).toInt(16).toByte()
        return out
    }

    private fun frame(id: Int, hex: String): StreamProtocol.FrameRecord =
        StreamProtocol.FrameRecord(0, 0, id, false, false, hex.length / 2, hex(hex))

    @Test
    fun coolantTemperature() {
        // 0x288 3652000000000000 -> 0x52*0.75-48 = 13.5 C
        val s = ExtraSignalsDecoder.apply(ExtraSignals(), frame(0x288, "3652000000000000"))
        assertEquals(13.5f, s.coolantTempC!!, 0.01f)
    }

    @Test
    fun fuelAndDoorAndOil() {
        val fuelFrame = frame(0x320, "20021A01000000BE") // Tankinhalt 26 L
        val s1 = ExtraSignalsDecoder.apply(ExtraSignals(), fuelFrame)
        assertEquals(26, s1.fuelLiters)
        assertFalse(s1.driverDoorOpen!!)

        val doorFrame = frame(0x320, "0100000000000080")
        val s2 = ExtraSignalsDecoder.apply(ExtraSignals(), doorFrame)
        assertTrue(s2.driverDoorOpen!!)

        val oilFrame = frame(0x320, "24021A0100010080")
        val s3 = ExtraSignalsDecoder.apply(ExtraSignals(), oilFrame)
        assertTrue(s3.oilPressureOk!!)
    }

    @Test
    fun outsideTemperature() {
        // 0x420 4CFF82001864FF04 -> 0x82*0.5-50 = 15.0 C
        val s = ExtraSignalsDecoder.apply(ExtraSignals(), frame(0x420, "4CFF82001864FF04"))
        assertEquals(15.0f, s.outsideTempC!!, 0.01f)
    }

    @Test
    fun brakeSignals() {
        val s1 = ExtraSignalsDecoder.apply(ExtraSignals(), frame(0x1AC, "3208000069410012"))
        assertTrue(s1.brakePedal!!)
        val s2 = ExtraSignalsDecoder.apply(ExtraSignals(), frame(0x1A0, "00480000FEFE0010"))
        assertTrue(s2.brakeLightSwitch!!)
    }

    @Test
    fun chargeLamp() {
        val s = ExtraSignalsDecoder.apply(ExtraSignals(), frame(0x470, "800115152000001F"))
        assertTrue(s.chargeLamp!!)
    }
}
