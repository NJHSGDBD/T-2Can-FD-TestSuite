package com.example.dashboardprobe.wifi

import android.content.Context
import android.net.wifi.WifiManager
import android.os.SystemClock
import android.util.Log
import com.example.dashboardprobe.record.ExtraSignals
import com.example.dashboardprobe.record.ExtraSignalsDecoder
import com.example.dashboardprobe.record.Recorder
import com.example.dashboardprobe.record.StreamProtocol
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.delay
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import org.json.JSONObject
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.io.InputStream
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetSocketAddress
import java.net.Socket
import java.net.SocketTimeoutException
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

enum class WifiLinkState { IDLE, SCANNING, CONNECTING, CONNECTED, RETRYING }

/** 从 WiFi 帧流解码出来的仪表盘读数（atMillis 是 SystemClock.elapsedRealtime）。 */
data class WifiDashReading(
    val speedKmh: Float,
    val rpm: Float,
    val left: Boolean,
    val right: Boolean,
    val gear: String?,
    val valid: Boolean,
    val atMillis: Long,
)

/**
 * 唯一的 WiFi 数据链路（2027-01-02 起 BLE 全部不用了）。
 *
 * 一条 TCP 连接同时做两件事：
 *   - 仪表盘：从原始帧里解 0x320 车速、0x280 转速、0x531 转向灯
 *   - 全量记录：设置页点「开始全量记录」后把原始帧原样写文件
 *
 * 只要「App 在前台」或「正在记录」任一成立，这条链路就保持连接。
 * 退到后台且没在记录时断开（省电）；记录中即使退后台/息屏也继续
 * （由 RecordingService 前台服务保活）。
 */
object WifiCanLink {
    private const val TAG = "WifiCanLink"

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    private var job: Job? = null

    @Volatile private var appContext: Context? = null
    @Volatile private var foreground = false
    @Volatile private var recording = false
    private var multicastLock: WifiManager.MulticastLock? = null

    @Volatile var linkState: WifiLinkState = WifiLinkState.IDLE
        private set

    /** 最新一次解码出的仪表读数；ViewModel 每 50 ms 采样。 */
    @Volatile var reading: WifiDashReading? = null
        private set

    // 解码状态（只在 runLoop 线程里写）
    private var speedRaw = 0
    private var rpmRaw = 0
    private var leftRaw = false
    private var rightRaw = false
    private var seenSpeed = false
    private var seenRpm = false
    private var seenSpeedAt = 0L
    private var seenRpmAt = 0L
    private var lastValid = false
    private var gearText: String? = null
    private var seenGearAt = 0L
    private var lastLoggedGear: String? = null

    fun bind(context: Context) {
        appContext = context.applicationContext
    }

    /** App 是否在前台（Activity onStart/onStop）。 */
    fun setForeground(context: Context?, value: Boolean) {
        if (context != null) appContext = context.applicationContext
        if (foreground == value) return
        foreground = value
        onDemandChanged()
    }

    /** 是否在全量记录（设置页按钮经 RecordingService 调过来）。 */
    fun setRecording(context: Context?, value: Boolean) {
        if (context != null) appContext = context.applicationContext
        if (recording == value) return
        recording = value
        if (!value) {
            Recorder.publish { it.copy(active = false, connected = false) }
        } else {
            Recorder.publish {
                it.copy(
                    active = true,
                    connected = false,
                    startedAtWallMs = System.currentTimeMillis(),
                    elapsedMs = 0,
                    frames = 0,
                    bytes = 0,
                    gaps = 0,
                    filePath = null,
                    lastError = null,
                )
            }
        }
        onDemandChanged()
    }

    private fun onDemandChanged() {
        val want = foreground || recording
        if (want) {
            if (job?.isActive != true) {
                acquireMulticastLock()
                job = scope.launch { runLoop() }
            }
        } else {
            job?.cancel()
            job = null
            releaseMulticastLock()
            linkState = WifiLinkState.IDLE
            reading = null
        }
    }

    // ------------------------------------------------------------------ loop

