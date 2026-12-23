# 2011 VW Cross Golf（PQ35）CAN1 监听与 OBD-II 探测

目标车型：**2011 款 VW Cross Golf（PQ35 平台，1.4 TSI）**。

## 1. 用哪一路 CAN

**只用 T-2Can-FD 的 CAN1 / CAN A（外置 MCP2518FD）**。板上的 CAN2 / CAN B 是 ESP32-S3 内置 TWAI，本板在之前的自检中 125–500 kbps 表现异常，因此这两个 VW 固件完全不初始化 CAN2。

PQ35 的总线分工：

- **动力/驱动 CAN（Antriebs-CAN）**：通常 **500 kbps 经典 CAN**，发动机、变速箱、ABS、转向等。本仓库固件以这一路为目标。
- **舒适/娱乐 CAN**：通常 **100 kbps**，车门、灯光、空调、音响等，由网关 J533 与动力 CAN 隔开。当前固件不是为 100 kbps 配置的，不能直接监听这一路。
- 2011 年的 PQ35 是经典 CAN 2.0B，不是 CAN FD。

> 年份/配置不同可能造成总线速率或网关拓扑变化；实际接线以该车的维修资料/网关标签为准。

## 2. 固件和手机页面

`examples/vw_golf_sniffer/vw_golf_sniffer.ino`（构建配置 `pio_vw_sniffer.ini`）：

1. CAN1 以 `CAN_LISTEN_ONLY_MODE` 初始化：经典 CAN 2.0B、500 kbps、40 MHz 晶振；
2. 没有任何 CAN 发送调用，**不发送 ACK、不主动发帧、不回错误帧**；
3. 启动 Wi‑Fi AP：`T2CAN-<板子 MAC 后 4 位>`，密码 `12345678`，页面 <http://192.168.4.1/>；
4. 页面显示最近 300 帧的 `ID / DLC / DATA`、时间戳、收帧总数、不同标准 ID 数；支持暂停刷新、清空计数、下载当前列表 CSV；
5. USB-C CDC 串口同样可用，115200 8N1，只输出启动日志。

`examples/vw_golf_obd_probe/vw_golf_obd_probe.ino`（`pio_vw_obd_probe.ini`）在前面基础上增加了“手动启用的 OBD 诊断探测”，见第 4 节。

### 上电日志应类似

```text
=== T-2Can-FD V1.0 : VW PQ35 CAN sniffer + opt-in OBD probe ===
CAN1: MCP2518FD | Classic CAN 2.0B | 500 kbps | boot: LISTEN ONLY
OBD probe: OFF until explicitly started; Mode 01 read-only only; auto-stop 30s
CAN2: NOT initialized
[WiFi] AP started | SSID=T2CAN-580C | password=12345678 | URL=http://192.168.4.1/
[CAN1] MCP2518FD init OK | rc=0 mode=3 expected=3 clock=40MHz classic=500k
```

`mode=3` 就是 `CAN_LISTEN_ONLY_MODE`。如果显示的不是 3，请不要接车，先重新烧录/排查。

## 3. 车端接线与验证顺序

1. 先不接车，确认页面显示绿色 `LISTEN_ONLY · 正常`、收帧数为 0。这是正常的“空总线”状态。
2. 断电/熄火状态下接 CAN1 的 **CANH、CANL**（以及板上需要使用的参考地端子）。不要动 CAN2。电源、地、极性别接错。CANH/CANL 接反也不会损坏，但会收不到帧。
3. 让车辆点火（发动机可启动或不启动，取决于该车动力 CAN 是否开始广播），驻车、拉手刹。页面应从 0 开始出现 11 位 ID 的 8 字节经典帧；再按已知的 PQ35 ID/数据变化确认是动力 CAN。
4. 如果需要保存原始数据，可点“暂停刷新”后“保存当前列表 CSV”（当前仅保存最近 300 帧）。

### 取哪根线

- OBD-II 插座的 **6 脚 = CAN‑H，14 脚 = CAN‑L**，16 脚 +12V，4/5 脚地（仅作参考；不同车型以电路图为准）。
- 在 PQ35 上，OBD 的 6/14 通常先进入 **网关 J533**；OBD 口可能只提供诊断转发/诊断 CAN，**不一定包含完整的动力 CAN 周期广播**。如果被动收帧一直是 0，但 OBD 诊断探测有响应，正好说明取线点是网关诊断口：要看完整广播，需要在 J533 网关连接器或真正的动力 CAN 分支上取 CANH/CANL。请按该车维修资料操作，避开气囊/K 线等无关线束。
- **终端电阻**：汽车总线本身在两端有终端（合计约 60Ω）。T-2Can-FD 原理图每路有 120Ω（RZ1/RZ2）。监听节点只是“高阻窃听”，不要把已接入的板载 120Ω 再并成一个额外的第三终端；若板上有选择/焊接电阻，先确认并断开它，除非你确实是在作为总线端点使用。若不熟悉硬件，请先让有经验的人确认，再到车上操作。
- 不要在行驶中接拆线或操作网页。固件只用于台架/停车诊断。

### 收不到帧时的判断顺序

