# 实测记录

测试日期：2026-12-23

## 硬件与工具

- 板卡：LILYGO T-2Can-FD V1.0（按官方 FD 版固件与 FD 版引脚配置测试）
- 主控：ESP32-S3 QFN56 rev v0.2，16 MB Flash，8 MB embedded PSRAM
- CAN A 控制器：MCP2518FD（SPI，板上 40 MHz 晶振）
- CAN B 控制器：ESP32-S3 内置 TWAI（经典 CAN），TX = GPIO7，RX = GPIO6
- 烧录：esptool 5.7.0；构建：PlatformIO Core 6.2.0、espressif32 6.5.0、Arduino-ESP32 2.0.14
- **没有任何外部 CAN 节点、CAN 分析仪或 CAN FD 对端**

## 1. 修复后的 FD 网页测试固件

固件：`T-2Can-Fd_V1.0_original_test_http_FDfix_202612231100_merged_0x0.bin`

烧录后：

- 网页标题：`T-2Can-Fd Control Center`
- 副标题：`Original_Test_Http_FDfix V1.0 | CAN V2.0B 500kbps`
- 页面 CAN A：绿色 `Auto`，不再显示 `Init Failed`

启动日志：

```text
Ciallo
[T-2Can-Fd_V1.0][Original_Test_Http_FDfix]_firmware_202612231100
[Startup] CAN A module: MCP2518FD, protocol: CAN V2.0B, speed: 500kbps
[Startup] CAN B module: ESP32-S3 TWAI, protocol: CAN V2.0B, speed: 500kbps
[WiFi] AP started | SSID: T-2Can_<MAC> | Password: 12345678 | URL: http://192.168.4.1/
[WiFi] Connecting STA to LilyGo-AABB...
[CAN A][MCP2518FD] Init OK (CiCON=0x06D00760, DEVID=0x00000000 [info], OPMOD=6, protocol=CAN V2.0B, speed=500kbps, clock=40MHz)
[CAN B][TWAI] Init OK (protocol=CAN V2.0B, speed=500kbps)
[CAN A] TX id=0xAA len=8
[CAN B] TX id=0xBB len=8
...
```

无对端时页面计数示例：CAN A `TX 25 / RX 0 / errors 0`，CAN B `TX 6 / RX 0 / bus error` 快速增长并出现 `TX queue failed`。

解释：

- CAN A 能完成配置并返回 `OPMOD=6`（`CAN_CLASSIC_MODE`）。`DEVID=0x00000000` 是真实 MCP251xFD 的正常读数，原固件把它当失败是错误的。
- CAN A 页面上的 `TX` 不能证明总线发送成功：Longan 库的 `mcp2518fd_sendMsg()` 返回值恒为 0，`errors` 也不会因无 ACK 增加。**真实物理层收发没有得到验证。**
- CAN B 在 `TWAI_MODE_NORMAL` 下无另一节点回 ACK 时，报错误和 `TX queue failed` 是预期行为；但因此不能仅凭网页判断 CAN B 的硬件好坏。
- 本网页固件只发经典 CAN 2.0B 帧（8 字节），`CAN_A_SPEED_DESC` 的 500 kbps 也不代表 CAN FD 数据段。它不是 CAN FD 帧测试。

## 2. 纯软件回环自检固件

固件：`T-2Can-Fd_fd_selftest_20261223_merged_0x0.bin`

串口：USB-C（USB CDC，115200 8N1）。固件不初始化 Wi‑Fi。

CAN A：`Can_A.begin(CAN_500K_2M, MCP2518FD_40MHz)`，模式 `CAN_INTERNAL_LOOPBACK_MODE`，发送标准 ID `0x123` 的 64 字节 CAN FD 帧并收到同样 ID/长度/内容。