    private class Session(val file: File, val out: FileOutputStream, val startedAtWallMs: Long) {
        var frames = 0L
        var bytes = 0L
        var gaps = 0L
    }

    private suspend fun runLoop() {
        var lastSeq = 0L
        var extra = ExtraSignals()
        var session: Session? = null
        var recOn = false
        var candidate: StreamProtocol.BoardInfo? = loadLastBoard()
        var connected = false
        var lastUi = 0L
        var lastError: String? = null

        fun publish(force: Boolean = false) {
            val s = session ?: return
            val now = System.currentTimeMillis()
            if (!force && now - lastUi < 200) return
            lastUi = now
            Recorder.publish {
                it.copy(
                    active = true,
                    connected = connected,
                    elapsedMs = now - s.startedAtWallMs,
                    frames = s.frames,
                    bytes = s.bytes,
                    gaps = s.gaps,
                    filePath = s.file.absolutePath,
                    extra = extra,
                    lastError = lastError ?: it.lastError,
                )
            }
        }

        fun syncRecording() {
            if (recording == recOn) return
            if (recording) {
                try {
                    val s = openSession()
                    if (s == null) {
                        lastError = "无法创建记录文件"
                        Recorder.publish { it.copy(lastError = lastError) }
                    } else {
                        session = s
                        recOn = true
                        lastUi = 0L
                        Recorder.publish {
                            it.copy(
                                active = true,
                                startedAtWallMs = s.startedAtWallMs,
                                elapsedMs = 0,
                                frames = 0,
                                bytes = 0,
                                gaps = 0,
                                filePath = s.file.absolutePath,
                                lastError = null,
                            )
                        }
                        publish(true)
                        Log.i(TAG, "recording start ${s.file.name}")
                    }
                } catch (t: Throwable) {
                    lastError = t.message ?: t.javaClass.simpleName
                    Recorder.publish { it.copy(lastError = lastError) }
                }
            } else {
                try {
                    session?.out?.close()
                } catch (_: Throwable) {
                }
                session = null
                recOn = false
                Recorder.publish { it.copy(active = false, connected = false) }
                Log.i(TAG, "recording stop")
            }
        }

        try {
            while (currentCoroutineContext().isActive) {
                if (!foreground && !recording) break

                syncRecording()

                val board = candidate
                if (board == null) {
                    linkState = WifiLinkState.SCANNING
                    candidate = discoverBoard()
                    continue
                }

                linkState = WifiLinkState.CONNECTING
                try {
                    Socket().use { sock ->
                        sock.tcpNoDelay = true
                        sock.connect(InetSocketAddress(board.ip, board.port), 2500)
                        sock.soTimeout = 5000
                        val os = sock.getOutputStream()
                        os.write(StreamProtocol.sinceSeqBytes(lastSeq))
                        os.flush()
                        connected = true
                        linkState = WifiLinkState.CONNECTED
                        Log.i(TAG, "connected ${board.ip}:${board.port} since=$lastSeq")
                        publish(true)

                        val input: InputStream = sock.getInputStream()
                        val header = ByteArray(StreamProtocol.HEADER_SIZE)
                        while (currentCoroutineContext().isActive) {
                            if (!readFully(input, header, header.size)) break
                            if (header[0] != 'V'.code.toByte() || header[1] != 'C'.code.toByte() ||
                                header[2].toInt() != StreamProtocol.BATCH_VERSION ||
                                header[3].toInt() != StreamProtocol.BATCH_TYPE_FRAMES
                            ) {
                                throw IOException("bad stream header")
                            }
                            val count = StreamProtocol.readU16Le(header, 4)
                            if (count > StreamProtocol.MAX_BATCH) {
                                throw IOException("bad batch count $count")
                            }
                            val body = ByteArray(count * StreamProtocol.RECORD_SIZE)
                            if (!readFully(input, body, body.size)) break

                            syncRecording()

                            if (count > 0) {
                                val nowMono = SystemClock.elapsedRealtime()
                                for (i in 0 until count) {
                                    val rec = StreamProtocol.parseRecord(body, i * StreamProtocol.RECORD_SIZE)
                                    decodeForDashboard(rec, nowMono)
                                    if (lastSeq != 0L && rec.seq > lastSeq + 1) {
                                        session?.let { it.gaps += rec.seq - lastSeq - 1 }
                                    }
                                    lastSeq = rec.seq
                                    extra = ExtraSignalsDecoder.apply(extra, rec)
                                }
                                session?.let { s ->
                                    s.out.write(body)
                                    s.out.flush()
                                    s.frames += count
                                    s.bytes += body.size.toLong()
                                }
                            }
                            publish()
                        }
                    }
                } catch (e: CancellationException) {
                    throw e
                } catch (e: SocketTimeoutException) {
                    // 心跳 1 秒一次，5 秒没数据当断线，重连后会用 sinceSeq 补
                } catch (e: Exception) {
                    lastError = e.message ?: e.javaClass.simpleName
                    Recorder.publish { it.copy(lastError = lastError) }
                }

                connected = false
                linkState = WifiLinkState.SCANNING
                candidate = null
                publish(true)
                delay(300)
            }
        } finally {
            try {
                session?.out?.close()
            } catch (_: Throwable) {
            }
            if (session != null) {
                Recorder.publish { it.copy(active = false, connected = false) }
            }
            reading = null
            linkState = WifiLinkState.IDLE
        }
    }