1. 页面状态是不是 `LISTEN_ONLY · 正常`（`mode=3`）？
2. 车的点火/电源状态是否让动力 CAN 唤醒？是否是 500 kbps 动力 CAN，而不是 100 kbps 舒适 CAN？
3. 接的是 CAN1 的 CANH/CANL 吗？极性、端子接触、终端是否合适？
4. 若页面一直 0 帧：用本仓库的 OBD 探测固件点一次“开始 OBD 诊断探测”。收到 OBD 响应说明 CAN1 的物理层和收发器正常，问题在取线点/报文类型；仍然全部超时则查取线点/波特率/车辆协议或联系商家。

## 4. OBD-II 诊断探测模式（主动）

**此固件上电默认仍然是纯监听的 `LISTEN_ONLY`。** 只有网页上手动点“开始 OBD 诊断探测”才会：

1. 把 CAN1 临时切换到 `CAN_NORMAL_MODE`（`mode=0`），允许 ACK 和发送请求；
2. 页面顶部显示橙色横幅 **“主动诊断中 · 正在发送 OBD 只读请求”**，并显示 `NORMAL · 主动诊断`；
3. 只发送标准 OBD‑II **Mode 01 当前数据**请求，都是只读 PID：
   - `0x7DF`：`02 01 00 00 00 00 00 00`（PID 00，支持位图）；
   - 若 450 ms 无响应，依次对 `0x7E0`–`0x7E7` 各发一次相同的 PID 00 请求，每个等 320 ms；
   - 收到 `0x7E8`–`0x7EF` 的有效单帧正响应后，对该 ECU 的物理请求地址轮询：`0x0C` 转速、`0x0D` 车速、`0x05` 冷却液温度、`0x11` 节气门；每个 PID 等 450 ms，收到后间隔 300 ms；
   - 显示请求/响应/超时/NRC 数量、最近发出的请求、最近收到的原始 `ID#DATA`，以及解码后的数值（如 `PID 0C 发动机转速 = ... rpm`）。
4. 自动结束：
   - 累计 30 秒，或 120 次请求；
   - 或者初次寻址 `0x7DF` + `0x7E0..0x7E7` 全部超时（约 3 秒）；
   - 结束/手动点“停止诊断”后，重置 CAN1 控制器并重新 `begin()` 到 `LISTEN_ONLY`（`mode=3`）；每次重启也默认只监听。

### 范围与限制

- 只实现 **经典 CAN 500 kbps、11 位标准 ID、ISO‑TP 单帧、OBD‑II Mode 01**。没有写请求、清故障码、UDS 安全访问、编码或车辆控制。
- 没有实现大众专用的 **UDS / VW TP2.0** 多帧诊断，也**不发送 ISO‑TP 流控帧**。本车某些模块可能需要这些协议；第一版只用标准 OBD Mode 01 验证物理链路和取到发动机基本数据。
- 2011 年 PQ35 的不同模块可能是 TP2.0 或 UDS，能不能用标准 OBD 地址 `0x7DF/0x7E8` 答复，要以实车为准。
- 读请求虽然只是 Mode 01，但仍是主动通信：车辆必须停放、拉手刹；不要接实车以外的未知网络；不要在诊断激活时让其他程序/设备写 ECU。
- 该模式会释放 CAN1 的只听保护（会 ACK、会在超时后持续重试/错误计数上升）。完成后页面应回到绿色 `LISTEN_ONLY · 正常`；若没回来，先断电再查。

### 台架（未接车）实测状态

- 上电：`canReady=true, mode=3, diagActive=false`，页面绿色 `LISTEN_ONLY · 正常`；
- 点“开始 OBD 诊断探测”后约 0.6 秒：`mode=0, diagActive=true`，橙色横幅可见，`diagRequests=2, diagTimeouts=1`，最近请求为 `0x7E0#02 01 00 00 00 00 00 00`；
- 无总线应答约 6 秒后自动停止：`mode=3, diagActive=false, diagRequests=9, diagResponses=0, diagTimeouts=9, diagNrc=0`，页面显示“均无 OBD 响应，已自动回到只监听”。
- 因为台架上没有 ECU，这只能证明 UI/模式切换/发送时序/自动恢复；**真实 OBD 正响应与数值解码尚未在车上验证**。

## 5. 编译与刷写

```powershell
python -m pip install platformio
pio run -c pio_vw_sniffer.ini -e vw_golf_sniffer
pio run -c pio_vw_obd_probe.ini -e vw_golf_obd_probe
```

输出为 `.pio/build/<env>/firmware.bin`，再与上游 FD bootloader/分区前缀合并成仓库 `firmware/` 下的 `*_merged_0x0.bin`。直接烧录合并镜像：

```powershell
python -m esptool --chip esp32s3 --port COM3 --baud 921600 write-flash --erase-all 0x0 firmware/<文件名>.bin
```

如果只是从本仓库的普通监听固件升级到 OBD 探测固件，`--erase-all` 可以省略；**从第三方整片镜像切换时建议保留 `--erase-all`**，清掉其 NVS/分区残留。烧完硬复位，板子重新广播 `T2CAN-xxxx`，手机/电脑重新连接即可。
