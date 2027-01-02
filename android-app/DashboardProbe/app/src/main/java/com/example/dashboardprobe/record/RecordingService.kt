package com.example.dashboardprobe.record

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder
import androidx.core.app.NotificationCompat
import com.example.dashboardprobe.MainActivity
import com.example.dashboardprobe.wifi.WifiCanLink
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch

/**
 * 全量 CAN 记录的前台服务。
 *
 * 2027-01-02 起所有数据都走 WiFi 的 [WifiCanLink]（BLE 已不用）。
 * 这个服务只负责两件事：
 *  - 开关 WifiCanLink 的「记录」标志（同一个 TCP 连接继续给仪表盘供数）；
 *  - 用 connectedDevice 类型的前台服务 + 常驻通知把进程保活 ——
 *    息屏 / HOME / 切后台都还继续录；只有点「停止全量记录」才停。
 */
class RecordingService : Service() {

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    private var notifyJob: Job? = null

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onCreate() {
        super.onCreate()
        createNotificationChannel()
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        when (intent?.action) {
            ACTION_START -> {
                WifiCanLink.bind(applicationContext)
                try {
                    startForegroundCompat(buildNotification("正在准备全量记录…"))
                } catch (t: Throwable) {
                    Recorder.publish { it.copy(lastError = "前台服务启动失败: ${t.message}") }
                }
                WifiCanLink.setRecording(applicationContext, true)
                startNotifyLoop()
            }

            ACTION_STOP -> {
                WifiCanLink.setRecording(applicationContext, false)
                notifyJob?.cancel()
                notifyJob = null
                stopForeground(STOP_FOREGROUND_REMOVE)
                stopSelf()
            }

            else -> stopSelf()
        }
        return START_NOT_STICKY
    }

    override fun onDestroy() {
        notifyJob?.cancel()
        notifyJob = null
        scope.cancel()
        super.onDestroy()
    }

    private fun startNotifyLoop() {
        if (notifyJob?.isActive == true) return
        notifyJob = scope.launch {
            while (isActive) {
                val s = Recorder.state.value
                updateNotification(s.connected, s.frames, s.bytes)
                delay(2000L)
            }
        }
    }

    // ------------------------------------------------------------ notification

    private fun createNotificationChannel() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            val ch = NotificationChannel(
                CHANNEL_ID,
                "全量 CAN 记录",
                NotificationManager.IMPORTANCE_LOW,
            )
            ch.description = "全量 CAN 记录进行中的常驻通知"
            getSystemService(NotificationManager::class.java).createNotificationChannel(ch)
        }
    }

    private fun buildNotification(text: String): Notification {
        val pi = PendingIntent.getActivity(
            this,
            0,
            Intent(this, MainActivity::class.java),
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE,
        )
        return NotificationCompat.Builder(this, CHANNEL_ID)
            .setContentTitle("全量 CAN 记录")
            .setContentText(text)
            .setSmallIcon(android.R.drawable.stat_notify_sync)
            .setContentIntent(pi)
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .build()
    }

    private fun startForegroundCompat(n: Notification) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            startForeground(NOTIFICATION_ID, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE)
        } else {
            startForeground(NOTIFICATION_ID, n)
        }
    }

    private fun updateNotification(connected: Boolean, frames: Long, bytes: Long) {
        val text = if (connected) {
            "记录中 · 已收 $frames 帧 · ${bytes / 1024} KB"
        } else {
            "等待板子…（手机热点开了吗？）"
        }
        val nm = getSystemService(NotificationManager::class.java)
        nm.notify(NOTIFICATION_ID, buildNotification(text))
    }

    companion object {
        const val ACTION_START = "com.example.dashboardprobe.record.START"
        const val ACTION_STOP = "com.example.dashboardprobe.record.STOP"

        private const val CHANNEL_ID = "dash_record"
        private const val NOTIFICATION_ID = 9001
    }
}