```text
=== T-2Can-FD pure software loopback self-test ===
[CAN A] init OK | rc=0 mode=2 expected=2 clock=40MHz arb=500k data=2M
[CAN A] CiCON=0x02500760 CiNBTCFG=0x003E0F0F CiDBTCFG=0x000E0303 DEVID=0x00000000 (info only)
[CAN B] transceiver pin loopback PASS | TX high=200/200 low=200/200 | RX high=200/200 low=200/200
[CAN B] TWAI NO_ACK+self-reception init OK | install=0 start=0 bitrate=500k
[CAN A] round=1 internal FD loopback PASS | tx_rc=0 rx=1 id=0x123 len=64 data_match=1
[CAN B] round=1 TWAI NO_ACK+selfRx FAIL | txq=0 rx=0 id=0x0 len=0 data_match=0 self_flag=0 state=RUNNING txerrcnt=0 rxerrcnt=135 buserr=6003
[CAN A] round=2 internal FD loopback PASS | tx_rc=0 rx=1 id=0x123 len=64 data_match=1
[CAN B] round=2 TWAI NO_ACK+selfRx FAIL | ... rxerrcnt=135 buserr=46063
[CAN A] round=3 internal FD loopback PASS | tx_rc=0 rx=1 id=0x123 len=64 data_match=1
[CAN B] round=3 TWAI NO_ACK+selfRx FAIL | ... rxerrcnt=135 buserr=86123
```

- **CAN A 内部 FD 回环：PASS**（反复多轮），说明 SPI、控制器配置、FD 帧 FDF/64 字节载荷、发送 FIFO、接收 FIFO 通路正常。内部回环不驱动物理引脚，收发器未验证。
- **CAN B TX/RX 引脚直流环回：PASS**。把 CAN_TX 驱动低/高时，CAN_RX 均能跟随（低/高各 200/200）。
- **CAN B 官方式 `NO_ACK` 自发自收：500 kbps FAIL**。`twai_transmit()` 可入队，但收不到自收帧，RX 错误计数升到 135，bus/arbitration-lost 计数快速增加，状态保持 RUNNING。

## 3. CAN B 单路、多比特率排查

固件：`examples/fd_selftest_b/fd_selftest_b.ino`

此程序完全不初始化 CAN A，只做 TWAI 自检；依次安装驱动、在 25/125/250/500 kbps 各发送 10 次并等待自收，然后 `twai_stop()` + `twai_driver_uninstall()`。

```text
GPIO_TX_READBACK high=200/200 low=200/200
GPIO_RECESSIVE   rx_high=200/200
GPIO_DOMINANT    rx_low=200/200
--- TWAI NO_ACK + self reception sweep ---
[rate 25k] queued=10 rejected=0 rx_ok=10 rx_bad=0 rx_missed=0 | state=RUNNING txerrcnt=0 rxerrcnt=0 buserr=0 arblost=0
[rate 25k] stop=0 uninstall=0
[rate 125k] queued=6 rejected=4 rx_ok=0 rx_bad=0 rx_missed=10 | state=RUNNING txerrcnt=0 rxerrcnt=135 buserr=4814 arblost=4815
[rate 250k] queued=6 rejected=4 rx_ok=0 rx_bad=0 rx_missed=10 | state=RUNNING txerrcnt=0 rxerrcnt=135 buserr=11303 arblost=11303
[rate 500k] queued=6 rejected=4 rx_ok=0 rx_bad=0 rx_missed=10 | state=RUNNING txerrcnt=0 rxerrcnt=135 buserr=19998 arblost=19999
=== rate sweep complete ===
```

另外单独以 500 kbps 启动 `fd_selftest_b`（不做前面的 25k 测试）也复现了 500k 失败，排除多速率切换的干扰。

## 判断与未解决项

- 官方 `debug/examples/self_test/self_test.ino` 的 TWAI 自检思路就是 `TWAI_MODE_NO_ACK` + `self=1`；维护者在 issue #13 报告参考板 500 kbps 结果为 `tx=60 txerr=0 rx=60 ... txerrcnt=0 rxerrcnt=0 buserr=0 arblost=0`。本板在 25 kbps 能通过，125 kbps 以上失败，属于非正常结果。
- 这是**速率相关的 CAN B 硬件链路异常**的强证据，可能相关：CAN B 收发器、板载 120 Ω 终端、隔离供电或焊接/信号完整性。软件回环无法定位到具体器件。
- 建议下一步：断电测 CAN2 端子 `CANH-CANL` 是否约 120 Ω；把上述结果发 LILYGO 官方/卖家排查或 RMA。纯软件无法替代对端或示波器测试。
- CAN A 的内部回环通过**不能**证明 CAN A 外部收发器与总线端接正常；最终仍建议在硬件问题定位后用第二个节点或 USB-CAN-FD 分析仪验证实际物理层通信。

