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
