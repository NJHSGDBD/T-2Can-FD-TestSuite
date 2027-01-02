# Android 开发环境 —— 实测结果

> 结论：**本机环境已经可用**，不需要再装 Android Studio / SDK / JDK。
> 下面全部是实测数据（2026-12-19）。

---

## 一、已经装好的东西（都是现成的）

| 组件 | 位置 | 版本 |
|---|---|---|
| **Android Studio** | `D:\apps\Android\Android Studio` | AI-243.24978.46（2024.3）|
| **JDK**（Studio 自带 JBR）| `D:\apps\Android\Android Studio\jbr` | **OpenJDK 21.0.5** |
| **Android SDK** | `D:\apps\Android\SDK` | — |
| **platforms** | SDK 内 | android-34、android-35 |
| **build-tools** | SDK 内 | 34.0.0 / 35.0.0 / 35.0.1 / 36.0.0 |
| **platform-tools (adb)** | SDK 内 | 1.0.41 (35.0.2) |
| **模拟器 + 系统镜像** | SDK 内 | ✅ |
| **Gradle** | `~\.gradle\wrapper\dists` | 8.10、8.11.1（已解压）|
| **SDK 授权** | `SDK\licenses` | `android-sdk-license` ✅ |

**没装 cmdline-tools（sdkmanager）**，但不影响编译。需要装 SDK 组件时用 Studio 的 SDK Manager。

---

## 二、实测：能编译出 APK

试编译工程：`android-app/DashboardProbe/`（零第三方依赖的最小工程）

```
BUILD SUCCESSFUL in 41s
产物：app/build/outputs/apk/debug/app-debug.apk  (795.5 KB)
```

APK 校验：

```
package: name='com.example.dashboardprobe' versionCode='1'
minSdkVersion:'26'  targetSdkVersion:'35'  compileSdkVersion:'35'
launchable-activity: com.example.dashboardprobe.MainActivity
```

**工具链完全可用。**

---

## 三、本机两个特殊配置（重要）

### ① Gradle 走本地代理

`%USERPROFILE%\.gradle\gradle.properties` 里有：

```properties
systemProp.http.proxyHost=127.0.0.1
systemProp.http.proxyPort=7890
systemProp.https.proxyHost=127.0.0.1
systemProp.https.proxyPort=7890
```

**实测 127.0.0.1:7890 正在监听**，所以下载 AGP/Kotlin 正常。

**如果哪天构建卡在下载**：先确认代理软件（Clash 之类）在运行。

### ② 调试签名必须放在工程内

默认 AGP 会把调试签名写到 `%USERPROFILE%\.android\debug.keystore`。
**本机沙箱不允许写工作区外的路径**，所以工程里显式指定了工程内的 keystore。

`DashboardProbe/debug.keystore` 是从 `~/.android/debug.keystore` 复制来的。

**这只影响命令行自动化构建**；在 Android Studio 里点 Run 不受影响。

---

## 四、怎么编译

### 方式 A：Android Studio（日常开发用这个）

1. 打开 Android Studio
2. `File → Open` 选 `vw-can-sniffer\android-app\DashboardProbe`
3. 等 Gradle Sync 完成（首次会下载依赖）
4. 接手机或开模拟器，点 ▶ Run

**Studio 自己知道 SDK 在哪**（装在 `D:\apps\Android`），不用配 `JAVA_HOME`。

### 方式 B：命令行

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File android-app\build-probe.ps1
```

脚本会自动设好 `JAVA_HOME` / `ANDROID_HOME` / `GRADLE_USER_HOME`。

> 这台机器上**没有装 `pwsh`**（PowerShell 7），只有系统自带的 Windows PowerShell 5.1，
> 而且执行策略默认禁止运行脚本，所以必须带 `-ExecutionPolicy Bypass`。

---

## 五、装到手机上

```powershell
$adb = "D:\apps\Android\SDK\platform-tools\adb.exe"
& $adb devices
& $adb install -r <path>\app-debug.apk
```

**实测现在可以走无线调试**（平板是联想 Legion Y700，TB320FC）：

```powershell
& $adb pair 192.168.31.15:<配对端口> <六位配对码>
& $adb connect 192.168.31.15:<连接端口>
& $adb devices
```

平板上的「无线调试 → 使用配对码配对设备」弹窗里就有配对端口和配对码；
连接端口会变，敲 `adb mdns services` 能看到 `_adb-tls-connect._tcp` 那一条。

> 注意：`adb` 服务端在本机是**短命**的——每条命令结束后 adb server 可能被回收。
> 如果要连续调试，把一个 `adb -P 5037 nodaemon server` 挂在后台任务里。

> 开 USB 调试：设置 → 关于手机 → 连点「版本号」7 次 → 开发者选项 → USB 调试

---

## 六、已知无害的警告

| 现象 | 说明 |
|---|---|
| `Using fallback strategy: Compile without Kotlin daemon` | Kotlin 守护进程起不来，退化成本地编译，**结果一样**，只慢一点 |
| `NO-SOURCE` 任务 | 没有对应源码，正常跳过 |
| 首次构建 6 分钟 | 下载 AGP/Kotlin 依赖；之后 40 秒内 |

### 实际踩到的坑（已在工程里规避）

| 坑 | 现象 | 解决 |
|---|---|---|
| **Gradle 版本** | 缓存里有 8.10 和 8.11.1，脚本先抓到 8.10 → `Minimum supported Gradle version is 8.11.1` | 脚本**固定用 8.11.1**（AGP 8.9.x 硬性要求）|
| **文件监视器崩溃** | `Couldn't open current thread, error = 5`，把退出码变 1 | `gradle.properties` 加 `org.gradle.vfs.watch=false`，并传 `--no-watch-fs` |
| **PowerShell 误判 stderr** | Gradle 正常提示写到 stderr，被当成致命错误 | 用 `cmd /c` 调用，输出重定向到 `build.log` |
| **Kotlin 编译守护进程** | `java.nio.file.AccessDeniedException: ...\AppData\Local\kotlin\daemon\*.tmp`，紧接着 `Could not connect to Kotlin compile daemon`，加 Compose 之后才会暴露 | `gradle.properties` 加 `kotlin.compiler.execution.strategy=in-process`（在 Gradle 进程内编译）|
| **脚本不能直接执行** | `pwsh : 无法将"pwsh"项识别为...`，或 `未对文件进行数字签名` | 用 `powershell.exe -NoProfile -ExecutionPolicy Bypass -File ...` |

另外：**Compose 依赖要走代理下载**。`GRADLE_USER_HOME` 被重定向到工程里之后，
`~/.gradle/gradle.properties` 里的代理配置就不生效了，所以 `build-probe.ps1`
用 `GRADLE_OPTS` 显式把 `127.0.0.1:7890` 传给 Gradle JVM。

另外：`build-probe.ps1` **必须保持纯 ASCII**——Windows PowerShell 5.1 会把无 BOM 的 UTF-8 当 ANSI 读，中文注释会让语法解析出错。

---

## 七、下一步

环境已就绪，第 1、2 步已完成（Compose 仪表盘 + 20 Hz 假数据源），见 `APP-BRIEF.md` 第六节。
单元测试随 `build-probe.ps1 -Test` 一起跑。

接下来：

1. 给固件加 **BLE** 输出（数据包格式见 `APP-BRIEF.md` 第二节）
2. App 侧搭 **BLE 客户端**（扫 T-2CAN、订阅 notify、解析 8 字节包）
3. 断线重连 + UI 显示「等待连接」

详见 `android-app/PLAN.md`。