## 参考

- T-2Can-FD wiki：<https://wiki.lilygo.cc/zh/products/industrial-series/t-2can-fd/>
- 上游 T-2Can 仓库：<https://github.com/Xinyuan-LilyGO/T-2Can>
- LILYGO 对 TWAI 自检方法的确认：<https://github.com/Xinyuan-LilyGO/T-2Can/issues/13#issuecomment-5392301433>
- MCP2518FD 自环回模式不要求 ACK，RXCAN 不接收总线报文（MCP2517FD datasheet 2.6.3 LOOPBACK MODE；MCP2518FD 寄存器手册相同模式编码）
- Linux `mcp251xfd` 驱动补丁说明所有 mcp251xfd 兼容芯片 DEVID 读数为 0：<https://lore.kernel.org/all/20220627092859.809042-1-mkl@pengutronix.de/>

## 4. 2011 VW Cross Golf（PQ35）被动监听固件——台架验证

目标：2011 款 Cross Golf，动力 CAN 500 kbps 经典 CAN。板卡仍为上面的 T-2Can-FD V1.0。

固件：`firmware/T-2Can-Fd_vw_pq35_sniffer_20261223_merged_0x0.bin`。

- 写入：`esptool --chip esp32s3 write-flash --erase-all 0x0 ...`，Hash of data verified
- 上电默认：`canReady=true, mode=3, total=0, uniqueStd=0, diagActive=false`
- 仅初始化 CAN1（MCP2518FD，40 MHz，Classic CAN 500 kbps，LISTEN_ONLY）；CAN2 不初始化
- 启动日志：

```text
=== T-2Can-FD V1.0 : VW PQ35 CAN sniffer + opt-in OBD probe ===
CAN1: MCP2518FD | Classic CAN 2.0B | 500 kbps | boot: LISTEN ONLY
OBD probe: OFF until explicitly started; Mode 01 read-only only; auto-stop 30s
CAN2: NOT initialized
[WiFi] AP started | SSID=T2CAN-580C | password=12345678 | URL=http://192.168.4.1/
[CAN1] MCP2518FD init OK | rc=0 mode=3 expected=3 clock=40MHz classic=500k
[CAN1] CiCON=0x03700760 CiNBTCFG=0x003E0F0F (listen-only: no ACK, no TX)
```

- 手机连接 `T2CAN-580C` 后页面正常显示 `VW PQ35 CAN Monitor` / `LISTEN_ONLY · 正常`、收帧 0、历史缓存 0/300
- 当时未接 CAN 总线，也没有任何外接节点，所以 0 帧是预期结果；**尚未进行车上收帧验证**
- 固件源码没有 `sendMsgBuf` / `twai_transmit` 调用

## 5. OBD-II 诊断探测固件——台架验证

固件：`firmware/T-2Can-Fd_vw_pq35_obd_probe_20261223_merged_0x0.bin`，仍不接车。

- 默认状态（点击按钮前）：

```json
{"canReady":true,"mode":3,"diagActive":false,"diagRequests":0,"diagResponses":0,"diagTimeouts":0,"diagNrc":0,"diagResult":"尚未启动诊断（上电默认只监听）"}
```

- 通过 ADB 在手机网页实际点击“开始 OBD 诊断探测”后约 0.6 s：

```json
{"canReady":true,"mode":0,"diagActive":true,"diagRequests":2,"diagResponses":0,"diagTimeouts":1,"diagLastTx":"0x7E0#02 01 00 00 00 00 00 00","diagResult":"主动诊断中：正在探测 0x7DF PID 00"}
```

  手机截图确认页顶出现橙色横幅 **“主动诊断中 · 正在发送 OBD 只读请求”**，顶部标签/控制器状态变为橙色的主动诊断状态，按钮变为“停止诊断 · 回到只监听”。

- 约 6 s 后（没有 CAN 总线/ECU，全部超时）：

