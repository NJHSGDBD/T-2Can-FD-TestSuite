package com.example.dashboardprobe.record

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class StreamProtocolTest {

    private fun hex(s: String): ByteArray {
        val out = ByteArray(s.length / 2)
        for (i in out.indices) {
            out[i] = s.substring(i * 2, i * 2 + 2).toInt(16).toByte()
        }
        return out
    }

    private fun record24(
        seq: Long, timeMs: Long, id: Int, dlc: Int, flags: Int, dataHex: String,
    ): ByteArray {
        val b = ByteArray(24)
        for (i in 0..3) {
            b[i] = (seq ushr (8 * i)).toByte()
            b[4 + i] = (timeMs ushr (8 * i)).toByte()
            b[8 + i] = (id ushr (8 * i)).toByte()
        }
        b[12] = dlc.toByte()
        b[13] = flags.toByte()
        val d = hex(dataHex)
        System.arraycopy(d, 0, b, 14, d.size)
        return b
    }

    @Test
    fun beaconIsParsed() {
        val b = StreamProtocol.parseBeacon("T2CAN-VW;ip=192.168.43.7;port=3333;fw=2\n")
        assertNotNull(b)
        assertEquals("192.168.43.7", b!!.ip)
        assertEquals(3333, b.port)
        assertEquals(2, b.fw)
    }

    @Test
    fun foreignBeaconIsRejected() {
        assertNull(StreamProtocol.parseBeacon("some other device"))
        assertNull(StreamProtocol.parseBeacon("T2CAN-VW;port=3333"))
    }

    @Test
    fun sinceSeqIsLittleEndian() {
        assertArrayEquals(hex("34120000"), StreamProtocol.sinceSeqBytes(0x1234))
    }

    @Test
    fun recordIsParsed() {
        // 0x531 real frame 00117160 (left blink on-phase), dlc 4
        val rec = StreamProtocol.parseRecord(
            record24(seq = 7, timeMs = 123456, id = 0x531, dlc = 4, flags = 0, dataHex = "00117160"),
        )
        assertEquals(7L, rec.seq)
        assertEquals(123456L, rec.timeMs)
        assertEquals(0x531, rec.id)
        assertEquals(4, rec.dlc)
        assertFalse(rec.extended)
        assertFalse(rec.rtr)
        assertArrayEquals(hex("0011716000000000"), rec.data)
    }

    @Test
    fun extendedAndRtrFlagsAreParsed() {
        val rec = StreamProtocol.parseRecord(
            record24(1, 2, 0x12345678, 0, flags = 3, dataHex = ""),
        )
        assertTrue(rec.extended)
        assertTrue(rec.rtr)
        assertEquals(0, rec.dlc)
    }

    @Test
    fun batchIsParsed() {
        val a = record24(1, 100, 0x280, 8, 0, "0100000000002100")
        val b = record24(2, 110, 0x531, 4, 0, "0012F2E0")
        val buf = ByteArray(8 + 24 + 24)
        buf[0] = 0x56
        buf[1] = 0x43
        buf[2] = 1
        buf[3] = 1
        buf[4] = 2
        buf[5] = 0
        System.arraycopy(a, 0, buf, 8, 24)
        System.arraycopy(b, 0, buf, 8 + 24, 24)

        val recs = StreamProtocol.parseBatch(buf)
        assertNotNull(recs)
        assertEquals(2, recs!!.size)
        assertEquals(0x280, recs[0].id)
        assertEquals(0x531, recs[1].id)
    }

    @Test
    fun heartbeatIsAnEmptyBatch() {
        val buf = ByteArray(8)
        buf[0] = 0x56; buf[1] = 0x43; buf[2] = 1; buf[3] = 1
        val recs = StreamProtocol.parseBatch(buf)
        assertNotNull(recs)
        assertTrue(recs!!.isEmpty())
    }

    @Test
    fun badMagicOrShortBufferIsRejected() {
        assertNull(StreamProtocol.parseBatch(ByteArray(3)))
        val buf = ByteArray(8)
        buf[0] = 0x58; buf[1] = 0x43; buf[2] = 1; buf[3] = 1
        assertNull(StreamProtocol.parseBatch(buf))
    }
}
