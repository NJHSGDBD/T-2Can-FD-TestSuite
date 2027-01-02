# 本车 DBC — 2011 VW Cross Golf（PQ35，1.4 TSI CTKA）

**文件：`vw_cross_golf_pq35_2011.dbc`**

- 基础：opendbc 的 `vw_pq.dbc`（86 条消息，MIT），拷贝自 `t2can-fd/dbc/vw_pq.dbc`。
- 本仓库在基础之上**新增了 1 条消息**：`BO_ 1329 Blink_Status`（CAN ID `0x531`，4 字节，50 ms），
  这是 2027-01-02 在车上抓包时发现的**转向灯状态**（基础 DBC 里没有它）。
- 另外给 `BO_ 800 Kombi_1` 加了一条 `CM_` 提示：基础 DBC 的
  `Blinker_links_4_1`(bit44) / `Blinker_rechts_4_1`(bit45) 在这台车全程为 0，不要用。

## 0x531 Blink_Status

| 信号 | 起始位 | 长度 | 说明 |
|---|---:|---:|---|
| `Turn_Signal_Left` | 8 | 1 | 左转向灯 亮相位（亮≈400 ms / 灭≈400 ms）|
| `Turn_Signal_Right` | 9 | 1 | 右转向灯 亮相位 |
| `Blink_Phase` | 12 | 1 | 闪亮相位（左右都亮）|
| `Turn_Signal_Left_Alt` | 16 | 1 | `Turn_Signal_Left` 的重复位（byte2 bit0）|
| `Turn_Signal_Right_Alt` | 17 | 1 | `Turn_Signal_Right` 的重复位（byte2 bit1）|

位号是 DBC 的小端（Intel，`@1+`）编号：bit0 = byte0 bit0。
`Turn_Signal_*` 在**亮相位为 1、灭相位为 0**（会跟着闪）。**App 要锁存约 1 秒**才能显示稳定箭头
（例：`lastLeft = left ? millis() : lastLeft; 显示 = millis()-lastLeft < 1000`）。
实测时序、样本帧（`00117160` 左亮 / `0012F2E0` 右亮）与全量 ID 统计见
[`../docs/POWERTRAIN_CAPTURE_20270102.md`](../docs/POWERTRAIN_CAPTURE_20270102.md)。

## 用法

```python
import cantools
db = cantools.database.load_file("dbc/vw_cross_golf_pq35_2011.dbc", strict=False)
msg = db.get_message_by_frame_id(0x531)
print(msg.decode(bytes.fromhex("00117160")))
# {'Turn_Signal_Left': 'on', 'Turn_Signal_Right': 'off', 'Blink_Phase': 'on',
#  'Turn_Signal_Left_Alt': 'on', 'Turn_Signal_Right_Alt': 'off'}
```

没有 cantools 时也可以直接按位取：

```python
def turn_state(data: bytes) -> str:
    if data[1] & 0x01:
        return "left"
    if data[1] & 0x02:
        return "right"
    return ""
```

`python tools/powertrain_capture_stats.py captures/20270102_powertrain_capture.csv`
可以复现分析摘要（仅用标准库，不需要 cantools）。

## 注意 / 已知问题

- 基础 `vw_pq.dbc` 不是按这台 2011 Cross Golf 标定的：多数信号没有验证过，
  个别信号解出的值超出物理范围（如 `BR1_Rad_kmh` 最大 327 km/h）。本次抓包中
  RPM（`0x280 Motordrehzahl`）、水温（`0x288 MO2_Kuehlm_T`）、油箱（`0x320 Tankinhalt`）
  等与实车相符。**未实车验证的信号不要直接用于车辆逻辑。**
- 基础 DBC 有历史遗留问题：`Slave_1` / `PSG_1` / `Gate_Komf_1` / `Fahrwerk_1` 存在信号重叠、
  一些 `CHECKSUM`/`COUNTER` 信号重名。**cantools 请用 `strict=False` 加载**
  （`cantools.database.load_file("...dbc", strict=False)`）——`strict=True` 会被这些基础问题挡住。
- 已按 2027-01-02 实测修正 5 条消息的 DLC（基础 DLC 与实际抓包帧长不符，不改 cantools decode 会报
  `Wrong data size`）：0x3D0 Lenkhilfe_1 2→6、0x5D0 Systeminfo_1 6→8、0x470 BSG_Kombi 5→8、
  0x2A0 Bremse_4 3→8、0x550 Airbag_2 2→8。每条已加 `CM_` 注释。
- 抓包中 67 个 ID 只有 18 个能在基础 DBC 里找到；其余 49 个（含 0x531）尚未识别。
- 未在 DBC 中写 `BA_` 周期属性；周期统计见分析文档的 ID 表。

## 验证

`cantools 46.0.0`（`strict=False`）：加载 87 条消息；19 个已观测 ID（18 个基础 + 0x531）全部 decode 成功；
0x531 的真实 1,233 帧解出 37 帧亮左 / 40 帧亮右（其余为灭相位）。

## 来源

- 基础 DBC：opendbc `vw_pq.dbc`（MIT），本仓库拷入于 2027-01-02。
- `0x531` 信号定义：本车抓包实测（2027-01-02，`captures/20270102_powertrain_capture.csv`）。
  网上也有 Golf 6 项目称 0x531 为 Turn Status：
  <https://github.com/jung-sungjae/can-cluster-gateway>。
