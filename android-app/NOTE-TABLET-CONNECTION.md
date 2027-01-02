# 平板（Y700）连接说明 —— 给并行会话

> 写于 2026-12-21 23:00，来自另一个会话。
> 我这边一直在往这台平板上装 App、截图验证，先把手上的连接方式和坑记下来，
> 免得你重新摸索或者把设备状态改乱。

---

## 一、设备

| 项 | 值 |
|---|---|
| 型号 | 联想 Legion Y700（`TB320FC`）|
| 系统 | Android 15（SDK 35）|
| 屏幕 | 2560×1600 @ 400 dpi（物理 1600×2560）|
| 序列号 | `HA1VTF7H` |
| 连接方式 | **无线调试**（WiFi） |

## 二、连上它

```powershell
$adb = 'D:\apps\Android\SDK\platform-tools\adb.exe'
& $adb connect 192.168.31.15:38545        # 2026-12-21 22:58 实测有效
& $adb devices -l
```

**端口会变。** 平板重开无线调试、重启、或者 WiFi 重连之后，端口大概率换一个
（我这两天见过 35067 → 38545）。找当前端口有两个办法：

1. 平板「设置 → 系统 → 开发者选项 → **无线调试**」，页面上直接写 `IP 地址和端口`
2. `adb mdns services`，看 `_adb-tls-connect._tcp` 那一条：
   ```
   adb-HA1VTF7H-lJutNZ  _adb-tls-connect._tcp  192.168.31.15:38545
   ```
   注意里面可能同时有 `(2)` 后缀的**旧记录**，端口不一定都对，挨个试

连不上的三种典型情况：

| 现象 | 原因 | 处理 |
|---|---|---|
| `ping` 通，但 connect 报 **10061 拒绝** | 无线调试开关是关的 | 去平板上打开 |
| `ping` 不通 | 平板掉 WiFi / 被拿走 | 等它回来 |
| `adb devices` 显示 **offline** | adb server 状态坏了 | `adb kill-server` 后重连 |

> **本机 adb server 是短命的**：每条 pwsh 命令都是新进程，server 可能被回收。
> 连续操作前先 `adb start-server`；要长期连着，把 `adb -P 5037 nodaemon server` 挂后台任务里。

## 三、装 App / 截图

```powershell
$apk = 'C:\Users\jelly\Documents\deepseek-harness\default-workspace\vw-can-sniffer\android-app\DashboardProbe\app\build\outputs\apk\debug\app-debug.apk'
& $adb -s 192.168.31.15:38545 install -r $apk
& $adb -s 192.168.31.15:38545 shell am force-stop com.example.dashboardprobe
& $adb -s 192.168.31.15:38545 shell am start -n com.example.dashboardprobe/.MainActivity
```

截图**必须 `screencap` 到设备再 `pull`**，PowerShell 里 `>` 重定向会把 PNG 写坏：

```powershell
& $adb -s <dev> shell screencap -p /sdcard/x.png
& $adb -s <dev> pull /sdcard/x.png 'C:\...\x.png'
```

构建 App：`powershell.exe -NoProfile -ExecutionPolicy Bypass -File android-app\build-probe.ps1`

## 四、设备当前状态（别当成坏了）

App 装的是 2026-12-21 00:40 那版，偏好里存着：

```
mode = FLIPPED_VERTICAL
```

意思是它现在处于 **HUD 模式**：

- 画面**上下翻转**（`scaleY = -1`），对着挡风玻璃反射用
- **锁定横屏**（`requestedOrientation = SCREEN_ORIENTATION_LANDSCAPE`）
- **系统栏隐藏**

所以你在屏幕上看到的倒着的仪表盘是**故意的**，不是渲染错误。

切换 / 恢复：

- 长按屏幕**右下角** 1.5 秒 → 在 正常 / 上下翻转 之间切
- 或者 `adb shell pm clear com.example.dashboardprobe` → 回到正常显示、自动旋转

## 五、别动的东西

- **系统旋转设置**：别留下 `accelerometer_rotation=0`。我这边改过都恢复成
  `accelerometer_rotation=1`、`user_rotation=1`，你如果要改，记得同样还原。
- **别 `pm clear` 除非确实要重置**：那会把 HUD 校准（上下翻转）一起清掉，
  又要上车重新对一次。
- 平板可能随时被用户拿走（他要上车实测），**它掉线是正常的**，不是你操作坏了。

---

## 六、一句话

```powershell
& 'D:\apps\Android\SDK\platform-tools\adb.exe' connect 192.168.31.15:38545
```

连不上就去看平板上的「无线调试」页面，端口八成变了。
