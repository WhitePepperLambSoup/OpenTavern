# usage: crash.ps1 <log.txt from the console> [tavern.elf of the same build]   Turns the addresses in a log into functions and lines.
param([Parameter(Mandatory)][string]$log, [string]$elf)
[Console]::OutputEncoding = [Text.Encoding]::UTF8
$work = "$(Split-Path $PSScriptRoot)\work\nx"
$lines = [IO.File]::ReadAllLines((Resolve-Path $log), [Text.Encoding]::UTF8)
$made = if ($lines[0] -match 'tavern (\w+ +\d+ \d+ [\d:]+),') { $Matches[1] }
if (-not $elf) {                                                 # the build that wrote the log: make_card.ps1 keeps every one that was handed out
    foreach ($f in @("$work\tavern.elf") + @(Get-ChildItem "$work\sent\*\tavern.elf" -ErrorAction SilentlyContinue | ForEach-Object FullName)) {
        if ((Test-Path $f) -and $made) {
            $day, $time = ($made -replace '^(.*) ([\d:]+)$', '$1|$2').Split('|')
            $t = [Text.Encoding]::GetEncoding(28591).GetString([IO.File]::ReadAllBytes($f))
            if ($t.Contains("tavern $day $time,")) { $elf = $f; break }
        }
    }
    if (-not $elf) { "no tavern.elf of the build '$made' found, its addresses would be wrong"; exit 1 }
}
"build $made, $elf"
$in = $false
foreach ($l in $lines) {
    if ($l -cmatch 'CRASH|STUCK') { $in = $true; "`n$l"; continue }
    if ($in -and $l -notmatch '^  ') { $in = $false }
    if (-not $in) { continue }
    if ($l -match '^\s+base ') { $kind = 'place' } elseif ($l -match '^\s+(callers|stack):') { $kind = $Matches[1] } else { $l; continue }
    $a = @([regex]::Matches($l, '\+([0-9a-f]{1,8})\b') | ForEach-Object { $v = [Convert]::ToInt64($_.Groups[1].Value, 16); if ($kind -eq 'place' -and $_.Index -lt $l.IndexOf('lr')) { $v } else { $v - 4 } } | Where-Object { $_ -gt 0 })
    "  ${kind}:"
    if ($a.Count) { docker run --rm -v "$(Split-Path (Resolve-Path $elf)):/e" devkitpro/devkita64:latest /opt/devkitpro/devkitA64/bin/aarch64-none-elf-addr2line -Cfpie /e/tavern.elf @($a | ForEach-Object { $_.ToString('x') }) | ForEach-Object { "    " + ($_ -replace '/src/src/', '' -replace 'std::__cxx11::basic_string<char, std::char_traits<char>, std::allocator<char> >', 'string') } }
}
