package com.example.dashboardprobe.ble

import android.Manifest
import android.annotation.SuppressLint
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothGattDescriptor
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.Context
import android.content.pm.PackageManager
import android.os.Build
import android.os.SystemClock
import android.util.Log
import androidx.core.content.ContextCompat
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import java.util.UUID

/** 连接状态，给 UI 显示用。 */
enum class LinkState {
    /** 还没启动。 */
    IDLE,

    /** 这台设备根本没有 BLE。 */
    NO_BLUETOOTH,

    /** 有蓝牙硬件，但用户把蓝牙关了。 */
    BLUETOOTH_OFF,

    /** 没拿到蓝牙权限（Android 12+ 要 BLUETOOTH_SCAN/CONNECT）。 */
    NO_PERMISSION,

    /** 正在扫 T2CAN-VW。 */
    SCANNING,

    /** 找到设备，正在建连 / 发现服务。 */
    CONNECTING,

    /** 已连上并订阅成功，但没有新鲜数据（车没通电、线没接）。 */
    CONNECTED,

    /** 断线重连前的等待。 */
    RETRYING,
}

/** 一帧仪表盘数据，时间戳是 [SystemClock.elapsedRealtime]。 */
class BleReading(
    val speedKmh: Float,
    val rpm: Float,
    val left: Boolean,
    val right: Boolean,
    val valid: Boolean,
    val missedSinceLast: Int,
    val atMillis: Long,
)

/**
 * 连 T-2CAN-FD、订阅 `ffe1`、把 8 字节包解成 [BleReading]。
 *
 * 设计取舍：
 *  - **不用 Flow**，只暴露 [reading] 这个 volatile 字段。数据是 20 Hz 的连续流，
 *    UI 本来就是 20 Hz 定时采样，多一层 Flow 只是多一次装箱。
 *  - **断线自动重连**：车一熄火板子就断电，BLE 必然断；来电后要能自己接上，
 *    否则每次上车都得手动重连。所以这里是一个"扫描 → 连 → 等断 → 重扫"的循环。
 *  - **不配对**：特征值是 READ+NOTIFY，不需要加密，连上直接订阅。
 */
class BleDashboardClient(private val context: Context) {

    private companion object {
        const val TAG = "DashBle"
        const val SCAN_TIMEOUT_MS = 20_000L
        const val CONNECT_TIMEOUT_MS = 15_000L
        const val RETRY_DELAY_MS = 3_000L
        val CCCD_UUID: UUID = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb")
    }

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    private var loop: Job? = null

    @Volatile
    var state: LinkState = LinkState.IDLE
        private set

    @Volatile
    var reading: BleReading? = null
        private set

    private val manager: BluetoothManager? by lazy {
        context.getSystemService(Context.BLUETOOTH_SERVICE) as? BluetoothManager
    }

    private var adapter: BluetoothAdapter? = null
    private var gatt: BluetoothGatt? = null
    private var scanCallback: ScanCallback? = null
    private var scanning = false

    /**
     * App 是否在前台。
     *
     * 退到后台就**停止扫描并且断开连接**：扫描会让蓝牙控制器反复开窗，是这里最耗电的部分；
     * 连接态虽然便宜一些，但 20 Hz 的 notify 也在持续唤醒。回到前台再重新扫，
     * 代价是 1–3 秒重连——仪表盘本来就是前台用的，值。
     */
    @Volatile private var foreground = true

    @Volatile private var connected = false
    @Volatile private var discovered: BluetoothDevice? = null
    private var lastSeq = -1

    // ---------------------------------------------------------------- 生命周期

    fun start() {
        if (loop?.isActive == true) return
        loop = scope.launch { runLoop() }
    }

    fun stop() {
        loop?.cancel()
        loop = null
        closeGatt()
        stopScan()
        state = LinkState.IDLE
    }

    /** 由 Activity 的 onStart / onStop 调用。 */
    fun setForeground(nowForeground: Boolean) {
        if (foreground == nowForeground) return
        foreground = nowForeground
        if (nowForeground) {
            Log.i(TAG, "resume: back to foreground, scan loop restarts")
        } else {
            // 立刻停手，不等循环下一轮：扫描和连接都关掉
            Log.i(TAG, "pause: app in background, scanning and connection stopped")
            stopScan()
            closeGatt()
            state = LinkState.IDLE
        }
    }

    // ---------------------------------------------------------------- 主循环

