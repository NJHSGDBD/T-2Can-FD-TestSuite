# 全量 CAN 记录 + WiFi 仪表盘（App 侧说明）

2027-01-02 起 **BLE 全部不用**，App 统一走「手机热点 → 板子 WiFi」。对应固件
`examples/vw_golf_dash`（见仓库 `docs/DASH_CAPTURE.md`）。

## 数据源：WifiCanLink

`wifi/WifiCanLink.kt` 是唯一的链路对象（单例）：

- 只要「App 前台」或「正在记录」任一成立，就保持一条到板子的 TCP 连接（3333）。
  - 前台 → 仪表盘数据；
  - 记录 → 把同一路原始帧原样写 .vcan。
- 找板子：先试上次的 IP（shared_prefs `record_board`），失败就听 UDP 33333 的
  `T2CAN-VW;ip=…;port=3333;fw=3` 广播（每次最多 4 s）。
- 连上后发 4 字节 `sinceSeq`（上次最后收到的 seq；第一次 0）；板子回 `'V','C'` 批头 +
  24 字节记录。断线重连自动用 `sinceSeq` 补 ring 里还留着的帧。
- 解码（手机端）：0x320 bit25 车速 ×0.01；0x280 bit16 转速 ×0.25；0x531 byte1 bit0/1 左右转向。
  `WifiDashReading.valid` = 0x320+0x280 最近 2s 都出现过。转向灯迟滞仍在 `TurnSignalLatch`（1.5s）。
- 状态：`WifiLinkState.{IDLE,SCANNING,CONNECTING,CONNECTED,RETRYING}` → 界面
  「搜索板子… / 连接中 / 已连接·无数据 / 实时」。

## 设置页 / 记录

- 入口：仪表盘右上角 ⚙，或点左上角状态角标（“实时/搜索板子…”）。
- 「开始全量记录」→ `RecordingService` 前台服务（connectedDevice，常驻通知）→
  `WifiCanLink.setRecording(true)`；**息屏 / HOME / 切后台继续录**；「停止全量记录」才停。
- 记录文件：`files/recordings/rec-YYYYMMDD-HHMMSS.vcan`（24 字节/帧，seq u32, time_ms u32,
  id u32, len u8, flags u8, data[8], pad[2]）+ `.json` 元数据。
- 导出：`adb pull /sdcard/Android/data/com.example.dashboardprobe/files/recordings/`；
  `python tools/vcan_to_csv.py rec-xxxx.vcan -o rec-xxxx.csv`（T-2Can-FD-TestSuite 仓库）。
- 设置页显示：状态、板子 IP、时长、帧数、大小、丢帧、文件路径、最近错误。

## 相关源码

- `wifi/WifiCanLink.kt` — UDP 发现 + TCP 字节流 + 仪表解码 + 记录会话（单例，覆盖全部 WiFi 链路）
- `record/StreamProtocol.kt` — 协议常量/解析（纯 Kotlin；`StreamProtocolTest`）
- `record/ExtraSignals.kt` — P1 七个状态，**只解码不显示**（`RecorderState.extra`；`ExtraSignalsTest`）
- `record/RecordingService.kt` — 只剩前台服务 + 开关记录标志（socket 逻辑已移入 WifiCanLink）
- `record/Recorder.kt` — RecorderState / Recorder.start()/stop()
- `ui/DashboardViewModel.kt` — 每 50ms 采 WifiCanLink.reading → DashboardState（取整 + 转向迟滞）
- `ui/SettingsScreen.kt` — 设置页
- `ui/DashboardScreen.kt` — 角标文字改为 WiFi 版（搜索板子… / 连接中 / 已连接·无数据）

## 权限 / Manifest

2027-01-02 起去掉蓝牙权限（BLUETOOTH_SCAN/CONNECT、ACCESS_FINE_LOCATION、bluetooth_le feature）。
保留：INTERNET、ACCESS_WIFI_STATE、CHANGE_WIFI_MULTICAST_STATE、FOREGROUND_SERVICE、
FOREGROUND_SERVICE_CONNECTED_DEVICE、POST_NOTIFICATIONS；Service 类型 connectedDevice。
`MainActivity` 只在 Android 13+ 申请 POST_NOTIFICATIONS。