```json
{"canReady":true,"mode":3,"diagActive":false,"diagRequests":9,"diagResponses":0,"diagTimeouts":9,"diagNrc":0,"diagRequestId":2023,"diagResult":"0x7DF 和 0x7E0..0x7E7 均无 OBD 响应，已自动回到只监听"}
```

  即发送了 1 次 `0x7DF` + 8 次 `0x7E0..0x7E7`，全部超时后重置控制器并回到 `LISTEN_ONLY`（mode=3）。页面恢复绿色只监听状态。

- 这验证了手动启用、橙色主动状态、Mode 01 只读请求发送、超时处理、自动回只监听。**没有在车上得到过实际 OBD‑II 正响应**，正响应解析、具体 ECU 是否回应、OBD 网关路由均未验证。
- 此模式仅限停车状态。当前版本未实现 UDS / VW TP2.0 / ISO-TP 多帧，也没有任何写请求或车辆控制代码。

详细说明与应用范围见 [VW_PQ35.md](VW_PQ35.md)。

## 6. CAN B 速率阈值精细扫描（2026-12-23 下午补测）

固件：`examples/fd_selftest_sweep/fd_selftest_sweep.ino`（本次新增）。方法与 `fd_selftest_b` 完全一致：`TWAI_MODE_NO_ACK` + `self=1` 自发自收，每档 10 帧，CAN A 完全不初始化、不接任何外部节点。在 25k（过）与 125k（挂）之间加密采样，升序 + 降序各扫一遍排除顺序效应，并加两个 500k 时序变体探测采样裕度。原始串口：`docs/logs/fd_selftest_sweep_serial.txt`。

GPIO 直流环回仍 PASS（TX/RX 高低各 200/200）。

### 升序结果（降序完全一致，无顺序效应）

| 速率 | 位宽 | 入队/拒绝 | rx_ok | txerrcnt | rxerrcnt | buserr | arblost | txq | 判定 |
|---|---|---|---|---|---|---|---|---|---|
| 10k | 100µs | 10/0 | 10 | 0 | 0 | 0 | 0 | 0 | ✅ |
| 20k | 50µs | 10/0 | 10 | 0 | 0 | 0 | 0 | 0 | ✅ |
| 25k (tq25) | 40µs | 10/0 | 10 | 0 | 0 | 0 | 0 | 0 | ✅ |
| 25k-tq20 | 40µs | 10/0 | 10 | 0 | 0 | 0 | 0 | 0 | ✅ |
| 32k | 31.25µs | 10/0 | 10 | 0 | 0 | 0 | 0 | 0 | ✅ |
| 40k | 25µs | 10/0 | 10 | 0 | 0 | 0 | 0 | 0 | ✅ |
| **50k** | **20µs** | 10/0 | **10** | 0 | 0 | 0 | 0 | 0 | ✅ 最后一档全过 |
| **62.5k** | **16µs** | 10/0 | 0 | **118** | 131 | 276 | 260 | 0 | ⚠️ 临界失败 |
| 80k | 12.5µs | 6/4 | 0 | 0 | 135 | 3081 | 3081 | 6 | ❌ 硬失败 |
| 100k | 10µs | 6/4 | 0 | 0 | 135 | 3851 | 3852 | 6 | ❌ |
| 125k | 8µs | 6/4 | 0 | 0 | 135 | 4814 | 4815 | 6 | ❌ |
| 250k | 4µs | 6/4 | 0 | 0 | 135 | 11303 | 11303 | 6 | ❌ |
| 500k | 2µs | 6/4 | 0 | 0 | 135 | 19998 | 19998 | 6 | ❌ |
| 500k-triple（三采样） | 2µs | 6/4 | 0 | 0 | 135 | 19998 | 19998 | 6 | ❌ 与默认相同 |
| 500k-lateSP（采样点 87.5%） | 2µs | 6/4 | 0 | 0 | 135 | 19998 | 19998 | 6 | ❌ 与默认相同 |

降序复扫：500k/250k/125k/100k/80k 同样硬失败，62.5k 临界失败（txerrcnt=86 rxerrcnt=129 buserr=284 arblost=272），50k 及以下全过。**升序=降序，排除速率切换顺序影响。**

### 关键解读

