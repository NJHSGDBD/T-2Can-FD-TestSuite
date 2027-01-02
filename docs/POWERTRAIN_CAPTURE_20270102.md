# 动力 CAN 抓包分析 — 2011 VW Cross Golf（PQ35，1.4 TSI CTKA）

日期：2027-01-02
硬件：LILYGO T-2Can-FD V1.0 · CAN A (MCP2518FD) · 500 kbps · Classic CAN · **LISTEN ONLY**
固件：`examples/vw_golf_sniffer`（PSRAM 200000 帧全量抓帧 + 16 个标记按钮 + `/capture.csv`）
原始数据：`captures/20270102_powertrain_capture.csv`（原文件名 `vw_pq35_powertrain_capture.csv`）

> 想要「人话版」直接看 [POWERTRAIN_CAPTURE_20270102_STORY.md](POWERTRAIN_CAPTURE_20270102_STORY.md)（抓包时间线叙事）。

## 1. 抓包概况

| 项 | 值 |
|---|---:|
| 帧数 | 66,706 |
| 标记数 | 3 |
| 不同 CAN ID | 67 |
| 时间范围 | t = 42,047 … 121,894 ms（79.85 s，设备 millis）|
| 数据大小 | 2,692,982 bytes |

标记（`note` 列，时间为 `time_ms`）：

| time_ms | 标记 |
|---:|---|
| 62,929 | 左转向 |
| 71,214 | 右转向 |
| 72,989 | 右转向 |

**车辆状态**：点火 ON，0–101 s 发动机未运转（rpm=0）；约 t=101.0 s 起动，
rpm 0 → 1,469 rpm（t=101,986 为最高）→ 怠速 ~1,090 rpm；全程车速 0 km/h、油门 0、
冷却液 13.5 °C。基本是在停车状态下做灯光/转向等静态动作。

**数据完整性**：t=81.9→83.7 s 有约 1.8 s 的断流（0x280 / 0x320 同样），
其余时段 10/20/50/100/200 ms 周期稳定。该断流是抓包过程中网页交互/下载引起
（抓帧任务与 HTTP 服务共用 loop），不是总线故障。中位周期见 §4 表。

## 2. 转向灯信号（本次新发现）

**在 CAN ID `0x531` 里（不在此前 opendbc vw_pq.dbc 中）**：4 字节，50 ms 周期，共 1,233 帧。

### 2.1 位定义（DBC 小端 bit 编号：bit0 = byte0 bit0）

| 位 | 字节 | 含义 |
|---|---|---|
| **bit 8** | byte1 bit0 (`0x01`) | **左转向灯亮（亮相位）** |
| **bit 9** | byte1 bit1 (`0x02`) | **右转向灯亮（亮相位）** |
| bit 12 | byte1 bit4 (`0x10`) | 闪亮相位（左/右都会亮）|
| bit 16 | byte2 bit0 (`0x01`) | 左转向（与 bit8 完全同步的重复位）|
| bit 17 | byte2 bit1 (`0x02`) | 右转向（与 bit9 完全同步的重复位）|
| bit 20–23, 28–31 | — | 一直跳的计数器/校验位，勿用 |

**判定：** `左转向 = data[1]&0x01`，`右转向 = data[1]&0x02`（或 data[2] 的 bit0/bit1）。

### 2.2 原始数据样本

| 状态 | 0x531 数据（4B）|
|---|---|
| 平时不闪 | `0000B0B0` |
| 左转 亮相位 | `00117160`（byte1=0x11 → bit8=1）|
| 左转 灭相位 | `00001010` |
| 右转 亮相位 | `0012F2E0`（byte1=0x12 → bit9=1）|
| 右转 灭相位 | `00008080` |

### 2.3 实测时序

左转向（marker 62,929 之后 2.39 s 才真正开始闪）：

| 亮相位起 | 灭相位起（区间止）| 亮时长 |
|---|---:|---:|
| 65,320 | 65,754 | 434 ms |
| 66,120 | 66,520 | 400 ms |
| 66,923 | 67,320 | 397 ms |
| 67,720 | 68,203 | 483 ms |
| 68,520 | 68,920 | 400 ms |

