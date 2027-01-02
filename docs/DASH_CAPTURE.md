# 仪表盘 + 全量 CAN 记录：`vw_golf_dash`（2027-01-02，**WiFi only**）

## 文件

| 文件 | 内容 |
|---|---|
| `examples/vw_golf_dash/vw_golf_dash.ino` | 固件：CAN A 500k 监听 + WiFi STA 连手机热点 + UDP 发现 + TCP 全量帧流 + PSRAM ring（**没有 BLE**）|
| `pio_vw_dash.ini` | 构建配置（`python pio_run.py run -c pio_vw_dash.ini`，或 `pio run -c pio_vw_dash.ini`）|
| `firmware/T-2Can-Fd_vw_golf_dash_20270102_merged_0x0.bin` | 合并镜像（0x0），已编译并烧到板子（COM7），WiFi 链路已在桌面验证 |
| `tools/vcan_to_csv.py` | 把 App 录的 `.vcan` 转成和 `/capture.csv` 同列的 CSV |
| `android-app/DashboardProbe/.../wifi/WifiCanLink.kt` | App 的唯一 WiFi 链路：UDP 发现 + TCP 帧流 + 仪表解码 + 记录落盘 |
| `android-app/DashboardProbe/.../record/` / `ui/SettingsScreen.kt` | 记录状态 + 前台服务 + 设置页 |

固件 SHA256：`0c4365d8acf0ffcc4c5606f40760112e8171dd69aac480e3378050f0f997697e`

> **2027-01-02 更新：BLE 全部不用了。** App 统一走“手机热点 → 板子 WiFi”。仪表盘的数据也从同一条
> TCP 帧流里解（0x280 / 0x320 / 0x531），记录只是把同一路帧再写进文件。

## 链路

```
车 CAN A 500 kbps（MCP2518FD，LISTEN_ONLY，不发 ACK / 不发帧）
   │
   ▼
T-2Can-FD（vw_golf_dash，WiFi only）
   ├─ UDP 33333：每秒广播 `T2CAN-VW;ip=<ip>;port=3333;fw=3`
   └─ TCP 3333：全量原始帧流（24 字节/帧）
            │
            ▼
   手机 App（同一个小米 14 热点主机，或同一热点下的平板）
   ├─ 解码 0x320 车速 / 0x280 转速 / 0x531 转向灯 → 仪表盘
   └─ 设置页点「开始全量记录」→ 同样的帧原样写 .vcan
```

**热点**：SSID `Xiaomi 14` · 密码 `njhsgdbd`（写在固件里）。
ESP32-S3 只支持 **2.4 GHz** —— 小米热点设置里频段要选 2.4 GHz / “最大兼容性”。
手机开热点用的是自己的移动数据，所以手机照样能上网。

实测板子拿到的地址：`10.175.8.133`（热点网段，手机网关）。板子连上热点后每秒广播，
App 听 UDP 广播发现它的 IP；连过一次会记住（`record_board` shared_prefs），下次直接连。
板子每 5 s 重试 `WiFi.begin`，串口 115200 可以看 `[WiFi] STA connecting / STA connected`。

## 帧流协议（Dashboard 和记录共用）

1. App 听 UDP 33333 拿到 `ip:port` → TCP 连 3333。
2. 立刻发 4 字节小端 `sinceSeq`：0 = 从下一帧开始；其它 = 让板子把 ring 里
   `sinceSeq+1` 之后的补发一遍（断线重连填 gap）。
3. 板子回批量包：8 字节头 `'V','C',1,1,count(u16 LE),0,0` + count × 24 字节记录：
   `u32 seq | u32 time_ms | u32 id | u8 len | u8 flags | u8 data[8] | pad[2]`
   （flags: bit0 扩展帧, bit1 RTR；小端）。count=0 是每秒一次的心跳。
4. App 对每一帧：解码仪表（见下）；如果「全量记录」开着，原样写文件。
5. PSRAM ring 200,000 帧（≈835 帧/秒时约 4 分钟）用于 `sinceSeq` 补发；超出会跳号，设置页有“丢帧”计数。

## 仪表解码（在 App 的 WifiCanLink 里）

