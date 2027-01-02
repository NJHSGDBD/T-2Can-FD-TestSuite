# 仪表盘 + 全量 CAN 记录：`vw_golf_dash`（2027-01-02）

## 文件

| 文件 | 内容 |
|---|---|
| `examples/vw_golf_dash/vw_golf_dash.ino` | 新固件：CAN A 500k 监听 + BLE 20Hz 仪表包 + WiFi STA 热点 + TCP 全量帧流 + PSRAM ring |
| `pio_vw_dash.ini` | 构建配置（`python pio_run.py run -c pio_vw_dash.ini`，或 `pio run -c pio_vw_dash.ini`）|
| `firmware/T-2Can-Fd_vw_golf_dash_20270102_merged_0x0.bin` | 合并镜像（0x0），已编译，**尚未实车验证 / 尚未烧录** |
| `tools/vcan_to_csv.py` | 把 App 录的 `.vcan` 转成和 `/capture.csv` 同列的 CSV |
| `android-app/DashboardProbe/.../record/` | App 的记录链路（UDP 发现 / TCP 帧流 / 文件写入 / 前台服务）|
| `android-app/DashboardProbe/.../ui/SettingsScreen.kt` | 设置页（开始/停止全量记录）|

固件 SHA256：`3328065e83430a0f2b048008401c3874b5adfd50cf79846f307e06022565d2b4`

## 链路

```
车 CAN A 500 kbps（MCP2518FD，LISTEN_ONLY，不发 ACK / 不发帧）
   │
   ▼
T-2Can-FD（vw_golf_dash）
   ├─ BLE  T2CAN-VW · ffe0 / ffe1 · 8 字节 @20 Hz → 仪表盘（速度 / 转速 / 转向灯）
   └─ WiFi STA → 手机热点“Xiaomi 14”
         ├─ UDP 33333：每秒广播 `T2CAN-VW;ip=<ip>;port=3333;fw=2`
         └─ TCP 3333：全量原始帧流（24 字节/帧）
```

**热点**：SSID `Xiaomi 14` · 密码 `njhsgdbd`（写在固件里）。
ESP32-S3 只支持 **2.4 GHz** —— 小米热点设置里频段要选 2.4 GHz/兼容（只开 5 GHz 连不上）。
手机开热点用的是自己的移动数据，所以手机照样能上网。

手机端 App 跑在同一台小米 14 上（adb 已装好本版 APK），也可以让平板连同一个热点。
板子连上热点后手机 App 听 UDP 广播发现它的 IP；连过一次会记住，下次直接连。

## 转向灯（0x531）

仪表盘的转向灯现在来自 `0x531 Blink_Status`：
- `data[1] & 0x01` = 左转 亮相位
- `data[1] & 0x02` = 右转 亮相位
（亮≈400 ms / 灭≈400 ms，周期 800 ms；App 侧 `TurnSignalLatch` 锁存 1.5 s）

旧的 `0x390 Gate_Komf_1` / `0x320` bit44/45 在这台车一直是 0，**已从解码里去掉**。
双闪（hazard）还没有找到可信信号，flags bit2 仍为 0。

## BLE 仪表包（兼容旧 App，不变）

`T2CAN-VW` / service `0000ffe0-...` / notify `0000ffe1-...`，20 Hz，8 字节小端：

| 字节 | 内容 |
|---|---|
| 0–1 | 车速 ×100（uint16）→ 0.01 km/h |
| 2–3 | 转速 ÷0.25（uint16）→ 0.25 rpm |
| 4 | bit0 左转、bit1 右转、bit2 双闪（暂 0）、bit3 数据有效（0x320+0x280 最近 2 s 都收到）| 
| 5 | 序号 | 
| 6–7 | 0 |

## 全量记录（App 设置页）

入口：仪表盘右上角 **⚙**，或点左上角状态角标（“实时/搜索中…”）。