右转向（第二个 marker 72,989 之后 1.04 s 才开始）：

| 亮相位起 | 灭相位起（区间止）| 亮时长 |
|---|---:|---:|
| 74,026 | 74,421 | 395 ms |
| 74,821 | 75,225 | 404 ms |
| 75,621 | 76,021 | 400 ms |
| 76,427 | 76,821 | 394 ms |
| 77,220 | 77,620 | 400 ms |

- 每次 5 个脉冲，约 3.6 秒；**亮 ≈ 400 ms / 灭 ≈ 400 ms → 周期 ≈ 800 ms**（≈75 次/分）。
- **marker 比实际闪灯早**：左 marker 早 2.39 s；右转按了两次 marker（71,214 / 72,989），
  实际闪灯 74,026 才开始。→ marker 只是时间提示，准确时刻以数据为准。
- **没有"转向会话 active"的常亮位**：只有亮/灭交替的相位位。App 要**锁存约 1 s**
  （或用上升沿 / `Blink_Phase`）才能得到稳定的箭头状态。

### 2.4 与 opendbc vw_pq.dbc 的差异

- opendbc 的 `0x320 Kombi_1` 里有 `Blinker_links_4_1`(bit44) / `Blinker_rechts_4_1`(bit45)：
  **本次全程为 0，包括打转向灯时** → 该 DBC 的这两条在**这台车**上不适用，改用 0x531。
- `0x531` 在 vw_pq.dbc 中没有定义。网上也有 Golf 6 项目把 0x531 称为 Turn Status：
  https://github.com/jung-sungjae/can-cluster-gateway

### 2.5 给 App / 固件的解码代码

```c
// 0x531, DLC=4, 50 ms cycle
bool left  = (d[1] & 0x01) || (d[2] & 0x01);
bool right = (d[1] & 0x02) || (d[2] & 0x02);
// 亮相位 ≈400 ms, 灭相位 ≈400 ms -> 需锁存:
//   lastLeft  = left  ? millis() : lastLeft;
//   lastRight = right ? millis() : lastRight;
//   箭头显示条件: millis() - lastLeft < 1000
```

## 3. 已知信号（基础 opendbc vw_pq.dbc 中的 18 个 ID）

命中 18 / 67：`0x050 0x1A0 0x1AC 0x280 0x288 0x2A0 0x320 0x3D0 0x420 0x470 0x480 0x520 0x540 0x550 0x5A0 0x5D0 0x60E 0x580`

按 DBC 解码后数值合理、可用于本车的有：

| 信号 | ID | 实测范围 | 备注 |
|---|---|---|---:|
| Motordrehzahl | 0x280 | 0 … 1,469 rpm | t=101 s 起动（静态数据）|
| Kuehlm_T (`Kuehlmitteltemp`) | 0x288 | 13.5 °C (恒定) | 冷车 |
| Tankinhalt | 0x320 | 0 … 26 L | |
| Bremsinfo | 0x320 | 0 … 2 | |
| Fahrertuer_4_1 | 0x320 | 0 … 1 | |
| eingelegte_Fahrstufe | 0x540 | 0 … 2 | 0=驻车? 未验证 |
| Ganganzeige_Kombi | 0x540 | 0 … 15 | |
| BR8_Fa_bremst | 0x1AC | 0 … 1 | 踩刹车位 |
| BR8_Istbeschl | 0x1AC | -0.28 … 3 | 数值可疑，待验证 |
| MO2_BLS | 0x288 | 0 … 1 | |
| MO2_Begr_Mo | 0x288 | 0 … 73 % | |
| Aussentemp__ungefiltert | 0x420 | 15.0 … 15.5 °C | 合理 |
| Aussentemperatur_gefiltert | 0x420 | -50 … 77.5 °C | 越界/可疑 |