1. **失效阈值精确落在 50k–62.5k 之间**：位宽 20µs（50k）还能全过，16µs（62.5k）开始出错，≤12.5µs（≥80k）彻底发不出。
2. **两种失效形态，指向同一个"边沿过慢"根因**：
   - **62.5k 临界态**：`txq=0`、`txerrcnt` 升到 118——帧还能发完（队列排空），但伴随大量位错误、收不到完整帧。说明隐性恢复时间与位宽**相当**，部分位出错。
   - **≥80k 硬失败**：`txerrcnt=0`、`txq=6` 卡死、`arblost≈buserr` 上万——仲裁场发隐性位时总采样到显性，永远仲裁丢失、帧发不完。说明隐性恢复时间**超过**仲裁位宽。
   - 由此估算**显性→隐性有效恢复时间常数约 12–20µs**（健康 CAN 总线应 <1µs），慢了约一个数量级以上。
3. **不是采样裕度问题**：三采样、把采样点推迟到 87.5% 都**毫无改善**（错误计数与默认完全一致）——是边沿本身太慢，不是采样时刻没选对。
4. **不是软件/时钟/顺序问题**：同一固件低速全过、直流环回过、升降序一致；`NO_ACK` 自收自同步，时钟配置无法破坏它。

### 对硬件定位的收敛

µs 级的隐性恢复过慢，最典型的成因是**总线失去 120Ω 端接后，靠收发器内部弱偏置电阻缓慢拉回隐性**（τ = R_偏置 × C_总线，很容易落在 10–20µs）。原理图上 CAN B 端接为 **RZ1=120Ω**（跨 CANH_B–CANL_B），若其开路/虚焊/漏贴即产生本现象。排查优先级更新为：

1. **断电测 P1 端子 CANH_B–CANL_B 电阻**：应 ≈120Ω（RZ1）。开路/偏大 → 端接故障（头号嫌疑）；≈60Ω → 重复端接。
2. 示波器看自检时 CANH_B/CANL_B 与 RXD(GPIO6) 的显性→隐性边沿，确认 ~12–20µs 的慢恢复出现在总线侧还是逻辑侧。
3. 若端接正常，再查 **U1 TD501MCAN** 隔离电源/总线驱动能力，以及 **UY1 MS4553S**（自动方向 + 内置上拉）是否损坏。
4. 结合 LILYGO 维护者意见（issue #13）带数据走 RMA。

> 注：本次为单板软件表征，进一步把故障量化到"50k–62.5k 阈值 + ~12–20µs 慢边沿"，但**具体损坏器件仍需断电电阻/示波器台架确认**，软件无法替代。

## 7. 根因坐实与结论修正（2026-12-23 下午）

**用户确认：本板 RZ1（120Ω 端接）已被去除，且用途为单板台架自检、端子悬空、不补端接。**

补做 `fd_bench_health` 台架健康检查（`docs/logs/fd_bench_health_serial.txt`）：

```text
DC_LOOPBACK ... -> PASS
[25k] frames=100 rx_ok=100 ... txerrcnt=0 rxerrcnt=0 buserr=0 arblost=0
[50k] frames=100 rx_ok=100 ... txerrcnt=0 rxerrcnt=0 buserr=0 arblost=0
[500k] frames=10 rx_ok=0 ... buserr=19614 arblost=19614   (无端接预期失败)
CAN_B_BENCH_HEALTH=HEALTHY
```

**结论修正：**

- 根因 = **缺 120Ω 端接**（用户已去除 RZ1），与第 6 节"~12–20µs 慢隐性恢复"的量化推断完全吻合。
- CAN B 硬件（TWAI + MS4553S + TD501MCAN）**健康**：低速 200 帧零错误。**第 1–6 节里"硬件故障 / 建议 RMA"的判断在"板子被去掉端接 + 单板悬空自检"前提下不成立**，那是缺端接的台架假象，不是器件损坏。
- **无端接台架可用速率 ≤50k**；500k 台架自检物理上必须端接。若要台架测 500k，可在 CAN B 端子 P1 的 2(CANH_B)–3(CANL_B) 脚免焊接插一个 120Ω，再重跑 `fd_selftest_sweep` 验证。
- 完整验证方案见 [CANB_BENCH_VERIFICATION.md](CANB_BENCH_VERIFICATION.md)。