    // ---------------------------------------------------------------- decode

    private fun decodeForDashboard(rec: StreamProtocol.FrameRecord, nowMono: Long) {
        if (!rec.extended) {
            val d = rec.data
            when (rec.id) {
                0x320 -> if (rec.dlc >= 5) {
                    // Kombi_1 Geschwindigkeit__Kombi_1_ : bit 25, 15 bit Intel, x0.01 km/h
                    speedRaw = intelBits(d, 25, 15).toInt()
                    seenSpeed = true
                    seenSpeedAt = nowMono
                }

                0x280 -> if (rec.dlc >= 4) {
                    // Motor_1 Motordrehzahl : bit 16, 16 bit Intel, x0.25 rpm
                    rpmRaw = intelBits(d, 16, 16).toInt()
                    seenRpm = true
                    seenRpmAt = nowMono
                }

                0x531 -> if (rec.dlc >= 2) {
                    // Blink_Status: byte1 bit0 = left on-phase, bit1 = right on-phase
                    leftRaw = (d[1].toInt() and 0x01) != 0
                    rightRaw = (d[1].toInt() and 0x02) != 0
                }

                0x440 -> if (rec.dlc >= 2) {
                    // Getriebe_1 (DBC 有明确值表):
                    //   GE1_Zielgang bits 8..11 = 当前/目标挡
                    //   GE1_Wahl_Pos bits 12..15 = 选择杆位置 / 驾驶程序 (D/S)
                    val b = d[1].toInt() and 0xFF
                    gearText = GearDisplay.fromGetriebe1(b and 0x0F, b ushr 4)
                    seenGearAt = nowMono
                }
            }
        }
        val valid = seenSpeed && seenRpm &&
            nowMono - seenSpeedAt < 2000L && nowMono - seenRpmAt < 2000L
        if (valid != lastValid) {
            lastValid = valid
            Log.i(
                TAG,
                "dashboard valid=$valid speedRaw=$speedRaw rpmRaw=$rpmRaw left=$leftRaw right=$rightRaw",
            )
        }
        val gearNow = if (nowMono - seenGearAt <= 2000L) gearText else null
        if (gearNow != lastLoggedGear) {
            lastLoggedGear = gearNow
            Log.i(TAG, "gear=$gearNow")
        }
        reading = WifiDashReading(
            speedKmh = speedRaw * 0.01f,
            rpm = rpmRaw * 0.25f,
            left = leftRaw,
            right = rightRaw,
            gear = gearNow,
            valid = valid,
            atMillis = nowMono,
        )
    }

    private fun intelBits(data: ByteArray, start: Int, len: Int): Long {
        val bytes = (start + len + 7) / 8
        var v = 0L
        for (i in 0 until bytes) {
            v = v or ((data[i].toLong() and 0xFF) shl (8 * i))
        }
        return (v ushr start) and ((1L shl len) - 1L)
    }