**注意**：部分 DBC 信号解出的数值明显偏离物理合理范围（如 `BR1_Rad_kmh` 最大 327 km/h、
`Kuehlmitteltemp__4_1__Kombi_2_` 恒 -30 °C、`Aussentemperatur_gefiltert` 越界到 -50…77.5 °C），
说明这份 base DBC（opendbc 的 vw_pq）不是按这台 2011 Cross Golf 标定的，
**这些信号在本车上要实车验证后才可作为逻辑依据**。RPM / 水温 / 油箱等少数与实车相合。

## 4. 全量 ID 表（67 个）

名称列 `—` = 不在 opendbc vw_pq.dbc 中（共 49 个，尚未识别）。
DLC、帧数、中位周期取自本次抓包；周期受 §1 的 1.8 s 断流影响，中位数未受影响。

| ID | 名称 (vw_pq.dbc) | DLC | 帧数 | 中位周期 ms |
|---|---|---|---:|---:|
| 0x010 | — | 7 | 5 | 11040 |
| 0x011 | — | 7 | 5 | 11041 |
| 0x050 | Airbag_1 | 4 | 3002 | 20 |
| 0x1A0 | Bremse_1 | 8 | 6029 | 10 |
| 0x1AC | Bremse_8 | 8 | 3029 | 20 |
| 0x280 | Motor_1 | 8 | 6019 | 10 |
| 0x288 | Motor_2 | 8 | 3036 | 20 |
| 0x2A0 | Bremse_4 | 8 | 6005 | 10 |
| 0x2C3 | — | 1 | 588 | 100 |
| 0x320 | Kombi_1 | 8 | 3008 | 20 |
| 0x35F | — | 8 | 631 | 100 |
| 0x361 | — | 5 | 1 | 0 |
| 0x393 | — | 8 | 352 | 200 |
| 0x394 | — | 8 | 624 | 100 |
| 0x3D0 | Lenkhilfe_1 | 6 | 2984 | 20 |
| 0x3E1 | — | 8 | 607 | 100 |
| 0x3E3 | — | 8 | 85 | 800 |
| 0x3E4 | — | 8 | 63 | 1000 |
| 0x420 | Kombi_2 | 8 | 263 | 201 |
| 0x470 | BSG_Kombi | 8 | 1216 | 50 |
| 0x480 | Motor_5 | 8 | 3040 | 20 |
| 0x48A | — | 8 | 3033 | 20 |
| 0x51A | — | 8 | 126 | 500 |
| 0x520 | Kombi_3 | 8 | 328 | 200 |
| 0x531 | — | 4 | 1233 | 50 |
| 0x540 | Getriebe_2 | 8 | 6023 | 10 |
| 0x544 | — | 8 | 626 | 100 |
| 0x550 | Airbag_2 | 8 | 331 | 200 |
| 0x555 | — | 8 | 3034 | 20 |
| 0x557 | — | 8 | 120 | 500 |
| 0x575 | — | 4 | 324 | 201 |
| 0x580 | Motor_Flexia | 8 | 57 | 1001 |
| 0x58C | — | 8 | 594 | 100 |
| 0x58F | — | 8 | 117 | 501 |
| 0x5A0 | Bremse_2 | 8 | 3018 | 20 |
| 0x5D0 | Systeminfo_1 | 8 | 625 | 100 |
| 0x5D6 | — | 2 | 624 | 100 |
| 0x5F3 | — | 8 | 120 | 500 |
| 0x604 | — | 8 | 61 | 1001 |
| 0x60E | Einheiten_1 | 2 | 58 | 1002 |
| 0x621 | — | 7 | 637 | 100 |
| 0x625 | — | 5 | 1 | 0 |
| 0x629 | — | 8 | 54 | 1001 |
| 0x62B | — | 8 | 49 | 1049 |
| 0x62D | — | 8 | 52 | 1005 |
| 0x62E | — | 7 | 58 | 1001 |
| 0x62F | — | 4 | 286 | 201 |
| 0x635 | — | 3 | 312 | 201 |
| 0x651 | — | 8 | 623 | 100 |
| 0x655 | — | 8 | 119 | 500 |
| 0x657 | — | 8 | 1202 | 50 |
| 0x658 | — | 8 | 607 | 100 |
| 0x65D | — | 8 | 62 | 1001 |
| 0x65F | — | 8 | 267 | 201 |
| 0x661 | — | 8 | 58 | 1004 |
| 0x66C | — | 3 | 91 | 998 |
| 0x676 | — | 2 | 3 | 498 |
| 0x677 | — | 3 | 86 | 999 |
| 0x67C | — | 2 | 28 | 499 |
| 0x67D | — | 3 | 94 | 971 |
| 0x6C8 | — | 2 | 8 | 50 |
| 0x6C9 | — | 2 | 19 | 601 |
| 0x6DA | — | 3 | 33 | 2002 |
| 0x6DE | — | 2 | 112 | 790 |
| 0x6DF | — | 2 | 202 | 449 |
| 0x720 | — | 7 | 317 | 201 |
| 0x727 | — | 7 | 282 | 201 |

