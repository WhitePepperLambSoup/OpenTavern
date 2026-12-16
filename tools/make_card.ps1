# usage: make_card.ps1 <target folder or drive> [pack]   Puts switch\tavern\ together, ready for the card. Saved games and logs that are there stay.
param([Parameter(Mandatory)][string]$target, [string]$pack)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot; $work = "$root\work"; $out = Join-Path $target 'switch\tavern'
if (-not $pack) { $pack = Get-ChildItem "$work\tavern.pak", "$work\tavern_new.pak" -ErrorAction SilentlyContinue | Sort-Object LastWriteTime | Select-Object -Last 1 | ForEach-Object FullName }
$from = [ordered]@{ 'tavern.nro' = "$work\nx\tavern.nro"; 'tavern.rules' = "$work\tavern.rules"; 'tavern.pak' = $pack }
if (Test-Path "$work\brain.net") { $from['brain.net'] = "$work\brain.net" } else { Write-Warning 'no work\brain.net: the computer players follow the written rules' }
foreach ($k in $from.Keys) { if (-not $from[$k] -or -not (Test-Path $from[$k])) { throw "$k is missing: $($from[$k])" } }
$nro = Get-Item $from['tavern.nro']
$late = Get-ChildItem "$root\src\*" -Include *.cpp, *.h, *.inc | Where-Object { $_.Name -ne 'main_pc.cpp' -and $_.LastWriteTime -gt $nro.LastWriteTime }
if ($late) { Write-Warning "changed after tavern.nro was built: $($late.Name -join ', ')" }
New-Item -ItemType Directory -Force $out | Out-Null
foreach ($k in $from.Keys) {
    $s = Get-Item $from[$k]; $d = Join-Path $out $k
    Copy-Item $s.FullName $d -Force
    if ((Get-FileHash $s.FullName).Hash -ne (Get-FileHash $d).Hash) { throw "$k did not arrive whole" }
    '{0,-14}{1,8:n1} MB' -f $k, ($s.Length / 1MB)
}
[IO.File]::WriteAllText((Join-Path $out '说明.txt'), @"
OpenTavern Switch 版

【复制】
把 switch 文件夹整个复制到存储卡的根目录（提示合并时选“是”）。
复制后应有：switch\tavern\tavern.nro、tavern.pak、tavern.rules、brain.net。

【启动】
1. 在主屏幕上按住 R 键不放，同时打开任意一个游戏，直到出现自制程序菜单。
2. 选择“OpenTavern”，按 A。
不要从相册进入自制程序菜单：那样系统只给很少的内存，程序会提示内存不足。
载入需要一段时间，进度条走完后自动开始。

【触屏】
轻触：点选、确认        长按：查看说明
拖动：移动镜头          双指：缩放

【按键】
左摇杆  移动光标        十字键  跳到下一个目标
右摇杆  移动镜头        按下右摇杆  缩放
A  点选、确认           B  取消、关闭
X  购买 / 上场          Y  暂存
ZL 出售                 ZR 升级卡牌
R  刷新酒馆             L  升级酒馆
＋ 准备就绪             － 锁定酒馆
按住左摇杆  显示按键说明
同时按住 ＋ 和 － 一秒多  退出游戏
右上角的 ≡ 按钮  按键说明、重新开始一局、电脑水平（高手 / 普通）、退出游戏

【一局结束之后】
被淘汰或者获胜后，先看地图自己的结算窗口，点“离开”会显示全部玩家的排名，
然后可以选“再来一局”“继续观看”或“退出游戏”。

【出问题时请带回这些文件】
switch\tavern\log.txt          最近一次运行的记录
switch\tavern\log_before.txt   再上一次的记录（如果有）
switch\tavern\log_crash.txt    出错那一次的记录（如果有）
如果出现过系统的错误画面，再加上 atmosphere\crash_reports 里时间最新的文件。
出错之后可以照常再次启动，出错的记录会保留下来。

记录和解锁内容保存在 switch\tavern\save，更新时不要删除。
"@.Replace("`r", '').Replace("`n", "`r`n"), (New-Object Text.UTF8Encoding $true))
$keep = "$work\nx\sent\$($nro.LastWriteTime.ToString('yyyyMMdd_HHmm'))"            # crash.ps1 needs the program with its names to read a log of this build
New-Item -ItemType Directory -Force $keep | Out-Null
Copy-Item "$work\nx\tavern.elf" $keep -Force
"ready: $out"
