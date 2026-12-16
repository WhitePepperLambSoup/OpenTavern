# Builds the PC version: work\tavern.exe (the game), work\test_run.exe (rules only, no picture) and work\arena.exe (computer players among themselves)
# usage: build_pc.ps1 [-freetype <folder with ft2build.h>]   without it: include\freetype2 next to the compiler
param([string]$freetype)
$w = $PSScriptRoot
if (-not $freetype) { $freetype = Join-Path (Split-Path (Split-Path (Get-Command g++).Source)) 'include\freetype2' }
New-Item -ItemType Directory -Force "$w\work" | Out-Null
$all = 'galaxy','host','host_data','battle','battle_fx','brain' | ForEach-Object { "$w\src\$_.cpp" }
$gui = 'scene','render','ui','sound','game','main_pc' | ForEach-Object { "$w\src\$_.cpp" }
g++ -std=c++17 -O2 -w -static -o "$w\work\test_run.exe" @all "$w\src\test_run.cpp"
if ($LASTEXITCODE -ne 0) { exit 1 }
g++ -std=c++17 -O2 -w -static -o "$w\work\arena.exe" @all "$w\src\arena.cpp"
if ($LASTEXITCODE -ne 0) { exit 1 }
g++ -std=c++17 -O2 -w -static -I "$freetype" -o "$w\work\tavern.exe" @all @gui -lfreetype -lharfbuzz -lpng -lbz2 -lz -lfreetype -lopengl32 -lgdi32 -lwinmm -luser32 -lusp10 -lrpcrt4 -ldwrite
exit $LASTEXITCODE