    private suspend fun runLoop() {
        adapter = manager?.adapter
        while (scope.coroutineContext.isActive) {
            // 后台：只在这儿等，不碰蓝牙
            if (!foreground) {
                delay(200L)
                continue
            }
            val a = adapter
            if (a == null) {
                state = LinkState.NO_BLUETOOTH
                delay(RETRY_DELAY_MS)
                continue
            }
            if (!a.isEnabled) {
                state = LinkState.BLUETOOTH_OFF
                delay(1_000L)
                continue
            }
            if (!hasPermission()) {
                state = LinkState.NO_PERMISSION
                delay(1_000L)
                continue
            }

            discovered = null
            startScan(a)
            // 等扫描结果，最多 SCAN_TIMEOUT_MS
            val scanDeadline = SystemClock.elapsedRealtime() + SCAN_TIMEOUT_MS
            while (SystemClock.elapsedRealtime() < scanDeadline && discovered == null && foreground) {
                delay(100L)
            }
            stopScan()
            if (!foreground) continue

            val device = discovered
            if (device == null) {
                state = LinkState.SCANNING   // 没找到就再扫一轮
                delay(RETRY_DELAY_MS)
                continue
            }

            state = LinkState.CONNECTING
            if (!connectAndWait(device)) {
                state = LinkState.RETRYING
                delay(RETRY_DELAY_MS)
                continue
            }

            // 连上了：一直待在这里直到断开
            state = LinkState.CONNECTED
            val waitDeadline = SystemClock.elapsedRealtime() + 24L * 60 * 60 * 1000
            // 除了等 onConnectionStateChange，还主动看蓝牙开关：有的机型关蓝牙时不回调
            // onConnectionStateChange，只靠 connected 会一直卡在"已连接"。
            while (connected &&
                adapter?.isEnabled == true &&
                SystemClock.elapsedRealtime() < waitDeadline
            ) {
                delay(500L)
            }
            closeGatt()
            state = LinkState.RETRYING
            delay(RETRY_DELAY_MS)
        }
    }

    // ---------------------------------------------------------------- 扫描

