# Builds the app for Android phones: work\android\tavern.apk, with the game's files inside.
# usage: build_android.ps1 -FreeType <folder with the sources of FreeType 2> [-Abi arm64-v8a,x86_64] [-Title name] [-Icon picture] [-Version 0.1.0] [-NoData]
# Needs the Android SDK with an NDK, its CMake, build-tools 35 and a platform of 34 or later, a JDK (Android Studio has one), and Python with Pillow.
# work\tavern_phone.pak is made by tools\pack_phone.py from work\tavern.pak. The .apk holds art and texts of the game: it is for your own devices, do not pass it on.
param([string]$FreeType = $env:FREETYPE, [string[]]$Abi = @('arm64-v8a'), [string]$Title = 'OpenTavern', [string]$Icon = "$PSScriptRoot\work\icon.jpg", [string]$Version = '0.1.0',
      [string]$Sdk, [string]$Java, [string]$Key, [string]$Out = "$PSScriptRoot\work\android\tavern.apk", [switch]$NoData)
$w = $PSScriptRoot; $o = "$w\work\android"
function Stop-Build($t) { Write-Host $t -ForegroundColor Red; exit 1 }
function Test-Step($t) { if ($LASTEXITCODE -ne 0) { Stop-Build "failed: $t" } }
function Get-Newest($d, $file) { Get-ChildItem $d -Directory -ErrorAction SilentlyContinue | Where-Object { Test-Path "$($_.FullName)\$file" } | Sort-Object { [version](($_.Name -replace '[^\d.]', '') + '.0') } | Select-Object -Last 1 -ExpandProperty FullName }
if (-not $Sdk) { $Sdk = @($env:ANDROID_HOME, $env:ANDROID_SDK_ROOT, "$env:LOCALAPPDATA\Android\Sdk") | Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1 }
if (-not $Java) { $Java = @("$env:ProgramFiles\Android\Android Studio\jbr", $env:JAVA_HOME) | Where-Object { $_ -and (Test-Path "$_\bin\javac.exe") } | Select-Object -First 1 }
if (-not $Sdk) { Stop-Build 'no Android SDK found, say where it is with -Sdk' }
if (-not $Java) { Stop-Build 'no JDK found, say where it is with -Java' }
if (-not $FreeType -or -not (Test-Path "$FreeType\src\base\ftbase.c")) { Stop-Build 'say with -FreeType where the sources of FreeType 2 are' }
$ndk = Get-Newest "$Sdk\ndk" 'build\cmake\android.toolchain.cmake'; $tools = Get-Newest "$Sdk\build-tools" 'aapt2.exe'; $cmake = Get-Newest "$Sdk\cmake" 'bin\cmake.exe'
$jar = (Get-Newest "$Sdk\platforms" 'android.jar') + '\android.jar'
foreach ($p in $ndk, $tools, $cmake) { if (-not $p) { Stop-Build 'the SDK lacks the NDK, the build-tools or CMake' } }
$env:JAVA_HOME = $Java; $env:PATH = "$Java\bin;$env:PATH"
New-Item -ItemType Directory -Force $o | Out-Null

foreach ($a in $Abi) {                                          # the program
    & "$cmake\bin\cmake.exe" -G Ninja "-DCMAKE_MAKE_PROGRAM=$cmake\bin\ninja.exe" "-DCMAKE_TOOLCHAIN_FILE=$ndk\build\cmake\android.toolchain.cmake" "-DANDROID_ABI=$a" -DANDROID_PLATFORM=android-26 -DANDROID_STL=c++_static -DCMAKE_BUILD_TYPE=None "-DFREETYPE=$($FreeType.Replace('\','/'))" -S "$w\android" -B "$o\$a" | Out-Null
    Test-Step "cmake for $a"
    & "$cmake\bin\cmake.exe" --build "$o\$a" | Select-Object -Last 25
    Test-Step "program for $a"
}
if (Test-Path "$o\apk") { Remove-Item "$o\apk" -Recurse -Force }
foreach ($a in $Abi) {
    New-Item -ItemType Directory -Force "$o\apk\lib\$a" | Out-Null
    & "$ndk\toolchains\llvm\prebuilt\windows-x86_64\bin\llvm-strip.exe" --strip-unneeded -o "$o\apk\lib\$a\libtavern.so" "$o\$a\libtavern.so"; Test-Step 'strip'
}
New-Item -ItemType Directory -Force "$o\classes" | Out-Null     # the Java half
& "$Java\bin\javac.exe" -nowarn -Xlint:-options -XDsuppressNotes -encoding UTF-8 -source 8 -target 8 -classpath $jar -d "$o\classes" "$w\android\java\io\github\opentavern\Main.java"; Test-Step 'javac'
$classes = @(Get-ChildItem "$o\classes" -Recurse -Filter *.class | ForEach-Object FullName)
& "$Java\bin\java.exe" -cp "$tools\lib\d8.jar" com.android.tools.r8.D8 --release --min-api 26 --lib $jar --output $o @classes; Test-Step 'd8'

