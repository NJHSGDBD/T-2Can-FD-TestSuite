# 安卓仪表盘 App —— 开发交接说明

> 给新会话用。读完这份就能直接开工，不需要翻之前的对话。
> 最后更新：2026-12-19（下文 BLE / 自动旋转 / 长按热区等旧描述已被 2027-01-02 的改动取代）
>
> **2027-01-02 更新**：BLE 全部移除，数据统一走 WiFi 热点 + TCP 帧流（见 `RECORDING.md`）。
> 「屏幕方向 / HUD 上下翻转」都移到了设置页「显示」：方向固定为设置里选的竖屏/横屏，
> 不再跟随手机传感器；右下角长按 1.5 s 的翻转热区已删掉。

---

## 一、这个东西要做成什么

一个**安卓车载仪表盘 App**，显示三样东西：

| 显示项 | 来源 |
|---|---|
| **车速**（大字）| 车上 CAN 报文的广播数据 |
| **转速**（环形表，带红线）| 同上 |
| **左右转向灯**（两个箭头，会闪）| 同上 |

车是**大众高尔夫 5/6（PQ35 平台）**。
数据由一块 **LILYGO T-2CAN-FD** 从 OBD 口的 6/14 脚被动监听 CAN 总线拿到。

**将来还要加**：打右转灯时，自动切到右侧盲区摄像头画面。
（那部分有单独方案，见 `BLINDSPOT-CAMERA-PLAN.md`，本阶段不做。）

---

## 二、数据怎么来（已接通）

### 现状

```
车上CAN → T-2CAN-FD（固件已写，BLE 也有）─┬→ USB 串口二进制流 → PC 解码器（已有）
                                          └→ BLE 8 字节包 @20Hz → App（已接，实测通）
```

**2026-12-20 更新：固件已经加了 BLE**（`t2can-fd/src/dash_ble.h`），
USB 抓包和 BLE 同时可用。

**2026-12-21 更新：App 侧 BLE 已实现并真机实测。**

| 项 | 结果 |
|---|---|
| 扫描 + 连接 `T2CAN-VW` | ✅ 3 秒内连上 |
| 订阅 `ffe1`（CCCD 0x2902）| ✅ `subscribed status=0 enabled=true` |
| 收包 | ✅ 20 Hz，8 字节 |
| 无 CAN 数据时 | ✅ 角标显示「等待数据」，数值显示 `--`（不假装车停着）|
| 蓝牙被关 | ✅ 角标变「请打开蓝牙」，数值继续显示 `--` |
| 蓝牙重开 | ✅ 自动重连（约 5 秒），无需手动操作 |

代码在 `app/src/main/java/com/example/dashboardprobe/ble/`：
`BleProtocol.kt`（纯解析，8 项单元测试）+ `BleDashboardClient.kt`（连接/重连状态机）。

### 没有假数据兜底（重要）

2026-12-21 起，App **只显示真实 BLE 数据**：

- 收不到数据 → 车速/转速显示 `--`，角标写清原因（搜索中 / 连接中 / 已连接·无数据）
- 原来的 `DemoDrive` 仿真源（以及它"连不上就退回演示"的兜底）**已删除**
- 理由：仪表盘上出现一个会动的假车速，比空着更危险

### 传输方案（固件已实现，App 侧待做）

**BLE**，理由是手机只有一个 USB-C 口，将来要留给摄像头。
完整协议（UUID / 连接流程 / 位定义 / 回退规则）见 **`t2can-fd/BLE-PROTOCOL.md`**。

**数据包设计（草案，可在实现时调整）**：

| 字节 | 内容 |
|---|---|
| 0–1 | 车速 ×100（uint16 小端）→ 0.01 km/h 分辨率 |
| 2–3 | 转速 ÷0.25（uint16 小端）→ 0.25 rpm 分辨率 |
| 4 | 标志位：bit0 左转、bit1 右转、bit2 双闪、bit3 数据有效 |
| 5 | 序号（检测丢包）|
| 6–7 | 预留 |

**发送频率 20 Hz**（50ms 一包）。

---

## 三、三个信号的准确定义（来自真实 DBC）

数据来自 `vw_pq.dbc`（源：commaai/opendbc），已下载在仓库里。

