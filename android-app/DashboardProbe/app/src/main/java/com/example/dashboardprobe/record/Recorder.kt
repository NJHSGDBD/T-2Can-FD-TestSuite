package com.example.dashboardprobe.record

import android.content.Context
import android.content.Intent
import androidx.core.content.ContextCompat
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

/**
 * 全量 CAN 记录的状态 + 启动/停止入口。
 *
 * 记录本体跑在 [RecordingService]（前台服务）里 —— 息屏、切到别的 App、
 * 都还会继续录；只有在这里 [stop] 才停。
 */
data class RecorderState(
    val active: Boolean = false,
    val connected: Boolean = false,
    val boardIp: String? = null,
    val startedAtWallMs: Long = 0L,
    val elapsedMs: Long = 0L,
    val frames: Long = 0L,
    val bytes: Long = 0L,
    val gaps: Long = 0L,
    val filePath: String? = null,
    val lastError: String? = null,
    /** P1 扩展状态：现在只接收/解码，不显示。 */
    val extra: ExtraSignals = ExtraSignals(),
)

object Recorder {
    private val _state = MutableStateFlow(RecorderState())
    val state: StateFlow<RecorderState> = _state.asStateFlow()

    internal fun publish(transform: (RecorderState) -> RecorderState) {
        _state.value = transform(_state.value)
    }

    fun start(context: Context) {
        val intent = Intent(context, RecordingService::class.java)
            .setAction(RecordingService.ACTION_START)
        ContextCompat.startForegroundService(context, intent)
    }

    fun stop(context: Context) {
        val intent = Intent(context, RecordingService::class.java)
            .setAction(RecordingService.ACTION_STOP)
        context.startService(intent)
    }
}