| 量 | 报文 | 位 | 换算 |
|---|---|---|---|
| 车速 | 0x320 Kombi_1 | `Geschwindigkeit__Kombi_1_` bit 25, 15 位 Intel | ×0.01 → km/h |
| 转速 | 0x280 Motor_1 | `Motordrehzahl` bit 16, 16 位 Intel | ×0.25 → rpm |
| 左转向 | 0x531 Blink_Status | byte1 bit0 | 亮≈400ms / 灭≈400ms |
| 右转向 | 0x531 Blink_Status | byte1 bit1 | 同上 |

- 有效（valid）：0x320 和 0x280 最近 2 s 内都出现过。
- 转向灯在 App 侧 `TurnSignalLatch` 锁存 1.5 s（信号本身是 0/1 闪，不能直接当常亮）。
- 旧的 `0x390 Gate_Komf_1` / `0x320` bit44/45 在这台车全是 0，**不用**。
- 双闪（hazard）还没找到可信信号。

## 全量记录（App 设置页）

入口：仪表盘右上角 **⚙**，或点左上角状态角标（“实时 / 搜索板子…”）。

设置页里的 **「开始全量记录」/「停止全量记录」**：
- 记录跑在 **前台服务**（connectedDevice）+ 常驻通知；**息屏 / HOME / 切后台继续录**，只有点「停止」或强杀 App 才停。
- 记录文件在手机 App 私有目录：
  ```
  /sdcard/Android/data/com.example.dashboardprobe/files/recordings/
      rec-YYYYMMDD-HHMMSS.vcan        24 字节一帧（同上记录格式）
      rec-...vcan.json                元数据（开始时间、手机型号）
  ```
- 实测 835 帧/秒 → 20 KB/s → **约 72 MB/小时**。
- 导出 + 转 CSV：
  ```powershell
  adb pull /sdcard/Android/data/com.example.dashboardprobe/files/recordings/ .
  python tools/vcan_to_csv.py rec-xxxx.vcan -o rec-xxxx.csv
  ```
  CSV 列：`seq,time_ms,id,ext,rtr,len,data,note`（和之前 `/capture.csv` 一样）。

## 验证记录（2027-01-02，小米 14 / Android 17 / USB + 板子 COM7）

- 固件编译成功；烧录（COM7，erase-all 0x0，115200 波特，Hash verified）。
- 启动日志：PSRAM ring 200000；CAN A init OK（mode=3, 40MHz, 500k, LISTEN ONLY）；
  `[WiFi] STA connected | ip=10.175.8.133`。无 BLE。
- App：编译成功；单测 25 条全过。
- 装到小米 14：启动即自动连上板子 TCP（`/proc/net/tcp` 见 10.175.8.133:3333）。
- 假板子（adb reverse 127.0.0.1:3333，喂 2027-01-02 抓包的真实帧并改车速/转速）：
  - 日志 `dashboard valid=true speedRaw=6000 rpmRaw=11600` → 60.00 km/h / 2900 rpm（0x320/0x280 解码对）。
  - 设置页点「开始全量记录」→ 写 `.vcan` 10155 帧、243720 字节、seq 11740→21894 连续；文件长度 24 的整数倍。
  - 停止/清理后重启 App → 自动重新发现真板子 10.175.8.133 并连上。
- 前次验证（同一天）：前台服务在按 HOME 后仍 `isForeground=true types=connectedDevice`。

## 还没做 / 待验证

- **真车实车验证**：桌面没有 CAN 流量，故实车车速/转向灯是否显示还待上车确认。
- 手机热点必须 **2.4GHz**。板子连不上时串口会反复 `STA connecting to 'Xiaomi 14'`。
- 新固件不再提供旧的 WiFi AP 网页 + `/capture.csv`（保留在旧 sniffer 固件里）。
- 双闪等 P1 状态：`record/ExtraSignals.kt` 已解码 7 个状态放进 `RecorderState.extra`，**未接 UI**。

## 历史备注（已过时，保留记录）

- 第一版 vw_golf_dash 曾带 BLE 8 字节@20Hz 仪表包（0x531 转向灯）。后来按用户要求
  （2027-01-02）“BLE 不用了，app 统一用手机 WiFi 热点和板子连接” → 全部删除 BLE，
  固件从 1.37 MB 降到 0.78 MB。BLE 的 `t2can-fd/src/dash_ble.h` / App 的 `ble/` 文件已不再使用。
- 曾遇到 WiFi.setSleep(false) + BLE → `coex_core_enable` abort（esp-idf #9595）；删 BLE 后
  `WiFi.setSleep(false)` 可以正常用（现在固件里就开着）。
