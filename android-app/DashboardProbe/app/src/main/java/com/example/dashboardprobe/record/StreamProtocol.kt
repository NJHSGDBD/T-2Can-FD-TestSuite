package com.example.dashboardprobe.record

/**
 * 「全量 CAN 记录」链路协议 —— 与固件 `examples/vw_golf_dash/vw_golf_dash.ino` 对应。
 *
 * 发现：板子连上手机热点后，每秒向 UDP 33333 广播
 *   `T2CAN-VW;ip=192.168.43.7;port=3333;fw=2\n`
 *
 * 数据：App 连 TCP 3333，立刻发 4 字节小端 `sinceSeq`：
 *   0        → 从下一帧开始（新会话）
 *   其它     → 让板子把 ring 里 sinceSeq+1 之后的帧补发一遍（断线重连填补空档）
 *
 * 板子回的每一批：
 *   header 8 字节：'V' 'C' | version=1 | type=1 | count (u16 LE) | reserved
 *   接着 count 条 24 字节记录（小端）：
 *     u32 seq | u32 time_ms | u32 id | u8 len | u8 flags | u8 data[8] | pad[2]
 *     flags: bit0 = extended, bit1 = RTR
 *   count = 0 是心跳（总线安静时每秒一次）。
 *
 * 这个文件是纯 Kotlin，不碰 Android API —— 可以在 JVM 单元测试里直接跑。
 */
object StreamProtocol {

    const val UDP_PORT = 33333
    const val TCP_PORT = 3333
    const val BEACON_PREFIX = "T2CAN-VW"

    const val HEADER_SIZE = 8
    const val RECORD_SIZE = 24
    const val BATCH_VERSION = 1
    const val BATCH_TYPE_FRAMES = 1
    const val MAX_BATCH = 2000

    private const val FLAG_EXTENDED = 0x01
    private const val FLAG_RTR = 0x02

    data class BoardInfo(val ip: String, val port: Int, val fw: Int = 0)

    /**
     * 一条 24 字节的原始帧记录。seq 是板子全局递增的帧序号，
     * time_ms 是板子上电后的毫秒数（millis()）。
     */
    data class FrameRecord(
        val seq: Long,
        val timeMs: Long,
        val id: Int,
        val extended: Boolean,
        val rtr: Boolean,
        val dlc: Int,
        val data: ByteArray,
    ) {
        override fun equals(other: Any?): Boolean {
            if (this === other) return true
            if (other !is FrameRecord) return false
            return seq == other.seq && timeMs == other.timeMs && id == other.id &&
                extended == other.extended && rtr == other.rtr && dlc == other.dlc &&
                data.contentEquals(other.data)
        }

        override fun hashCode(): Int {
            var h = seq.hashCode()
            h = 31 * h + timeMs.hashCode()
            h = 31 * h + id
            h = 31 * h + extended.hashCode()
            h = 31 * h + rtr.hashCode()
            h = 31 * h + dlc
            h = 31 * h + data.contentHashCode()
            return h
        }
    }

    /** 解析 UDP 广播文本；不是本系统的广播时返回 null。 */
    fun parseBeacon(text: String): BoardInfo? {
        val s = text.trim()
        if (!s.startsWith(BEACON_PREFIX)) return null
        var ip: String? = null
        var port = TCP_PORT
        var fw = 0
        for (part in s.split(';')) {
            val eq = part.indexOf('=')
            if (eq <= 0) continue
            val key = part.substring(0, eq).trim()
            val value = part.substring(eq + 1).trim()
            when (key) {
                "ip" -> ip = value
                "port" -> port = value.toIntOrNull() ?: port
                "fw" -> fw = value.toIntOrNull() ?: 0
            }
        }
        if (ip.isNullOrBlank()) return null
        return BoardInfo(ip, port, fw)
    }

    /** 4 字节小端的 sinceSeq。 */
    fun sinceSeqBytes(lastSeq: Long): ByteArray = byteArrayOf(
        lastSeq.toByte(),
        (lastSeq ushr 8).toByte(),
        (lastSeq ushr 16).toByte(),
        (lastSeq ushr 24).toByte(),
    )

    fun readU16Le(buf: ByteArray, off: Int): Int =
        (buf[off].toInt() and 0xFF) or ((buf[off + 1].toInt() and 0xFF) shl 8)

    fun readU32Le(buf: ByteArray, off: Int): Long =
        (buf[off].toLong() and 0xFF) or
            ((buf[off + 1].toLong() and 0xFF) shl 8) or
            ((buf[off + 2].toLong() and 0xFF) shl 16) or
            ((buf[off + 3].toLong() and 0xFF) shl 24)

    /** 解析 offset 处的一条 24 字节记录。调用前请确认 buffer 够长。 */
    fun parseRecord(buf: ByteArray, off: Int = 0): FrameRecord {
        val flags = buf[off + 13].toInt() and 0xFF
        val data = ByteArray(8)
        val n = (buf[off + 12].toInt() and 0xFF).coerceIn(0, 8)
        System.arraycopy(buf, off + 14, data, 0, n)
        return FrameRecord(
            seq = readU32Le(buf, off),
            timeMs = readU32Le(buf, off + 4),
            id = readU32Le(buf, off + 8).toInt(),
            extended = (flags and FLAG_EXTENDED) != 0,
            rtr = (flags and FLAG_RTR) != 0,
            dlc = buf[off + 12].toInt() and 0xFF,
            data = data,
        )
    }

    /**
     * 解析一批（header + count 条记录）。
     * 校验不通过（magic 错、版本错、长度不够、count 太大）返回 null。
     */
    fun parseBatch(buf: ByteArray, off: Int = 0): List<FrameRecord>? {
        if (buf.size < off + HEADER_SIZE) return null
        if (buf[off].toInt() != 0x56 || buf[off + 1].toInt() != 0x43) return null
        if (buf[off + 2].toInt() != BATCH_VERSION) return null
        if (buf[off + 3].toInt() != BATCH_TYPE_FRAMES) return null
        val count = readU16Le(buf, off + 4)
        if (count > MAX_BATCH) return null
        if (buf.size < off + HEADER_SIZE + count * RECORD_SIZE) return null
        val records = ArrayList<FrameRecord>(count)
        for (i in 0 until count) {
            records.add(parseRecord(buf, off + HEADER_SIZE + i * RECORD_SIZE))
        }
        return records
    }
}
