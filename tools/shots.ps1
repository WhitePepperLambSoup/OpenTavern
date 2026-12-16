# usage: shots.ps1 <name> <options for tavern.exe ...>   Unattended pictures, saved as work\shots\<name>_<second>.png
$w = Split-Path $PSScriptRoot; $o = "$w\work\shots"; $name = $args[0]
$rest = @($args[1..($args.Count - 1)] | ForEach-Object { if ("$_" -match '^\d+$') { "shot=${_}:$o\${name}_$_.bmp" } else { "$_" } })
New-Item -ItemType Directory -Force $o | Out-Null
& "$w\work\tavern.exe" "$w\work" "$w\src" 1=0001 2=0001 3=0002 4=0002 5=0001 6=0001 7=0001 @rest
"exit $LASTEXITCODE"
python -W ignore -c "import sys,glob,os
from PIL import Image
for f in glob.glob(sys.argv[1]): Image.open(f).convert('RGB').save(f[:-3]+'png'); os.remove(f)" "$o\${name}_*.bmp"