设置页里的 **「开始全量记录」/「停止全量记录」**：
- 记录跑在 **前台服务**（类型 connectedDevice），带常驻通知；**息屏 / HOME / 切后台继续录**，只有点「停止」或强杀 App 才停。
- 开始后：先试上次记住的板子 IP（`record_board` prefs）→ 不行就在 UDP 33333 听板子广播（最多 4 s）→ TCP 连上 → 发 4 字节 `sinceSeq` → 收帧。
- 断线自动重连：`sinceSeq` = 最后一个 seq，板子把 ring 里 `seq+1` 之后的帧补发；ring 容量 200000 帧（835 帧/秒 ≈ 4 分钟），超过就只能是跳号（页面有“丢帧”计数）。
- 丢帧统计：seq 不连续的数量，显示在设置页「丢帧」。

**文件**（手机 App 私有目录）：
```
/sdcard/Android/data/com.example.dashboardprobe/files/recordings/
    rec-20270102-171248.vcan        <- 24 字节一帧的原始记录
    rec-20270102-171248.vcan.json   <- 元数据（开始时间等）
```
- 每帧 24 字节小端：`u32 seq, u32 time_ms, u32 id, u8 len, u8 flags, u8 data[8], pad[2]`
  （flags: bit0 扩展帧，bit1 RTR；id 是真实 ID，标准 11 位/扩展 29 位）
- 实测 835 帧/秒 → 20 KB/s → **约 72 MB/小时**。
- 导出：
  ```powershell
  adb pull /sdcard/Android/data/com.example.dashboardprobe/files/recordings/ .
  python tools/vcan_to_csv.py rec-xxxx.vcan -o rec-xxxx.csv
  ```
  CSV 列和之前 `/capture.csv` 一样：`seq,time_ms,id,ext,rtr,len,data,note`。

## 还没做 / 待验证

- 这块板子这台机器现在**没插在 COM 口上**（COM3–6 是蓝牙串口），所以 **vw_golf_dash 还没烧进板子、没在车上跑过**（镜像已经编好）。烧录：
  ```powershell
  python -m esptool --chip esp32s3 --port COMx --baud 921600 write_flash --erase-all 0x0 firmware/T-2Can-Fd_vw_golf_dash_20270102_merged_0x0.bin
  ```
  （地址 0x0，整片擦除；COMx 换成板子的口）
- 已做的验证：固件 PlatformIO 编译成功；App 单元测试 25 条全过（新增 StreamProtocol 8 条 + ExtraSignals 5 条）；
  在小米 14 上用 `adb reverse` 接 PC 假板子做了端到端：1000 帧写成 24000 字节 .vcan，seq 1…1000 连续，内容与原始 CSV 逐帧一致；
  开始/停止记录、HOME 后服务仍在（isForeground=true, types=connectedDevice）也验证过。
- **手机热点 2.4GHz** 这件事一定要确认；板子连不上热点时会一直每 5 s 重试（串口 115200 有 `[WiFi] STA connecting...` 日志）。
- 这个新固件**不再提供**原来那个 WiFi AP 网页 + `/capture.csv`（那属于旧 sniffer 固件）。

## P1 扩展状态（只接收，不显示）

`record/ExtraSignals.kt` 已能解码 7 个状态（放进 `RecorderState.extra`，**没有接 UI**）：
刹车踏板（0x1AC bit46）、刹车灯开关（0x1A0 bit11）、充电指示灯（0x470 bit7）、
冷却液温度（0x288 bit8×0.75−48）、油量（0x320 bit16）、车外温度（0x420 bit16×0.5−50）、
驾驶员门开（0x320 bit0）、机油压力位（0x320 bit2）。字段定义与单测见该文件和 `ExtraSignalsTest.kt`。


> 2027-01-02 修复：第一版固件在 WiFi.begin() 后 BLEDevice::init 时 `coex_core_enable` abort 重启循环（因为 `WiFi.setSleep(false)` 设了 WIFI_PS_NONE，见 esp-idf #9595）。已去掉 setSleep(false)，并把 BLE 初始化放到 WiFi.begin 之前，重新编译烧录后启动正常（BLE 广告+连接、CAN 初始化 OK；WiFi STA 仍等手机热点开启）。
