# Build DashboardProbe from the command line, working around this machine's sandbox.
#
#   powershell.exe -NoProfile -ExecutionPolicy Bypass -File android-app\build-probe.ps1
#   powershell.exe -NoProfile -ExecutionPolicy Bypass -File android-app\build-probe.ps1 -Test
#
# Notes:
#  - The sandbox only allows writes inside the workspace, so GRADLE_USER_HOME and
#    ANDROID_USER_HOME are redirected into the project directory.
#  - Gradle's file watcher crashes here ("Couldn't open current thread"), hence
#    --no-watch-fs.
#  - Gradle prints normal notices to stderr; running it through cmd /c avoids
#    PowerShell turning those into terminating errors.
#  - Keep this file ASCII-only: Windows PowerShell 5.1 reads BOM-less files as ANSI.

param([switch]$Test)

$ErrorActionPreference = 'Stop'

$proj = Join-Path $PSScriptRoot 'DashboardProbe'
if (-not (Test-Path $proj)) { throw "project dir not found: $proj" }

# AGP 8.9.x requires Gradle >= 8.11.1, so pin the exact version rather than
# taking whichever cached distribution sorts first.
$gradleVer = '8.11.1'
$gradle = Get-ChildItem "$env:USERPROFILE\.gradle\wrapper\dists" -Recurse -Filter 'gradle.bat' -ErrorAction SilentlyContinue |
    Where-Object { $_.FullName -match "gradle-$([regex]::Escape($gradleVer))\\bin\\gradle\.bat$" } |
    Select-Object -First 1 -ExpandProperty FullName
if (-not $gradle) { throw "Gradle $gradleVer not found; use Android Studio instead" }

$javaHome = 'D:\apps\Android\Android Studio\jbr'
$sdk      = 'D:\apps\Android\SDK'
foreach ($p in @($javaHome, $sdk)) { if (-not (Test-Path $p)) { throw "path not found: $p" } }

$env:JAVA_HOME         = $javaHome
$env:ANDROID_HOME      = $sdk
$env:ANDROID_SDK_ROOT  = $sdk
$env:GRADLE_USER_HOME  = Join-Path $proj '.gradle-home'
$env:ANDROID_USER_HOME = Join-Path $proj '.android-home'

# Dependency downloads need the local HTTP proxy configured in ~/.gradle/gradle.properties.
# That file is ignored because GRADLE_USER_HOME points into the project, so pass the
# proxy to the Gradle JVM explicitly.
$proxy = ' -Dhttp.proxyHost=127.0.0.1 -Dhttp.proxyPort=7890 -Dhttps.proxyHost=127.0.0.1 -Dhttps.proxyPort=7890'
$env:GRADLE_OPTS = "$($env:GRADLE_OPTS)$proxy".Trim()

Write-Host "Gradle : $gradle"
Write-Host "JDK    : $javaHome"
Write-Host "SDK    : $sdk"
Write-Host ''

$log = Join-Path $proj 'build.log'
if (Test-Path $log) { Remove-Item $log -Force }
$tasks = 'assembleDebug'
if ($Test) { $tasks = 'assembleDebug testDebugUnitTest' }
$cmd = '"{0}" -p "{1}" --no-daemon --no-watch-fs {3} > "{2}" 2>&1' -f $gradle, $proj, $log, $tasks
cmd /c $cmd
$code = $LASTEXITCODE

if (Test-Path $log) { Get-Content $log -Tail 12 | ForEach-Object { Write-Host $_ } }
if ($code -ne 0) { throw "build failed (exit $code) - see $log" }

if ($Test) {
    $results = Join-Path $proj 'app\build\test-results\testDebugUnitTest'
    if (Test-Path $results) {
        Write-Host ''
        Get-ChildItem $results -Filter '*.xml' | ForEach-Object {
            $xml = Get-Content $_.FullName -Raw
            $m = [regex]::Match($xml, '<testsuite name="([^"]+)" tests="(\d+)" skipped="(\d+)" failures="(\d+)" errors="(\d+)"')
            if ($m.Success) {
                Write-Host ("Test {0}: {1} tests, {2} failures, {3} errors" -f $m.Groups[1].Value, $m.Groups[2].Value, $m.Groups[4].Value, $m.Groups[5].Value)
            }
        }
    }
}

$apk = Join-Path $proj 'app\build\outputs\apk\debug\app-debug.apk'
if (Test-Path $apk) {
    Write-Host ''
    Write-Host ("APK: {0} ({1:N1} KB)" -f $apk, ((Get-Item $apk).Length / 1KB))
} else {
    throw "APK not produced"
}