    // ------------------------------------------------------------- discovery

    private fun loadLastBoard(): StreamProtocol.BoardInfo? {
        val ctx = appContext ?: return null
        val p = ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
        val ip = p.getString(KEY_IP, null) ?: return null
        val port = p.getInt(KEY_PORT, StreamProtocol.TCP_PORT)
        return StreamProtocol.BoardInfo(ip, port)
    }

    private fun saveLastBoard(b: StreamProtocol.BoardInfo) {
        val ctx = appContext ?: return
        ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit()
            .putString(KEY_IP, b.ip).putInt(KEY_PORT, b.port).apply()
    }

    private suspend fun discoverBoard(timeoutMs: Long = 4000): StreamProtocol.BoardInfo? {
        val deadline = SystemClock.elapsedRealtime() + timeoutMs
        try {
            DatagramSocket(null).use { ds ->
                ds.reuseAddress = true
                ds.broadcast = true
                ds.bind(InetSocketAddress(StreamProtocol.UDP_PORT))
                ds.soTimeout = 500
                val buf = ByteArray(512)
                while (SystemClock.elapsedRealtime() < deadline) {
                    currentCoroutineContext().ensureActive()
                    try {
                        val p = DatagramPacket(buf, buf.size)
                        ds.receive(p)
                        val text = String(p.data, p.offset, p.length, Charsets.UTF_8)
                        val b = StreamProtocol.parseBeacon(text)
                        if (b != null) {
                            saveLastBoard(b)
                            Recorder.publish { it.copy(boardIp = b.ip) }
                            return b
                        }
                    } catch (_: SocketTimeoutException) {
                    }
                }
            }
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            Recorder.publish { it.copy(lastError = "UDP 发现失败: ${e.message}") }
        }
        return null
    }

    private fun readFully(input: InputStream, buf: ByteArray, n: Int): Boolean {
        var off = 0
        while (off < n) {
            val r = input.read(buf, off, n - off)
            if (r < 0) return false
            off += r
        }
        return true
    }

    // ------------------------------------------------------------- recording

    private fun openSession(): Session? {
        val ctx = appContext ?: return null
        val dir = File(ctx.filesDir, "recordings").apply { mkdirs() }
        val stamp = SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(Date())
        var file = File(dir, "rec-$stamp.vcan")
        var n = 1
        while (file.exists()) {
            file = File(dir, "rec-$stamp-${n++}.vcan")
        }
        val out = FileOutputStream(file, true)
        val startedAt = System.currentTimeMillis()
        writeMeta(file, startedAt)
        return Session(file, out, startedAt)
    }

    private fun writeMeta(file: File, startedAt: Long) {
        try {
            val ctx = appContext
            val meta = JSONObject()
                .put("format", "vw_golf_dash-tcp-v1")
                .put("recordFile", file.name)
                .put("startedAtEpochMs", startedAt)
                .put("phoneModel", "${android.os.Build.MANUFACTURER} ${android.os.Build.MODEL}")
                .put(
                    "recordLayout",
                    "24-byte little-endian CapturedFrame: seq u32, time_ms u32, id u32, " +
                        "len u8, flags u8 (bit0 ext, bit1 rtr), data[8], pad[2]",
                )
            File(file.absolutePath + ".json").writeText(meta.toString(2), Charsets.UTF_8)
        } catch (_: Throwable) {
        }
    }

    // ------------------------------------------------------------- wifi lock

    private fun acquireMulticastLock() {
        if (multicastLock != null) return
        val ctx = appContext ?: return
        try {
            val wm = ctx.getSystemService(Context.WIFI_SERVICE) as? WifiManager ?: return
            multicastLock = wm.createMulticastLock("t2can-record").apply {
                setReferenceCounted(false)
                acquire()
            }
        } catch (_: Throwable) {
        }
    }

    private fun releaseMulticastLock() {
        try {
            multicastLock?.release()
        } catch (_: Throwable) {
        }
        multicastLock = null
    }

    private const val PREFS = "record_board"
    private const val KEY_IP = "last_ip"
    private const val KEY_PORT = "last_port"
}
