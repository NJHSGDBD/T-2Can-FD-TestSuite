# CAN B 单板台架验证方案（无端接）

日期：2026-12-23 · 板卡：LILYGO T-2Can-FD V1.0 · CAN B = ESP32-S3 TWAI（TX=GPIO7 / RX=GPIO6）

## 1. 适用场景与目标

- **单板台架自检**：CAN B 端子悬空，不接任何外部节点；板载 120Ω 端接 **RZ1 已去除，且不补**。
- 目标：**判定 CAN B 硬件链路是否健康**，而不是在无端接总线上硬测 500k。

## 2. 物理前提：为什么无端接不能硬测 500k

CAN 从显性回到隐性，靠端接电阻快速泄放 CANH–CANL 差分电压：

- 有 120Ω：τ = 120Ω × C总线 ≈ 几十 ns，边沿极快。
- 无端接：只剩收发器内部弱偏置（几十 kΩ）缓慢拉回，τ = R偏置 × C总线 ≈ **12–20µs**。

对应实测阈值（见 `TEST_RESULTS.md` 第 6 节精细扫描）：

| 位宽 | 速率 | 无端接结果 |
|---|---|---|
| ≥20µs | ≤50k | ✅ 全过 |
| 16µs | 62.5k | ⚠️ 临界 |
| ≤12.5µs | ≥80k | ❌ 仲裁丢失上万 |

**结论：500k 在"单板 + 悬空 + 无端接"下物理上不可能通过，与器件好坏无关。** 因此验证应落在无端接能支撑的速率段（≤50k）。

## 3. 验证方法（固件 `examples/fd_bench_health/fd_bench_health.ino`）

`TWAI_MODE_NO_ACK` + `self=1` 自发自收，CAN A 完全不初始化，无需对端：

1. **DC 引脚环回**（200 次）：TX 驱动高/低，RX 跟随 → 证明电气通路。
2. **低速持续自收**：25k 与 50k 各 **100 帧** → 证明 TWAI + MS4553S 电平转换 + TD501MCAN 收发器整条链路持续健康。
3. **500k 对照**（10 帧，预期失败）：凸显"缺端接带宽受限"而非器件损坏。
4. **判定**：DC 环回 + 两档低速全部 `rx_ok=满帧、错误计数全零` ⇒ `HEALTHY`。

## 4. 实测结果（2026-12-23，COM3）

原始串口：`docs/logs/fd_bench_health_serial.txt`

```text
DC_LOOPBACK tx_high=200/200 tx_low=200/200 rx_high=200/200 rx_low=200/200 -> PASS
[25k] frames=100 rx_ok=100 rx_bad=0 rx_missed=0 | state=RUNNING txerrcnt=0 rxerrcnt=0 buserr=0 arblost=0
[50k] frames=100 rx_ok=100 rx_bad=0 rx_missed=0 | state=RUNNING txerrcnt=0 rxerrcnt=0 buserr=0 arblost=0
[500k] frames=10 rx_ok=0 rx_bad=0 rx_missed=10 | state=RUNNING txerrcnt=0 rxerrcnt=135 buserr=19614 arblost=19614
CAN_B_BENCH_HEALTH=HEALTHY
```

| 项目 | 结果 |
|---|---|
| DC 环回 | ✅ PASS（200/200 ×4） |
| 25k ×100 帧 | ✅ 100/100，错误计数全零 |
| 50k ×100 帧 | ✅ 100/100，错误计数全零 |
| 500k 对照 | ❌ 0/10（无端接预期） |
| **总判定** | **HEALTHY** |

## 5. 结论

- **CAN B 硬件健康**：TWAI 控制器、MS4553S 电平转换、TD501MCAN 隔离收发器在低速下 200 帧零错误，无器件损坏证据。
- 之前的 500k 失败是**缺端接的台架假象**，不是故障；此前"硬件故障 / RMA"的判断在此前提下**不成立**。
- **无端接台架可用速率 ≤50k**；要在台架测 500k，必须给总线端接（见下）。

## 6. 如果将来需要台架 500k 验证（可选）

物理上必须有端接，二选一：

1. **免焊接**：在 CAN B 接线端子 **P1 的 2 脚(CANH_B)–3 脚(CANL_B)** 临时插/夹一个 **120Ω** 电阻（端子为 WJ15EDGVC-3.81 插拔式，无需动 RZ1）。
2. 接一个**带 120Ω 端接的对端 CAN 节点**，让总线有端接。

补端接后重跑 `fd_selftest_sweep`，500k 应变为 `rx_ok=10`、错误计数全零，即可一锤定音。

## 7. 复现步骤

```text
# 构建（工具链路径过长会触发 gcc CreateProcess 失败，需短路径 core dir：
#   把 pio-core  junction/ subst 到短路径，再设 PLATFORMIO_CORE_DIR 指向它）
pio run -c pio_bench_health.ini

# 烧录（esptool 4.5.1 用 write_flash 下划线；ESP32-S3 bootloader 在 0x0）
esptool.py --chip esp32s3 --port COM3 --baud 921600 --before default_reset --after hard_reset \
  write_flash -z 0x0 bootloader.bin 0x8000 partitions.bin 0x10000 firmware.bin

# 串口 115200 8N1，上电后约 6s 跑完，采集 ~10s 即可
```

固件 bin：`firmware/T-2Can-Fd_fd_bench_health_20261223_merged_0x0.bin`
