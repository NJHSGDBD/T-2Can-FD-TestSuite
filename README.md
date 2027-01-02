# T-2Can-FD Test Suite

针对 **LILYGO T-2Can-FD V1.0**（ESP32-S3-WROOM-1U，16 MB Flash + 8 MB OPI PSRAM）的测试固件整理仓库，并包含面向 **2011 VW Cross Golf（PQ35）** 的 CAN1 被动监听/可选 OBD-II 诊断探测固件。

基于官方仓库 [Xinyuan-LilyGO/T-2Can](https://github.com/Xinyuan-LilyGO/T-2Can) 的提交
`b0ded818efa67fb55cdfb7ff12df5d52d895ebce`（2026-11-27）修改。上游代码采用 MIT 许可证，见 [LICENSE](LICENSE)。

## 内容与结论速览

| 内容 | 说明 |
|---|---|
| [FDfix 网页测试固件](firmware/T-2Can-Fd_V1.0_original_test_http_FDfix_202612231100_merged_0x0.bin) | 修复官方 `original_test_http` 的 CAN A 误判和 40 MHz 时钟问题，带网页控制中心 |
| [纯软件回环自检固件](firmware/T-2Can-Fd_fd_selftest_20261223_merged_0x0.bin) | 不需要外接 CAN 节点，执行 CAN A 内部 FD 回环和 CAN B TWAI `NO_ACK` 自发自收 |
| [VW PQ35 被动监听固件](firmware/T-2Can-Fd_vw_pq35_sniffer_20261223_merged_0x0.bin) | CAN1（MCP2518FD）以 `LISTEN_ONLY`、经典 CAN 500 kbps 接收；手机网页显示报文 |
| [VW PQ35 OBD 诊断探测固件（信道13）](firmware/T-2Can-Fd_vw_pq35_obd_probe_ch13_20261223_merged_0x0.bin) | 被动监听 + **手动启用**的 OBD-II Mode 01 只读探测；热点改到干净的信道 13，默认 `LISTEN_ONLY` |
| [舒适 CAN 全量抓帧固件](firmware/T-2Can-Fd_vw_comfort_capture_20261229_merged_0x0.bin) | CAN1/A 100 kbps `LISTEN_ONLY`；PSRAM 带时间戳全量环形抓帧 + 开始/停止/标记；手机网页下载 CSV（先抓后解） |
| [VW PQ35 被动监听固件（PSRAM 抓帧+标记版）](firmware/T-2Can-Fd_vw_pq35_sniffer_marks_20270102_merged_0x0.bin) | CAN1/A 500 kbps `LISTEN_ONLY`；PSRAM 200000 帧全量抓帧 + 16 个预设标记按钮 + 网页下载 `/capture.csv` |
| [本车 DBC（2011 Cross Golf PQ35）](dbc/vw_cross_golf_pq35_2011.dbc) | opendbc `vw_pq.dbc` + 新增 `0x531 Blink_Status`（bit8 左转向 / bit9 右转向 / bit12 闪亮相位） |
| [动力 CAN 抓包分析 2027-01-02](docs/POWERTRAIN_CAPTURE_20270102.md) | 66,706 帧 / 67 个 ID / 80 s；0x531 转向灯位定义、时序与全量 ID 统计表 |
| [抓包自然语言版时间线](docs/POWERTRAIN_CAPTURE_20270102_STORY.md) | 把 80 秒抓包写成时间线：钥匙 ON → 左/右转向灯 → 踩刹车 → 起动 → 怠速 |
| [仪表盘+全量抓包固件 vw_golf_dash](firmware/T-2Can-Fd_vw_golf_dash_20270102_merged_0x0.bin) | CAN A 500k 监听；**WiFi only**（BLE 已去掉）：热点 STA + UDP 发现 + TCP 全量帧流，仪表与记录共用（转向灯 0x531）；PSRAM ring |
| [仪表盘+全量抓包源码](examples/vw_golf_dash/vw_golf_dash.ino) | 固件源码；`pio_vw_dash.ini` 构建 |
| [全量记录链路说明](docs/DASH_CAPTURE.md) | vw_golf_dash 协议、App 设置页记录、文件格式、导出与验证 |
| [vcan→CSV 工具](tools/vcan_to_csv.py) | 把 App 录的 .vcan 转成和 /capture.csv 同列的 CSV |
| [Android 仪表盘 App 源码](android-app/DashboardProbe) | Compose 仪表盘 + WiFi-only 全量记录 App（设置页 / 前台服务 / 显示设置 / 挡位显示）；31 条单测 |
| [Android App 说明](android-app/RECORDING.md) | WiFi 链路、记录文件、显示设置、挡位来源与验证记录 |
| [舒适 CAN 抓帧源码](examples/vw_comfort_capture/vw_comfort_capture.ino) | 抓帧固件源码；`pio_comfort_capture.ini` 构建 |
| [官方原版（回滚用）](firmware/T-2Can-Fd_V1.0_original_test_http_202611271500.bin) | 未修改的上游 FD 网页测试固件，从 `0x0` 烧录 |
| [原始 C++ 测试程序](examples/fd_selftest/fd_selftest.ino) | `fd_selftest` 是上面自检固件的源码 |
| [CAN B 分速率排查程序](examples/fd_selftest_b/fd_selftest_b.ino) | 只测 CAN B，依次测试 25 / 125 / 250 / 500 kbps |
| [CAN B 速率阈值扫描固件](firmware/T-2Can-Fd_fd_selftest_sweep_20261223_merged_0x0.bin) | 10k–500k 加密扫描 + 降序复扫 + 500k 时序变体，定位无端接失效阈值 50k–62.5k |
| [CAN B 台架健康检查固件](firmware/T-2Can-Fd_fd_bench_health_20261223_merged_0x0.bin) | 无端接单板自检：DC 环回 + 25k/50k 各 100 帧 + 500k 对照，输出 HEALTHY/FAULT 判定 |
| [CAN B 阈值扫描源码](examples/fd_selftest_sweep/fd_selftest_sweep.ino) | 阈值扫描固件源码 |
| [CAN B 健康检查源码](examples/fd_bench_health/fd_bench_health.ino) | 健康检查固件源码 |
| [CAN B 台架验证方案](docs/CANB_BENCH_VERIFICATION.md) | 无端接验证方法、HEALTHY 实测、结论与复现步骤 |
| [VW 被动监听源码](examples/vw_golf_sniffer/vw_golf_sniffer.ino) | CAN1 `LISTEN_ONLY` + Wi‑Fi 手机网页 + 最近 300 帧 |
| [VW OBD 探测源码](examples/vw_golf_obd_probe/vw_golf_obd_probe.ino) | 默认只监听；网页点击按钮后才临时进入 Normal |
| [VW 使用说明与接线注意](docs/VW_PQ35.md) | Cross Golf 500 kbps 动力 CAN、OBD 网关限制与安全说明 |
| [详细实测结果](docs/TEST_RESULTS.md) | 本板日志、截图确认内容与未解决项 |

**本板结论：**

- **CAN A（MCP2518FD）控制器链路正常**：40 MHz 时钟配置生效，64 字节 CAN FD 帧在 500 kbps 仲裁 / 2 Mbps 数据段下内部回环多轮 `PASS`。
- **CAN B（ESP32-S3 TWAI）硬件健康，高速失败根因是缺 120Ω 端接**：TX/RX 引脚直流环路 `200/200` 通过。本板已去除板载 120Ω 端接（RZ1）且单板悬空自检，无端接总线隐性恢复过慢（~12–20µs），故 ≤50 kbps 全过、62.5 kbps 临界、≥80 kbps 失败。`fd_bench_health` 在 25k/50k 各 100 帧零错误，判定 `HEALTHY`。**非器件损坏**；台架无端接可用速率 ≤50k，要测 500k 须给总线端接（端子 P1 的 2–3 脚插 120Ω）。详见 [CAN B 台架验证方案](docs/CANB_BENCH_VERIFICATION.md)。
- CAN A 的内部回环不经过收发器和外部引脚，所以它只能证明控制器、SPI 和 FIFO，不能证明 CAN A 的物理层。
- **VW 监听/OBD 探测固件已做台架验证**：上电默认 `LISTEN_ONLY`（`mode=3`）；网页加载正常；手动点击后切到 `NORMAL`（`mode=0`）并显示橙色“主动诊断中”，无总线应答时 9 次请求全部超时，随后**自动回到 `LISTEN_ONLY`**。目前尚未接车，因此 CAN1 的实车收帧/OBD 响应还未实测；CAN B 有异常，VW 固件完全不使用 CAN B。

## 1. FDfix 网页控制中心固件

文件：
[T-2Can-Fd_V1.0_original_test_http_FDfix_202612231100_merged_0x0.bin](firmware/T-2Can-Fd_V1.0_original_test_http_FDfix_202612231100_merged_0x0.bin)

相对上游 `examples/original_test_http/original_test_http.ino` 的修改（见
[patches/original_test_http_fd_fix.patch](patches/original_test_http_fd_fix.patch)）：

1. CAN A 显式使用板上的 **40 MHz** 晶振：`Can_A.begin(CAN20_500KBPS, MCP2518FD_40MHz)`。
   上游没有传第二个参数，`Longan_CANFD` 默认按 20 MHz 计算，会让实际比特率变成目标值的两倍。
2. 不再用 `DEVID != 0` 判断 MCP2518FD 是否存在。真实 MCP251xFD 的 `DEVID` 读出就是 0，原判断会导致
   `Init Failed` 并跳过 CAN A 的收发。现在检查 `CiCON`、`CiNBTCFG` 等可写寄存器和 `OPMOD`。
3. 软件名/时间戳改为 `Original_Test_Http_FDfix` / `202612231100`，日志增加了 `clock=40MHz` 和 `DEVID [info]`，方便确认确实运行了修正版。

本板实测页面标题为 **T-2Can-Fd Control Center**，副标题为 `Original_Test_Http_FDfix V1.0 | CAN V2.0B 500kbps`，CAN A 显示绿色 **Auto**，初始化日志：

```text
[CAN A][MCP2518FD] Init OK (CiCON=0x06D00760, DEVID=0x00000000 [info], OPMOD=6, protocol=CAN V2.0B, speed=500kbps, clock=40MHz)
```

### 使用

- 热点：`T-2Can_<MAC>`（由板子 MAC 生成），密码 `12345678`
- 页面：<http://192.168.4.1/>
- 页面右上/下方的 `Auto / Send / Receive / Stop` 可分别控制两路。

### 注意

- 这版网页固件把 CAN A 和 CAN B 都配置成 **经典 CAN 2.0B / 500 kbps**；它不能测试 CAN FD 数据段（CAN B 硬件本身也只支持经典 CAN）。
- 页面上的 `TX` 只统计发送函数调用次数。`Longan_CANFD::sendMsgBuf()` 总是返回 `CAN_OK`，无对端 ACK 时也会增加；不能只看 `TX` 判定物理发送成功。真实收发需要第二个 `500 kbps` 经典 CAN 节点或 CAN 分析仪，并按 CAN 规范端接。
- `STA: Connecting`、`Time: syncing` 是固件在尝试连接写死的测试 Wi-Fi/NTP，没有外部网络时属正常。

## 2. 纯软件回环自检固件

文件：
[T-2Can-Fd_fd_selftest_20261223_merged_0x0.bin](firmware/T-2Can-Fd_fd_selftest_20261223_merged_0x0.bin)

**无需外接节点、无需跳线、无需终端电阻。** 固件打开 USB CDC：直接通过板载 USB-C 的串口（COM 口）查看，115200 8N1；不启用 Wi‑Fi。

自检内容：

1. **CAN A — MCP2518FD 内部回环**
   - `CAN_INTERNAL_LOOPBACK_MODE`
   - 40 MHz 晶振，`500 kbps` 仲裁 / `2 Mbps` 数据段
   - 发一帧标准 ID `0x123`、**64 字节 CAN FD**，轮询接收并逐字节比较内容
   - 只验证 SPI + 控制器 + FD 帧/FIFO 路径，不驱动 CAN A 引脚和收发器
2. **CAN B — 收发器引脚环回**
   - 把 `CAN_TX`(GPIO7) 拉高/拉低各 200 次，读回 `CAN_TX` 和 `CAN_RX`(GPIO6)
   - 用于检查 TWAI 控制器到收发器的 TX/RX 通路
3. **CAN B — 官方 `TWAI_MODE_NO_ACK` + 自收（self reception）**
   - 标准 ID `0x123`，8 字节，500 kbps，`message.self = 1`
   - 每 2 秒一轮，发送后等待自收并比较数据

本板实测：

```text
[CAN A] init OK | rc=0 mode=2 expected=2 clock=40MHz arb=500k data=2M
[CAN A] round=1 internal FD loopback PASS | tx_rc=0 rx=1 id=0x123 len=64 data_match=1
[CAN B] transceiver pin loopback PASS | TX high=200/200 low=200/200 | RX high=200/200 low=200/200
[CAN B] round=1 TWAI NO_ACK+selfRx FAIL | ... txerrcnt=0 rxerrcnt=135 buserr=6003
```

CAN B 的独立分速率结果（`fd_selftest_b.ino`，完全不初始化 CAN A）：

| 速率 | 入队/被拒 | 收到 | 结果 | 错误计数 |
|---|---:|---:|---|---|
| 25 kbps | 10 / 0 | 10 | **PASS** | txerrcnt=0, rxerrcnt=0, buserr=0 |
| 125 kbps | 6 / 4 | 0 | FAIL | txerrcnt=0, rxerrcnt=135, buserr 增长 |
| 250 kbps | 6 / 4 | 0 | FAIL | txerrcnt=0, rxerrcnt=135, buserr 增长 |
| 500 kbps | 6 / 4 | 0 | FAIL | txerrcnt=0, rxerrcnt=135, buserr 增长 |

**根因已定位（见 `docs/TEST_RESULTS.md` 第 7 节与 [CAN B 台架验证方案](docs/CANB_BENCH_VERIFICATION.md)）：本板去除了板载 120Ω 端接，单板悬空自检无端接导致高速失败；`fd_bench_health` 证明硬件 `HEALTHY`，非器件损坏，无需 RMA。** 上述结果仅为当前这块板在"缺端接 + 单板悬空"条件下的实测，不代表所有 T-2Can-FD 板子。

## 3. VW Cross Golf（PQ35）被动监听固件

文件：
[T-2Can-Fd_vw_pq35_sniffer_20261223_merged_0x0.bin](firmware/T-2Can-Fd_vw_pq35_sniffer_20261223_merged_0x0.bin)，
源码：[examples/vw_golf_sniffer/vw_golf_sniffer.ino](examples/vw_golf_sniffer/vw_golf_sniffer.ino)。

- **只用 CAN1 / CAN A（MCP2518FD）**：Classic CAN 2.0B、500 kbps、40 MHz 晶振。
- 控制器工作在 `CAN_LISTEN_ONLY_MODE`（回读 `mode=3`）；不会发 ACK、不会主动发帧、不会发错误帧。CAN2 不初始化。
- 接受所有标准 11 位/扩展 29 位经典 CAN 帧，不做 ID 过滤；页面显示最近 300 帧的 `ID / DLC / DATA`，带时间戳，并支持暂停刷新、清空、保存当前列表 CSV。
- **2027-01-02 版**（`T-2Can-Fd_vw_pq35_sniffer_marks_20270102_merged_0x0.bin`）：新增 PSRAM 200000 帧全量抓帧（`开始抓帧` / `停止抓帧`）、16 个预设标记按钮（`左转向` … `松手刹`）、`/capture.csv` 全量导出（帧+标记按时间合并）；实时预览仍为最近 300 帧；`/api/status` 增加 capturing/capTotal/capCount/capCapacity/capOverwritten/markers 等字段，`/api/clear` 同时清空抓帧缓冲与标记。用这一版抓到了转向灯信号 `0x531`（见下）。
- 热点：`T2CAN-<MAC后4位>`（本板 `T2CAN-580C`），密码 `12345678`，页面：<http://192.168.4.1/>。USB 串口 115200 也有启动日志。
- 接车目标：2011 Cross Golf 是 PQ35 平台，动力 CAN 通常为 **500 kbps 经典 CAN**。OBD 的 6/14 脚先到网关，可能看不到完整动力 CAN 广播；若一直 0 帧，需要考虑在 J533 网关连接器/动力 CAN 分支处取线。接前确认板载 120Ω 终端是否要断开（车辆总线本身已有两端终端）。

详细的主机/车辆侧说明、读数方法和安全注意见 [docs/VW_PQ35.md](docs/VW_PQ35.md)。

## 4. VW Cross Golf OBD-II 诊断探测固件

文件：
[T-2Can-Fd_vw_pq35_obd_probe_ch13_20261223_merged_0x0.bin](firmware/T-2Can-Fd_vw_pq35_obd_probe_ch13_20261223_merged_0x0.bin)，
源码：[examples/vw_golf_obd_probe/vw_golf_obd_probe.ino](examples/vw_golf_obd_probe/vw_golf_obd_probe.ino)。

> **Wi‑Fi 信道说明**：热点 `AP_CHANNEL` 由 1 改为 **13**。实测办公环境 2.4 GHz 信道 1 被多个强网络占满（占用率 ~57%），手机/电脑反复连不上；信道 13 干净，改后连接成功率明显改善。原信道 1 版镜像 `T-2Can-Fd_vw_pq35_obd_probe_20261223_merged_0x0.bin` 仍保留在 `firmware/` 供回滚。首次连接获取 IP 可能偏慢（ESP32 软 AP 常见现象），拿到 IP 后即稳定，重连通常更快；多台设备建议全部 DHCP 自动获取（最多 3 台）。

它在被动监听固件的基础上增加一个**显式选择启用**的诊断探测：

1. 上电默认仍是 `LISTEN_ONLY`，不会自动发送任何帧。
2. 手机网页点击 **“开始 OBD 诊断探测”** 后，才把 CAN1 临时切到 `NORMAL`；同时页面顶部显示醒目的橙色横幅 **“主动诊断中 · 正在发送 OBD 只读请求”**。
3. 仅发送标准 OBD-II **Mode 01（当前数据）只读请求**，不写数据、不清故障码、不做编码/安全访问：
   - 先向功能地址 `0x7DF` 发 `02 01 00 00 00 00 00 00`（PID 00，支持位图），监听 `0x7E8`–`0x7EF`；
   - 无响应时依次试 `0x7E0`–`0x7E7`（每次等 320 ms）；
   - 有 ECU 响应后，针对响应方轮询 PID 0C（转速）、0D（车速）、05（冷却液）、11（节气门），并解析显示。
4. 自动停止：30 秒、120 次请求，或初次寻址全部无响应（约 3 秒）后，重置控制器并**自动恢复 `LISTEN_ONLY`**。每次重启也都从 `LISTEN_ONLY` 开始。
5. 当前版本只处理 **ISO-TP 单帧**响应（以上 Mode 01 PID 的响应都是单帧）；若收到多帧首帧，只显示提示、不发送流控帧。

本板台架（未接 CAN 总线、无 ECU）实测：

- 初始：`mode=3, diagActive=false`
- 点击后：`mode=0, diagActive=true`，橙色横幅显示；观察到 `0x7E0#02 01 00 00 00 00 00 00` 发出
- 约 6 秒后：`mode=3, diagActive=false`，`diagRequests=9, diagResponses=0, diagTimeouts=9, diagNrc=0`，自动回只监听
- **还没有在车上收到过真实 OBD 响应**，所以 OBD 正响应解析和实车兼容性尚未验证

诊断轮询是有源操作（会发请求且会 ACK），只能在**停车、拉手刹**时使用；不要把它接到未知网络。固件不含任何车辆控制代码。

## 5. 本车 DBC 与动力 CAN 抓包（2027-01-02）

文件：
- [dbc/vw_cross_golf_pq35_2011.dbc](dbc/vw_cross_golf_pq35_2011.dbc)
- [dbc/README.md](dbc/README.md)
- [docs/POWERTRAIN_CAPTURE_20270102.md](docs/POWERTRAIN_CAPTURE_20270102.md)
- [captures/20270102_powertrain_capture.csv](captures/20270102_powertrain_capture.csv)
- [tools/powertrain_capture_stats.py](tools/powertrain_capture_stats.py)

在 opendbc `vw_pq.dbc`（86 条消息）的基础上：

- 新增 `BO_ 1329 Blink_Status: 4 XXX`：`Turn_Signal_Left` bit8 / `Turn_Signal_Right` bit9 /
  `Blink_Phase` bit12 / `Turn_Signal_Left_Alt` bit16 / `Turn_Signal_Right_Alt` bit17，并加 `CM_` / `VAL_`。
  实测 0x531 = 4 字节、50 ms 周期；转向灯 ≈400 ms 亮 / ≈400 ms 灭（周期 ≈800 ms）。
  基础 DBC 里 0x320 `Kombi_1` 的 `Blinker_links_4_1` / `Blinker_rechts_4_1` 这台车全程为 0
  （已加 `CM_` 注释提醒改用 0x531）。App 侧需锁存约 1 s 才能得到稳定箭头。
- 抓包 66,706 帧 / 67 个 ID / ≈80 s：18 个 ID 在基础 DBC 中有定义，49 个尚未识别（统计表见文档）。
  车辆停在原地（点火 ON、t≈101 s 起动、车速 0）；只做了转向灯等静态动作。
- 复现：`python tools/powertrain_capture_stats.py captures/20270102_powertrain_capture.csv`。

## 目录

```text
├─ boards/                                  PlatformIO 板级定义
├─ docs/TEST_RESULTS.md                     实测记录（含 CAN B 根因定位）
├─ docs/CANB_BENCH_VERIFICATION.md          CAN B 无端接台架验证方案
├─ docs/POWERTRAIN_CAPTURE_20270102.md     动力 CAN 抓包分析（0x531 转向灯）
├─ docs/logs/                               原始串口日志（.txt）
├─ examples/
│  ├─ original_test_http/                   已修复的 FD 网页控制中心
│  ├─ fd_selftest/                          纯软件回环自检
│  ├─ fd_selftest_b/                        CAN B 单路分速率排查
│  ├─ fd_selftest_sweep/                    CAN B 速率阈值扫描
│  ├─ fd_bench_health/                      CAN B 台架健康检查
│  ├─ vw_golf_sniffer/                      VW PQ35 被动监听 + 手机网页
│  └─ vw_golf_obd_probe/                    被动监听 + 手动启用 OBD 诊断探测
├─ dbc/                                     本车 DBC（vw_cross_golf_pq35_2011.dbc）
├─ captures/                                2027-01-02 动力 CAN 抓包 CSV
├─ tools/                                   抓包分析脚本
├─ firmware/                                可直接烧录的合并镜像（地址 0x0）
├─ libraries/                               构建所需的上游库
├─ patches/original_test_http_fd_fix.patch  网页测试固件修复补丁
├─ platformio.ini                           原项目配置（默认环境 original_test_http）
├─ pio_selftest.ini                         自检固件构建配置
├─ pio_selftest_b.ini                       CAN B 排查固件构建配置
├─ pio_selftest_sweep.ini                   CAN B 阈值扫描构建配置
├─ pio_bench_health.ini                     CAN B 健康检查构建配置
├─ pio_vw_sniffer.ini                       VW 被动监听固件构建配置
├─ pio_vw_obd_probe.ini                     VW OBD 探测固件构建配置
└─ SHA256SUMS.txt                           固件校验和
```

## 重新编译

需要 Python 3.10+、PlatformIO Core；依赖和框架版本由配置固定（`espressif32 @6.5.0`、Arduino-ESP32 `2.0.14`）。

```powershell
python -m pip install platformio
pio run -e original_test_http
pio run -c pio_selftest.ini -e fd_selftest
pio run -c pio_selftest_b.ini -e fd_selftest_b
pio run -c pio_selftest_sweep.ini -e fd_selftest_sweep
pio run -c pio_bench_health.ini -e fd_bench_health
pio run -c pio_vw_sniffer.ini -e vw_golf_sniffer
pio run -c pio_vw_obd_probe.ini -e vw_golf_obd_probe
```

输出分别在 `.pio/build/<env>/firmware.bin`。Windows 下如果工程路径很长，编译工具链可能报 `CreateProcess: No such file or directory`，把仓库放到较短的路径（如 `C:\t2can`）即可。

三个配置中的 `ARDUINO_USB_CDC_ON_BOOT` 不同：

- `original_test_http`：`0`，日志进入网页控制中心和外部 UART；
- `fd_selftest`、`fd_selftest_b`、`fd_selftest_sweep`、`fd_bench_health`、`vw_golf_sniffer`、`vw_golf_obd_probe`：`1`，日志走 USB CDC，直接用串口工具看。

`pin_config.h` 已选择 `T_2Can_Fd`。如果改成旧版 `T_2Can`，本仓库的自检程序不适用。

## 烧录与恢复

所有 `*_merged_0x0.bin` 都是合并镜像：上游 FD 网页固件的 bootloader、分区表、boot_app0 前缀，加上本仓库编译出的 app，写入地址 **0x0**。

```powershell
python -m esptool --chip esp32s3 --port COM3 --baud 921600 write-flash 0x0 firmware/<文件名>.bin
```

`COM3` 按实际端口替换。若还保留着最初的整片备份，可随时用 `write-flash 0x0 backup.bin` 还原整个 16 MB Flash。

测试用板在首次修改前已做整片 Flash 备份；本仓库也保留了官方网页测试原版作为软件回滚固件。

从别的固件（特别是第三方整片镜像）切换到本仓库的 VW 固件时，建议先擦除（`write-flash --erase-all 0x0 ...`）；本仓库的 VW 固件镜像前缀带空白 NVS。VW 固件源码没有把第三方 Tesla 固件代码或镜像收进本仓库。

## 上游出处与许可

- 产品文档：<https://wiki.lilygo.cc/zh/products/industrial-series/t-2can-fd/>
- 上游仓库：<https://github.com/Xinyuan-LilyGO/T-2Can>
- 基线提交：`b0ded818efa67fb55cdfb7ff12df5d52d895ebce`
- Longan_CANFD、arduino-mcp2515 等随上游 `libraries/` 一起保留，各自许可证见其目录。
- 根目录 [LICENSE](LICENSE) 为上游 MIT 许可证（Copyright (c) 2025 LILYGO team）。本仓库的修改与附加测试代码也按 MIT 提供。
