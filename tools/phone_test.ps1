# Drives the app on an emulator or a phone for checks.
# usage: phone_test.ps1 <name> "<args for the game, or stay: as it is running>" <step> ...   steps: 12 (wait so many seconds), tap:x,y, hold:x,y, drag:x,y,x,y, key:4, shot, home, front, kill, log
param([Parameter(Mandatory)][string]$Name, [string]$GameArgs, [Parameter(ValueFromRemainingArguments)][string[]]$Steps)
$w = Split-Path $PSScriptRoot; $s = "$w\work\shots"; New-Item -ItemType Directory -Force $s | Out-Null
$adb = if ($env:ADB) { $env:ADB } else { "$env:LOCALAPPDATA\Android\Sdk\platform-tools\adb.exe" }
$app = 'io.github.opentavern'
& $adb logcat -c
if ($GameArgs -ne 'stay') { & $adb shell am force-stop $app; & $adb shell "am start -n $app/.Main --es args '$GameArgs'" | Out-Null }
$n = 0
foreach ($q in $Steps) {
    $k, $v = $q -split ':', 2
    if ($v) { $v = $v -replace ',', ' ' }
    switch ($k) {
        'tap' { & $adb shell "input tap $v" }
        'hold' { $p = $v -split ' '; & $adb shell "input swipe $($p[0]) $($p[1]) $($p[0]) $($p[1]) 900" }
        'drag' { & $adb shell "input swipe $v 400" }
        'key' { & $adb shell "input keyevent $v" }
        'home' { & $adb shell 'input keyevent 3' }
        'front' { & $adb shell "am start -n $app/.Main" | Out-Null }
        'kill' { & $adb shell am force-stop $app }
        'shot' { $n++; & $adb shell 'screencap -p /data/local/tmp/t.png'; & $adb pull /data/local/tmp/t.png "$s\${Name}_$n.png" 2>&1 | Out-Null; "picture ${Name}_$n" }
        'log' { & $adb logcat -d -v raw -s tavern:* AndroidRuntime:E }
        default { Start-Sleep -Milliseconds ([int]([double]$k * 1000)) }
    }
}