| 显示项 | 报文 ID | 信号名 | 位布局 | 换算 | 量程 |
|---|---|---|---|---|---|
| **车速** | `0x320 Kombi_1` | `Geschwindigkeit__Kombi_1_` | bit 25, 15 位, Intel | ×0.01 → km/h | 0–327.67 |
| **转速** | `0x280 Motor_1` | `Motordrehzahl` | bit 16, 16 位, Intel | ×0.25 → rpm | 0–16256 |
| **左转向灯** | `0x390 Gate_Komf_1` | `GK1_Blinker_li` | bit 34, 1 位 | 0/1 | — |
| **右转向灯** | `0x390 Gate_Komf_1` | `GK1_Blinker_re` | bit 35, 1 位 | 0/1 | — |

**做 UI 时的实际取值范围**：
- 车速：0–180 km/h 够用（表盘做到 200 或 240）
- 转速：怠速约 **800**，红线 **6500** 左右（表盘做到 8000）
- 转向灯：闪烁频率约 **1.5 Hz**

### 转向灯必须做迟滞处理

转向灯是 0/1 交替闪烁。**直接用这个信号控制画面切换，画面会跟着闪。**

规则：
- 检测到第一次亮 → 立刻显示
- **持续熄灭超过 1.5 秒** → 才关掉

---

## 四、开发环境（已经能编译，不要再装）

**这台机器上 Android 全套早就装好了。**

| 组件 | 位置 | 版本 |
|---|---|---|
| Android Studio | `D:\apps\Android\Android Studio` | 2024.3 |
| JDK（Studio 自带 JBR）| 同目录 `jbr` | OpenJDK **21.0.5** |
| Android SDK | `D:\apps\Android\SDK` | platforms 34、35 |
| build-tools | SDK 内 | 34.0.0 / 35.0.0 / 35.0.1 / 36.0.0 |
| adb | `SDK\platform-tools\adb.exe` | 1.0.41 |
| Gradle | `~\.gradle\wrapper\dists` | 8.10、**8.11.1** |

### 编译命令

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File android-app\build-probe.ps1
```

加上 `-Test` 会顺带跑单元测试：

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File android-app\build-probe.ps1 -Test
```

（本机没有装 `pwsh`，只有 Windows PowerShell 5.1，且默认执行策略禁止跑脚本。）

### 必须知道的坑（已规避，别改回去）

| 坑 | 说明 |
|---|---|
| **Gradle 必须用 8.11.1** | 缓存里有 8.10，AGP 8.9.2 要求 ≥8.11.1，选错直接报错 |
| **文件监视器会崩** | `Couldn't open current thread`，所以 `gradle.properties` 里有 `org.gradle.vfs.watch=false`，命令加 `--no-watch-fs` |
| **沙箱不许写工作区外** | `GRADLE_USER_HOME`、`ANDROID_USER_HOME` 都指到工程目录内；调试签名 `debug.keystore` 也放在工程里 |
| **PowerShell 5.1 读 UTF-8** | 无 BOM 的 UTF-8 会被当 ANSI，**`build-probe.ps1` 必须保持纯 ASCII**，否则语法报错 |
| **Kotlin 编译守护进程起不来** | 它要写 `%LOCALAPPDATA%\kotlin\daemon`，沙箱拒绝 → `Could not connect to Kotlin compile daemon`。`gradle.properties` 里设 `kotlin.compiler.execution.strategy=in-process` 规避（加 Compose 之后才会撞上）|

**代理**：`~/.gradle/gradle.properties` 指向 `127.0.0.1:7890`，Gradle 下载依赖要靠它。代理没开就会卡在下载。
注意 `GRADLE_USER_HOME` 被重定向后那个文件就不生效了，所以 `build-probe.ps1` 用 `GRADLE_OPTS` 把代理显式传给 Gradle JVM。

---

## 五、现有工程状态

`android-app/DashboardProbe/` —— **Compose 静态仪表盘已完成**（第 1 步）。