if (Test-Path "$o\res") { Remove-Item "$o\res" -Recurse -Force }        # name and icon
New-Item -ItemType Directory -Force "$o\res\values", "$o\res\mipmap-anydpi-v26", "$o\res\mipmap-xxxhdpi" | Out-Null
$u = New-Object Text.UTF8Encoding $false
[IO.File]::WriteAllText("$o\res\values\name.xml", "<resources><string name=`"name`">$([Security.SecurityElement]::Escape($Title))</string></resources>", $u)
[IO.File]::WriteAllText("$o\res\mipmap-anydpi-v26\icon.xml", '<adaptive-icon xmlns:android="http://schemas.android.com/apk/res/android"><background android:drawable="@mipmap/back" /><foreground android:drawable="@mipmap/front" /></adaptive-icon>', $u)
$draw = @"
import os, sys
from PIL import Image, ImageDraw, ImageFilter
src, out = sys.argv[1:3]
if src and os.path.exists(src): im = Image.open(src).convert('RGB').resize((288, 288), Image.LANCZOS)
else:
    im = Image.new('RGB', (288, 288), (16, 48, 80)); d = ImageDraw.Draw(im)
    for k, c in ((110, (98, 200, 255)), (90, (16, 48, 80)), (60, (98, 200, 255))): d.regular_polygon((144, 144, k), 6, fill=c)
back = im.resize((432, 432), Image.BICUBIC).filter(ImageFilter.GaussianBlur(14))
front = Image.new('RGBA', (432, 432)); front.paste(im, (72, 72))
back.save(os.path.join(out, 'back.png')); front.save(os.path.join(out, 'front.png')); im.resize((192, 192), Image.LANCZOS).save(os.path.join(out, 'icon.png'))
"@
[IO.File]::WriteAllText("$o\icon.py", $draw, $u)
python "$o\icon.py" "$Icon" "$o\res\mipmap-xxxhdpi"; Test-Step 'icon'
& "$tools\aapt2.exe" compile --dir "$o\res" -o "$o\res.zip"; Test-Step 'aapt2 compile'
$n = $Version.Split('.'); $code = [int]$n[0] * 10000 + [int]$n[1] * 100 + [int]$n[2]
& "$tools\aapt2.exe" link -o "$o\base.apk" -I $jar --manifest "$w\android\AndroidManifest.xml" --version-name $Version --version-code $code --replace-version "$o\res.zip"; Test-Step 'aapt2 link'

$data = @()                                                     # the game's files
if (-not $NoData) {
    foreach ($p in @('tavern.pak', 'tavern_phone.pak'), @('tavern.rules', 'tavern.rules'), @('brain.net', 'brain.net')) {
        if (Test-Path "$w\work\$($p[1])") { $data += "$($p[0])=$w\work\$($p[1])" } elseif ($p[0] -eq 'brain.net') { Write-Host 'without work\brain.net: the computer players go by the written rules' } else { Stop-Build "work\$($p[1]) is missing" }
    }
}
python "$w\tools\apk.py" "$o\base.apk" "$o\classes.dex" "$o\apk" "$o\loose.apk" @data; Test-Step 'apk.py'
& "$tools\zipalign.exe" -f -P 16 4 "$o\loose.apk" "$o\aligned.apk"; Test-Step 'zipalign'
Remove-Item "$o\loose.apk"
if (-not $Key) {                                                # the key all Android tools use for trying things out; an app signed with another one does not replace this one
    $Key = "$env:USERPROFILE\.android\debug.keystore"
    if (-not (Test-Path $Key)) { New-Item -ItemType Directory -Force (Split-Path $Key) | Out-Null; & "$Java\bin\keytool.exe" -genkeypair -keystore $Key -storepass android -keypass android -alias androiddebugkey -keyalg RSA -keysize 2048 -validity 10000 -dname 'CN=Android Debug,O=Android,C=US'; Test-Step 'key' }
}
& "$Java\bin\java.exe" -jar "$tools\lib\apksigner.jar" sign --ks $Key --ks-pass pass:android --ks-key-alias androiddebugkey --v4-signing-enabled false --out $Out "$o\aligned.apk"; Test-Step 'signing'
Remove-Item "$o\aligned.apk"
"{0}: {1:N0} bytes" -f $Out, (Get-Item $Out).Length