    @SuppressLint("MissingPermission")
    private fun startScan(a: BluetoothAdapter) {
        if (scanning) return
        val scanner = a.bluetoothLeScanner ?: return
        val cb = object : ScanCallback() {
            override fun onScanResult(callbackType: Int, result: ScanResult) {
                val dev = result.device ?: return
                val name = try { dev.name } catch (e: SecurityException) { null }
                val advertisesService = result.scanRecord
                    ?.serviceUuids
                    ?.any { it.uuid.toString().equals(BleProtocol.SERVICE_UUID, ignoreCase = true) }
                    ?: false
                if (name == BleProtocol.DEVICE_NAME || advertisesService) {
                    if (discovered == null) {
                        Log.i(TAG, "found ${name ?: dev.address} rssi=${result.rssi}")
                        discovered = dev
                    }
                }
            }

            override fun onScanFailed(errorCode: Int) {
                Log.w(TAG, "scan failed code=$errorCode")
            }
        }
        scanCallback = cb
        val settings = ScanSettings.Builder()
            .setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY)
            .build()
        try {
            scanner.startScan(null, settings, cb)
            scanning = true
            state = LinkState.SCANNING
        } catch (e: SecurityException) {
            Log.w(TAG, "startScan denied", e)
            state = LinkState.NO_PERMISSION
        }
    }

    @SuppressLint("MissingPermission")
    private fun stopScan() {
        if (!scanning) return
        val a = adapter ?: return
        try {
            scanCallback?.let { a.bluetoothLeScanner?.stopScan(it) }
        } catch (e: SecurityException) {
            // 忽略：可能刚好被用户撤了权限
        }
        scanning = false
        scanCallback = null
    }

    // ---------------------------------------------------------------- 连接

    @SuppressLint("MissingPermission")
    private suspend fun connectAndWait(device: BluetoothDevice): Boolean {
        val cb = gattCallback
        val g = try {
            device.connectGatt(context, false, cb, BluetoothDevice.TRANSPORT_LE)
        } catch (e: SecurityException) {
            Log.w(TAG, "connectGatt denied", e)
            state = LinkState.NO_PERMISSION
            return false
        } ?: return false
        gatt = g

        val deadline = SystemClock.elapsedRealtime() + CONNECT_TIMEOUT_MS
        while (SystemClock.elapsedRealtime() < deadline && !connected) {
            // connectGatt 是异步的，这里只等标志位
            delay(100L)
        }
        if (!connected) {
            closeGatt()
            return false
        }
        // 再等订阅完成（onDescriptorWrite 之后 notifyEnabled 才真生效），最多 5 s
        val subDeadline = SystemClock.elapsedRealtime() + 5_000L
        while (SystemClock.elapsedRealtime() < subDeadline && !notifyEnabled && connected) {
            delay(100L)
        }
        return connected
    }

    @Volatile private var notifyEnabled = false

    @SuppressLint("MissingPermission")
    private fun closeGatt() {
        val g = gatt ?: return
        gatt = null
        connected = false
        notifyEnabled = false
        try {
            g.disconnect()
        } catch (e: SecurityException) {
            // 忽略
        }
        g.close()
    }

    // ---------------------------------------------------------------- GATT 回调

    private val gattCallback = object : BluetoothGattCallback() {

        @SuppressLint("MissingPermission")
        override fun onConnectionStateChange(g: BluetoothGatt, status: Int, newState: Int) {
            when (newState) {
                BluetoothProfile.STATE_CONNECTED -> {
                    Log.i(TAG, "connected, discovering services")
                    connected = true
                    try {
                        g.discoverServices()
                    } catch (e: SecurityException) {
                        Log.w(TAG, "discoverServices denied", e)
                    }
                }

                BluetoothProfile.STATE_DISCONNECTED -> {
                    Log.i(TAG, "disconnected status=$status")
                    connected = false
                    notifyEnabled = false
                }

                else -> Log.d(TAG, "state=$newState status=$status")
            }
        }

        @SuppressLint("MissingPermission")
        override fun onServicesDiscovered(g: BluetoothGatt, status: Int) {
            val service = g.getService(UUID.fromString(BleProtocol.SERVICE_UUID))
            val ch = service?.getCharacteristic(UUID.fromString(BleProtocol.DATA_UUID))
            if (ch == null) {
                Log.w(TAG, "service/characteristic missing, disconnecting")
                closeGatt()
                return
            }
            try {
                g.setCharacteristicNotification(ch, true)
                val cccd = ch.getDescriptor(CCCD_UUID)
                if (cccd != null) {
                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                        g.writeDescriptor(cccd, BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE)
                    } else {
                        @Suppress("DEPRECATION")
                        run {
                            cccd.value = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
                            g.writeDescriptor(cccd)
                        }
                    }
                } else {
                    // 没有 CCCD 也先当作能收，onCharacteristicChanged 会告诉我们
                    notifyEnabled = true
                }
            } catch (e: SecurityException) {
                Log.w(TAG, "subscribe denied", e)
            }
        }

        @Deprecated("Deprecated in Java")
        override fun onDescriptorWrite(
            g: BluetoothGatt,
            descriptor: BluetoothGattDescriptor,
            status: Int,
        ) {
            if (descriptor.uuid == CCCD_UUID) {
                notifyEnabled = status == BluetoothGatt.GATT_SUCCESS
                Log.i(TAG, "subscribed status=$status enabled=$notifyEnabled")
            }
        }

        @Deprecated("Deprecated in Java")
        override fun onCharacteristicChanged(
            g: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
        ) {
            @Suppress("DEPRECATION")
            handle(characteristic.value)
        }

        override fun onCharacteristicChanged(
            g: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            value: ByteArray,
        ) {
            handle(value)
        }
    }

    // ---------------------------------------------------------------- 解析

    private fun handle(value: ByteArray?) {
        val packet = value?.let { BleProtocol.parse(it) } ?: return
        val missed = BleProtocol.missedBetween(lastSeq, packet.seq)
        lastSeq = packet.seq
        notifyEnabled = true
        reading = BleReading(
            speedKmh = packet.speedKmh,
            rpm = packet.rpm,
            left = packet.left,
            right = packet.right,
            valid = packet.valid,
            missedSinceLast = missed,
            atMillis = SystemClock.elapsedRealtime(),
        )
    }

    // ---------------------------------------------------------------- 权限

    private fun hasPermission(): Boolean = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
        granted(Manifest.permission.BLUETOOTH_SCAN) && granted(Manifest.permission.BLUETOOTH_CONNECT)
    } else {
        granted(Manifest.permission.ACCESS_FINE_LOCATION)
    }

    private fun granted(permission: String): Boolean =
        ContextCompat.checkSelfPermission(context, permission) == PackageManager.PERMISSION_GRANTED
}