```
DashboardProbe/
├── settings.gradle.kts        仓库配置（google() / mavenCentral()）
├── build.gradle.kts           AGP 8.9.2 + Kotlin 2.0.21 + Compose 编译器插件
├── gradle.properties          vfs.watch=false、kotlin 进程内编译等
├── local.properties           sdk.dir = D:\apps\Android\SDK
├── debug.keystore             调试签名（从 ~/.android 复制）
├── .gitignore
└── app/
    ├── build.gradle.kts       compileSdk 35 / minSdk 26 / targetSdk 35 + Compose BOM
    └── src/main/
        ├── AndroidManifest.xml    不锁方向（跟随系统自动旋转）
        ├── res/values/themes.xml  黑底主题，避免启动白屏
        └── java/com/example/dashboardprobe/
            ├── MainActivity.kt        边到边显示 + 屏幕常亮 + 蓝牙权限 + HUD 系统栏
            ├── ble/
            │   ├── BleProtocol.kt        8 字节包解析（纯 Kotlin，可单测）
            │   └── BleDashboardClient.kt 扫描/连接/订阅/断线重连状态机
            └── ui/
                ├── DashboardRoot.kt    HUD 上下翻转入口（右下角长按 1.5 s）+ 状态持久化
                ├── DashboardScreen.kt  横竖屏自适应布局
                ├── SpeedReadout.kt     车速大字（按容器反算字号）
                ├── Tachometer.kt       转速环：弧 + 刻度 + 指针 + 红线 + 读数
                ├── TurnSignalArrow.kt  转向灯箭头（1.5 Hz 闪烁）
                ├── TurnSignalLatch.kt  转向灯迟滞（持续熄灭 1.5 s 才关）
                ├── DashboardState.kt   状态数据类 + 链路状态枚举
                ├── DashboardViewModel.kt  20 Hz 采样 BLE，产出 DashboardState
                └── DashboardTheme.kt   配色 + Material3 深色主题 + LocalHudMode
    └── src/test/java/com/example/dashboardprobe/ui/
        ├── ble/BleProtocolTest.kt  8 字节包解析 / 序号丢包（8 条）
        └── TurnSignalLatchTest.kt  迟滞逻辑（4 条）
```

**已验证**：`BUILD SUCCESSFUL`，产出 `app-debug.apk`（8.5 MB，Compose 后变大），包名 `com.example.dashboardprobe`。
在联想 Legion Y700 平板（TB320FC，2560×1600 @400dpi）上跑通，横竖屏都正常。

**依赖**：Compose BOM 2024.12.01（ui / foundation / material3）+ activity-compose 1.9.3 + lifecycle-viewmodel-ktx 2.8.7，测试用 junit 4.13.2。
首次构建约 3 分钟（下载依赖），之后 20 秒内。

---

## 六、下一步要做的（按顺序）

### 第 1 步：加 Compose，做静态仪表盘

**已完成**（2026-12-19）。效果截图：

- `android-app/screenshots/dashboard-landscape.png`
- `android-app/screenshots/dashboard-portrait.png`

> ⚠️ 这两张截图里的 128 km/h / 3200 rpm 来自当时的仿真源，**该仿真源已于 2026-12-21 删除**。
> 现在没有实时 BLE 数据时，界面显示 `--`，见 `screenshots/screenshot-no-data.png`。

做法：

- Compose BOM 2024.12.01 + ui / foundation / material3 + activity-compose，Kotlin 用 `org.jetbrains.kotlin.plugin.compose`
- 横屏：左转向灯 | 车速大字 | 转速环 | 右转向灯，按权重分宽
- 竖屏：车速在上，下面一行是 左转向灯 | 转速环 | 右转向灯
- 转速环用 Canvas 画：270° 轨道 + 6500–8000 红区 + 转速弧（青→琥珀→红）+ 刻度 + 指针 + 中心轴，
  数字读数放在底部 90° 缺口里（指针扫不到那里）
- 车速字号按容器宽度/高度反算，保证尽量占满屏高 1/3；数字用 `tnum` 等宽特性，动起来不抖
- 转向灯箭头 660 ms 呼吸式闪烁（暗相不压到全黑），亮侧琥珀色 + 辉光，灭侧只有灰色轮廓
- 方向不锁死：`AndroidManifest.xml` 里没有 `screenOrientation`，跟随系统自动旋转

### 第 2 步：假数据源（已于 2026-12-21 移除）

这一步当初是为了在没硬件时把 UI 和动画调出来，`DemoDrive` 是一个 42 秒循环的
"怠速 → 加速 → 巡航 → 打右灯 → 刹车 → 打左灯"纯函数场景。
**BLE 接通后已整体删除**（连同 6 条场景单测），现在 App 里没有任何假数据路径。