`ble/BleDashboardClient.kt` / `BleProtocol.kt`（及测试）还在仓库里但**不再被使用**，可删。

## 已验证（2027-01-02，小米 14 / 23127PN0CC / Android 17）

- 单测 25 条全过（原有 + StreamProtocol 8 + ExtraSignals 5）。
- 安装新版 → 启动即通过 WiFi 连上真板子（TCP 10.175.8.133:3333）。
- 假板子（adb reverse）喂真实帧并改车速/转速：日志
  `dashboard valid=true speedRaw=6000 rpmRaw=11600` → 60.00 km/h / 2900 rpm。
- 点「开始全量记录」：写 .vcan 10155 帧 / 243720 字节，seq 11740→21894 连续，长度=24×帧数。
- 重启 App 后自动重新发现真板子并连上。
- 未实车验证（桌面没 CAN 流量）。

## 显示设置（2027-01-02 改）

- **不再跟随手机自动旋转**：MainActivity 用 `requestedOrientation` 锁在设置里选的方向
  （`SCREEN_ORIENTATION_PORTRAIT` / `LANDSCAPE`）；prefs `dashboard_display` / `orientation`。
- **右下角 160dp 长按 1.5s 的隐形翻转热区已删掉**（震动反馈 / 提示条一并删掉）。
- 设置页最上面新增「显示」卡片：
  - 屏幕方向：**竖屏 / 横屏**（选中项 Accent 色）
  - 画面：**正常 / 上下翻转（HUD）**（翻转仍会用 HUD 配色并隐藏系统栏）
- 迁移：旧 prefs 只有 `mode=FLIPPED_VERTICAL` 时 → 首次读成 `orientation=LANDSCAPE`；
  其它情况（旧版跟随旋转）→ `orientation=PORTRAIT`。
- 改完即生效（不重建 Activity）；退出重进保持。

## 挡位显示（2027-01-02 晚）

仪表盘转速环底部原来的「RPM」字样已换成挡位（`D1` / `S2` / `P` / `R` / `N` / `M3`，没数据就 `--`）。
转速数字和指针还在，只替换那行 label。

- 默认信号源：**0x440 Getriebe_1**（DBC 有明确值表，值表见下）
  - `GE1_Zielgang` = byte1 低 4 位（DBC bit 8，4 bit）：
    0=P, 1..5=1..5 挡, 7=R, 8=6 挡, 9=7 挡, 10=8 挡；14/15=无效/故障；6 含义不明不猜
  - `GE1_Wahl_Pos` = byte1 高 4 位（DBC bit 12，4 bit）：
    8=P, 7=R, 6=N, 5=D, 12=S, 9=U, 10/11/14=M（tiptronic）
  - 拼出来：D+挡号→`D3`、S+挡号→`S2`；P/R/N 只显示字母；M+挡号→`M3`；
    没有挡号时退回 `D` / `S`；15=Failure → `null` → `--`
- 代码：`wifi/GearDisplay.kt`（纯 Kotlin，`GearDisplayTest` 6 条）
  → `WifiCanLink` 解 0x440 → `WifiDashReading.gear` → `DashboardState.gear`
  → `DashboardScreen` 传给 `Tachometer(gear=…)` → 替换 `measurer.measure("RPM")`
- **注意**：0x440 在 2027-01-02 那次静态抓包里没有出现，所以这是按 DBC 表选的默认候选，
  还没实车验证；如果实车 0x440 也不存在，挡位会一直是 `--`，需要再换源
  （0x540 的 Ganganzeige 之前解出来 15/6 交替、不像挡位，暂不用）。
- 验证：假板子喂 0x440（byte1 = wahl<<4 | gear）→ logcat 依次
  `gear=D1 D2 D3 S1 S2 S3 P N`，随后 `gear=null`。31 条单测全过。