### 不在基础 DBC 中的 49 个 ID

`0x010 0x011 0x2C3 0x35F 0x361 0x393 0x394 0x3E1 0x3E3 0x3E4 0x48A 0x51A 0x531
0x544 0x555 0x557 0x575 0x58C 0x58F 0x5D6 0x5F3 0x604 0x621 0x625 0x629 0x62B
0x62D 0x62E 0x62F 0x635 0x651 0x655 0x657 0x658 0x65D 0x65F 0x661 0x66C 0x676
0x677 0x67C 0x67D 0x6C8 0x6C9 0x6DA 0x6DE 0x6DF 0x720 0x727`

其中 0x531 已识别（§2）。其余多为 50–2000 ms 周期的小数据帧，待后续逐条抓动作比对。

## 5. 本车 DBC 文件

`dbc/vw_cross_golf_pq35_2011.dbc` = opendbc `vw_pq.dbc` 全量（86 条消息）
+ **新增 `BO_ 1329 Blink_Status`**（0x531）5 个信号：
`Turn_Signal_Left`(bit8) / `Turn_Signal_Right`(bit9) / `Blink_Phase`(bit12) /
`Turn_Signal_Left_Alt`(bit16) / `Turn_Signal_Right_Alt`(bit17)
+ `CM_` 注释（含 0x320 旧 Blinker 位失效的提醒）和 `VAL_` 0/1 取值表。

用法（cantools）：

```python
import cantools
db = cantools.database.load_file("dbc/vw_cross_golf_pq35_2011.dbc", strict=False)
msg = db.get_message_by_frame_id(0x531)
print(msg.decode(bytes.fromhex("00117160")))
# {'Turn_Signal_Left': 'on', 'Turn_Signal_Right': 'off', 'Blink_Phase': 'on', ...}
```

> cantools 46.0.0 验证：`strict=False` 加载 87 条消息，19 个已观测 ID（18 个基础 + 0x531）全部可 decode。
> `strict=True` 会因基础 vw_pq.dbc 自带的信号重叠（Slave_1 / PSG_1 / Gate_Komf_1 / Fahrwerk_1，
> 均为本车未观测到的消息）报错，与 0x531 无关。

### 5.1 按实测修正的 DLC

基础 DBC 有 5 条已观测消息的 DLC 和实车不符（实车帧带 8 字节填充；不改 cantools decode 会报
`Wrong data size`）：

| ID | 消息 | 基础 DLC | 实测 DLC |
|----|------|---:|---:|
| 0x3D0 | Lenkhilfe_1 | 2 | 6 |
| 0x5D0 | Systeminfo_1 | 6 | 8 |
| 0x470 | BSG_Kombi | 5 | 8 |
| 0x2A0 | Bremse_4 | 3 | 8 |
| 0x550 | Airbag_2 | 2 | 8 |

已在本车 DBC 中改掉（每条加了一条 `CM_` 注释）。修正后 cantools 对 18 个基础已知 ID 全部
`decode` 成功（此前 0x3D0 因 DLC 不符解不了）。

## 6. 复现

```text
python tools/powertrain_capture_stats.py captures/20270102_powertrain_capture.csv
```