留个记录，万一以后要做演示模式可以照这个场景重写：

| 时间 | 内容 |
|---|---|
| 0–2.5 s | 怠速 800 rpm 等灯 |
| 2.5–9 s | 起步加速到 62 km/h（1→2→3 挡，转速会随换挡掉一下）|
| 9–15 s | 62 巡航 |
| 15–21 s | 打右转向灯，同时减速到 52 |
| 21–26 s | 刹车到停 |
| 26–28.5 s | 怠速 |
| 28.5–34 s | 打左转向灯，从静止起步到 32 |
| 34–37 s | 低速巡航，转向灯松开后 1.5 s 自动关 |
| 37–41 s | 刹车到停 |
| 41–42 s | 怠速，接回开头（接缝处连续）|

（当初的挡位模型：`转速 = 怠速 820 + 车速 × 挡位系数`，1–5 挡系数 110/62/34/24/19 rpm per km/h。）

### 第 3 步：接 BLE（已完成）

**固件侧已完成**（2026-12-20）：T-2CAN 广播 `T2CAN-VW`，service `0000ffe0-...`，
notify 特征值 `0000ffe1-...`，20 Hz 推 8 字节包。协议细节见 `t2can-fd/BLE-PROTOCOL.md`。

App 侧实现（2026-12-21）：

- `BleDashboardClient`：扫 `T2CAN-VW`（名字或 service UUID 匹配）→ 连 → 发现服务 →
  订阅 `ffe1`（CCCD）→ 断线自动重扫重连，断线间隔 3 s，扫描超时 20 s
- `BleProtocol`：解析 8 字节包，并按下发序号算丢包数；长度不足直接丢弃
- 权限：Android 12+ 要 `BLUETOOTH_SCAN` + `BLUETOOTH_CONNECT`（manifest 里
  `neverForLocation`），11 及以下要定位权限；被拒绝不崩，角标显示「需要蓝牙权限」
- 数据新鲜度：**超过 1 s 没有新包就当作断流**，不再拿旧值充数
- 转向灯仍走 `TurnSignalLatch`（持续熄灭 1.5 s 才关）
- 空状态：`dataValid=false` 或没有实时包 → 车速/转速显示 `--`
- **生命周期**：`onStart` → 继续扫描/重连，`onStop` → **立刻停扫并断开连接**
  （`BleDashboardClient.setForeground`）。后台不扫蓝牙，实测后台 CPU 0%、
  回前台 1–3 s 重连。仪表盘平时都在前台，这个取舍是值的

### 第 4 步：成品优化

- 屏幕常亮（`FLAG_KEEP_SCREEN_ON`）
- 沉浸式全屏、深色主题
- 大字号、高对比（白天阳光下要看得清）

---

## 七、UI 设计要求（车载场景）

| 要点 | 原因 |
|---|---|
| **手动方向** | 方向在设置页「显示」里选（竖屏 / 横屏）；App 不跟随系统自动旋转 |
| **大字号** | 开车时余光扫一眼要看清，车速字号至少占屏高 1/3 |
| **高对比** | 黑底 + 亮色数字 |
| **转速用环形/条形** | 数字转速不好读，要看"位置"|
| **转向灯用左右箭头 + 闪烁动画** | 跟真车一致 |
| **不显示小数** | 车速取整、转速取整到百位 |
| **红线标注** | 转速表标 6500+ 红区 |
| **深色主题** | 夜间不刺眼 |
| **HUD 模式** | 投到挡风玻璃/反射片时玻璃会把画面左右翻一次，App 要先翻一次抵消 |

### HUD 上下翻转（已实现，实车确认）

> **本车实测结论（2026-12-21）：只需要「上下翻转」，左右不用动。**

最初做成了"四选一"校准面板（正常 / 左右镜像 / 上下翻转 / 180°），上车试出来答案之后
按需求简化成两态，面板已移除：

- **入口**（2027-01-02 起）：设置页 →「显示」→ 画面「正常 / 上下翻转（HUD）」。
  原来右下角 160 dp 长按 1.5 s 的隐形热区已删掉，没任何隐藏手势。
