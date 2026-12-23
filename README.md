# T-2Can-FD Test Suite

针对 **LILYGO T-2Can-FD V1.0**（ESP32-S3-WROOM-1U，16 MB Flash + 8 MB OPI PSRAM）的测试固件整理仓库。

基于官方仓库 [Xinyuan-LilyGO/T-2Can](https://github.com/Xinyuan-LilyGO/T-2Can) 的提交
`b0ded818efa67fb55cdfb7ff12df5d52d895ebce`（2026-11-27）修改。上游代码采用 MIT 许可证，见 [LICENSE](LICENSE)。

## 内容与结论速览

| 内容 | 说明 |
|---|---|
| [FDfix 网页测试固件](firmware/T-2Can-Fd_V1.0_original_test_http_FDfix_202612231100_merged_0x0.bin) | 修复官方 `original_test_http` 的 CAN A 误判和 40 MHz 时钟问题，带网页控制中心 |
| [纯软件回环自检固件](firmware/T-2Can-Fd_fd_selftest_20261223_merged_0x0.bin) | 不需要外接 CAN 节点，执行 CAN A 内部 FD 回环和 CAN B TWAI `NO_ACK` 自发自收 |
| [官方原版（回滚用）](firmware/T-2Can-Fd_V1.0_original_test_http_202611271500.bin) | 未修改的上游 FD 网页测试固件，从 `0x0` 烧录 |
| [原始 C++ 测试程序](examples/fd_selftest/fd_selftest.ino) | `fd_selftest` 是上面自检固件的源码 |
| [CAN B 分速率排查程序](examples/fd_selftest_b/fd_selftest_b.ino) | 只测 CAN B，依次测试 25 / 125 / 250 / 500 kbps |
| [详细实测结果](docs/TEST_RESULTS.md) | 本板日志、截图确认内容与未解决项 |

**本板结论：**

- **CAN A（MCP2518FD）控制器链路正常**：40 MHz 时钟配置生效，64 字节 CAN FD 帧在 500 kbps 仲裁 / 2 Mbps 数据段下内部回环多轮 `PASS`。
- **CAN B（ESP32-S3 TWAI）存在速率相关异常**：TX/RX 引脚直流环路 `200/200` 通过，25 kbps `NO_ACK` 自发自收 10/10 通过，但 **125 / 250 / 500 kbps 全部失败**（`rx=0`、RX 错误计数增长）。官方参考板在同样的 500 kbps 自检中应通过，因此本板结果不正常，疑似 CAN B 收发器、终端或隔离供电问题，尚未修复。
- CAN A 的内部回环不经过收发器和外部引脚，所以它只能证明控制器、SPI 和 FIFO，不能证明 CAN A 的物理层。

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

因此，如需联系 LILYGO 售后，可以把 `docs/TEST_RESULTS.md` 的结果提供给对方。该结果仅为当前这块板的实测，不代表所有 T-2Can-FD 板子。

## 目录

```text
├─ boards/                                  PlatformIO 板级定义
├─ docs/TEST_RESULTS.md                     实测记录
├─ examples/
│  ├─ original_test_http/                   已修复的 FD 网页控制中心
│  ├─ fd_selftest/                          纯软件回环自检
│  └─ fd_selftest_b/                        CAN B 单路分速率排查
├─ firmware/                                可直接烧录的合并镜像（地址 0x0）
├─ libraries/                               构建所需的上游库
├─ patches/original_test_http_fd_fix.patch  网页测试固件修复补丁
├─ platformio.ini                           原项目配置（默认环境 original_test_http）
├─ pio_selftest.ini                         自检固件构建配置
├─ pio_selftest_b.ini                       CAN B 排查固件构建配置
└─ SHA256SUMS.txt                           固件校验和
```

## 重新编译

需要 Python 3.10+、PlatformIO Core；依赖和框架版本由配置固定（`espressif32 @6.5.0`、Arduino-ESP32 `2.0.14`）。

```powershell
python -m pip install platformio
pio run -e original_test_http
pio run -c pio_selftest.ini -e fd_selftest
pio run -c pio_selftest_b.ini -e fd_selftest_b
```

输出分别在 `.pio/build/<env>/firmware.bin`。Windows 下如果工程路径很长，编译工具链可能报 `CreateProcess: No such file or directory`，把仓库放到较短的路径（如 `C:\t2can`）即可。

三个配置中的 `ARDUINO_USB_CDC_ON_BOOT` 不同：

- `original_test_http`：`0`，日志进入网页控制中心和外部 UART；
- `fd_selftest`、`fd_selftest_b`：`1`，日志走 USB CDC，直接用串口工具看。

`pin_config.h` 已选择 `T_2Can_Fd`。如果改成旧版 `T_2Can`，本仓库的自检程序不适用。

## 烧录与恢复

所有 `*_merged_0x0.bin` 都是合并镜像：上游 FD 网页固件的 bootloader、分区表、boot_app0 前缀，加上本仓库编译出的 app，写入地址 **0x0**。

```powershell
python -m esptool --chip esp32s3 --port COM3 --baud 921600 write-flash 0x0 firmware/<文件名>.bin
```

`COM3` 按实际端口替换。若还保留着最初的整片备份，可随时用 `write-flash 0x0 backup.bin` 还原整个 16 MB Flash。

测试用板在首次修改前已做整片 Flash 备份；本仓库也保留了官方网页测试原版作为软件回滚固件。

## 上游出处与许可

- 产品文档：<https://wiki.lilygo.cc/zh/products/industrial-series/t-2can-fd/>
- 上游仓库：<https://github.com/Xinyuan-LilyGO/T-2Can>
- 基线提交：`b0ded818efa67fb55cdfb7ff12df5d52d895ebce`
- Longan_CANFD、arduino-mcp2515 等随上游 `libraries/` 一起保留，各自许可证见其目录。
- 根目录 [LICENSE](LICENSE) 为上游 MIT 许可证（Copyright (c) 2025 LILYGO team）。本仓库的修改与附加测试代码也按 MIT 提供。