- **屏幕方向也在设置里**：竖屏 / 横屏，App 不再跟随传感器自动旋转
  （`readOrientation`/`writeOrientation`，prefs 键 `orientation`）
- **上下翻转 = `scaleY = -1`**，只翻绘制
- **翻转时隐藏系统栏**（状态栏 + 导航栏，`WindowInsetsControllerCompat.hide`）。
  系统栏是系统画的、**不参与翻转**，不藏的话反射里会出现"倒着的表盘 + 正着的状态栏"。
  从屏幕边缘划一下还能临时唤出
- **翻转时提高对比度**（`LocalHudMode` 这一档）：`km/h`、`RPM`、刻度数字从 `#7E8899`
  提到 `#D5DEEC` 级别，刻度线和表盘轨道加粗约 30%，因为反射会把暗色和细线糊掉
- 状态存 `SharedPreferences`（`dashboard_display` / `mode` + `orientation`），退出重进都保持；
  老版本的 `mirrored` / `transform` 键会自动迁移到新键；旧的 HUD 翻转状态首次升级时迁移成横屏
- `AndroidManifest.xml` 给 Activity 加了 `configChanges="orientation|screenSize|…"`，
  切换方向不会重建 Activity
- 恢复默认：`adb shell pm clear com.example.dashboardprobe`
- 哪天要重新校准（换支架、换反射片），把 `DisplayMode` 加回 X 轴、
  或临时恢复四选一面板即可，改动只在 `DashboardRoot.kt`

---

## 八、仿真数据（PC 端已有工具，可参考格式）

仓库里已有 PC 端的完整链路，**App 里的假数据可以照它的场景来写**：

```powershell
cd vw-can-sniffer\t2can-fd\tools

# 生成 24 秒仿真驾驶：怠速→加速到60→巡航→右转打灯→刹车
python simulate_drive.py sim.log

# 解出转速和车速，看看数值范围
python dbc_decode.py ..\dbc\vw_pq.dbc sim.log --signal Motordrehzahl --signal Geschwindigkeit__Kombi_1_

# 看右转灯在 14–18 秒区间翻转
python dbc_decode.py ..\dbc\vw_pq.dbc sim.log --id 390 --signal GK1_Blinker_re
```

**实测输出**（可用来对 UI 的数值范围）：
```
(0.000000) 0x280 Motor_1   Motordrehzahl=820 U/min
(3.330000) 0x320 Kombi_1   Geschwindigkeit=13.3 km/h
(5.000000) 0x280 Motor_1   Motordrehzahl=1970 U/min
(14.010000) 0x390 Gate_Komf_1  GK1_Blinker_re=1
```

---

## 九、文件索引

| 文件 | 内容 |
|---|---|
| `android-app/SETUP.md` | **环境实测报告**（含四个坑的细节）|
| `android-app/PLAN.md` | 仪表盘整体方案（架构取舍、BLE 设计、UI 建议）|
| `android-app/BLINDSPOT-CAMERA-PLAN.md` | 盲区摄像头方案（后续阶段）|
| `android-app/CAMERA-SHORTLIST.md` | 摄像头候选对比 |
| `android-app/DashboardProbe/` | **当前工程** |
| `t2can-fd/dbc/vw_pq.dbc` | 大众 PQ35 CAN 数据库 |
| `t2can-fd/tools/simulate_drive.py` | PC 端仿真数据生成 |
| `t2can-fd/tools/dbc_decode.py` | PC 端信号解码 |
| `STATUS.md`（上一级目录）| 整个硬件项目进度 |

---

## 十、还没定的事

| 问题 | 影响 | 建议 |
|---|---|---|
| **BLE 还是 USB 分线器** | 决定 App 的数据来源 | 默认 BLE；若固件来不及就先 USB |
| **手机型号/屏幕** | 决定 UI 尺寸适配 | 待确认 |
| **只这台车用，还是通用** | 决定要不要做可配置信号表 | 先只做这台车 |
| **转向灯用 0x390 还是 0x320** | 两个都可能广播 | 等车上实测；App 侧两个都支持更好 |

---

## 十一、一句话总结

**UI 已完成、假数据在跑（怠速→加速→巡航→打灯→刹车循环），横竖屏都验证过。**
下一步就是：**给固件加 BLE → App 接 BLE → 把假数据源换掉。**
