# OpenTavern

[English](README.md)

OpenTavern 是一个从零写起的运行程序，兼容《星际争霸 II》游戏大厅地图“星际酒馆”。它读取你自己电脑上的那份地图，可以在 Windows 窗口里玩，也可以在能运行自制程序的 Nintendo Switch 或者安卓手机上玩。程序包括 Galaxy 脚本的编译器和虚拟机、脚本所调用的各种函数、按游戏数据文件计算的战斗模拟、OpenGL 画面、声音，以及鼠标、触屏和手柄操作。

| | |
|---|---|
| ![选择角色](docs/heroes.jpg) | ![酒馆里的卡牌](docs/tavern.jpg) |
| ![开战之前的两支军队](docs/armies.jpg) | ![后期大战](docs/battle.jpg) |

以上是 PC 版的截图，分辨率与 Switch 相同（1280x720）。画面里的美术来自游戏和地图，版权归各自的权利人所有，见 [NOTICE.md](NOTICE.md)。

这是一个非商业的个人爱好项目，与暴雪娱乐、地图作者和任天堂都没有关系，也没有得到他们的认可或支持。

- **这里不含任何游戏内容。** 除了上面四张截图，仓库和发布文件里都没有模型、图片、声音、文本、数据表、脚本或地图文件。你需要有自己合法取得的《星际争霸 II》和这张地图，所有内容都在你自己的电脑上从中读取，并只留在你手里。请不要把工具生成的文件传给别人。
- 代码是独立编写的，不含暴雪或地图作者的代码和素材。需要用到地图函数、卡牌、单位和数据条目的地方，代码会直接写出它们的名字。项目所有者读过地图脚本和游戏数据文件，也用自己的录像对照过程序的表现。
- 程序不连接战网，也不绕过战网的任何登录或授权检查。

感谢“星际酒馆”的作者们。游戏是他们做的，正因为它好玩才有了这个项目。如果你喜欢，请到原平台去玩、去支持。

**权利人：** 如果这里有任何内容涉及你的权利，请开一个 [GitHub Issue](../../issues) 联系，我会处理。另见 [NOTICE.md](NOTICE.md)。

## 目前状态

版本 0.1.0，仍在开发中，会有不少毛病。

已经可以：

- 直接运行地图自己的脚本，不作改动：酒馆、卡牌、升级、回合、对手、名次都有，解锁内容保存在本地。
- 和七个电脑玩家打完整局。可以用本项目自带的电脑玩家代替地图原来的购物逻辑（可选，见下文）。
- 战斗：按地图用到的武器、技能、行为和效果计算。拿原版游戏里录下的 534 场战斗，用同样的单位重打一遍，约 85% 的场次胜方相同。做这个对比的工具含有地图脚本的片段，所以没有放进仓库。
- 已用 0.1.0 版在真机 Switch 上打完过一整局。之后的改动见[更新记录](CHANGELOG.md)。
- 一局结束后显示排名，可以直接再来一局，不用退出程序。
- 安卓版已经能在模拟器里打完整局，还没有在真机上试过。

还不行，或者不够好：

- 上面那些战斗里约有 15% 胜方不同。大量单位挤在一起时的移动和选目标只是近似，有些技能和效果做了简化或还没有做。
- Switch 上的速度（0.1.0 版）：前期约 55 帧，后期大战只有 8 到 12 帧。之后已经减轻了绘图负担，但还没有在真机上测过。
- 没有联机，只能一个人和电脑玩。
- 画面和原版不完全一样：光照、粒子和部分特效做了简化。
- 只支持简体中文文本。地图版本和开发时所用的不同时，可能需要修改才能运行。

## 需要准备

- Windows（在 Windows 11 上开发），装有带简体中文文本的《星际争霸 II》。
- 这张地图：在《星际争霸 II》里玩过一次就会下载到本机，并且 `文档\StarCraft II` 里要有一份它的录像。工具靠录像判断缓存里哪些文件属于这张地图。
- Python 3，装好 `numpy` 和 `Pillow`；`ffmpeg` 要在 `PATH` 里。
- 编译 PC 版：g++（MinGW-w64），以及 freetype、harfbuzz、libpng、bzip2、zlib 的静态库。我用的是 Strawberry Perl 自带的 g++ 13.2，这些库它都有。显卡驱动要支持 OpenGL 3.3。
- 编译安卓版：Android SDK（包括 NDK、CMake、build-tools 35 和 34 以上的 platform）、JDK（Android Studio 自带）、FreeType 2 的源代码，以及 Python 包 `astc-encoder-py`。手机要求安卓 8.0 以上、64 位 ARM 处理器，支持 OpenGL ES 3.0 和 ASTC 贴图。
- 编译 Switch 版：Docker 和镜像 `devkitpro/devkita64`，以及一台能运行自制程序的主机。

## 编译

PC 版，在 PowerShell 里运行：

```powershell
.\build_pc.ps1                             # 或者加上 -freetype <ft2build.h 所在的文件夹>
```

得到 `work\tavern.exe`（游戏本体），以及不带画面的 `work\test_run.exe` 和 `work\arena.exe`。

Switch 版：

```
docker run --rm -v "<本项目文件夹>:/src" devkitpro/devkita64 bash /src/build_nx.sh
```

得到 `work/nx/tavern.nro`。可以用 `-e` 设置 `TITLE`、`AUTHOR` 和 `ICON`；不设置时，程序名为 OpenTavern，图标用 libnx 的默认图标。

安卓版，先按下文生成本地文件，再在 PowerShell 里运行：

```powershell
python tools\pack_phone.py work\tavern.pak work\tavern_phone.pak
.\build_android.ps1 -FreeType <FreeType 2 源代码文件夹>      # 还可以加 -Title、-Icon；给模拟器用时加 -Abi x86_64
```

得到 `work\android\tavern.apk`，约 510 MB，里面带有游戏文件，只供自己的设备使用，请不要传给别人。

## 没有《星际争霸 II》也能试

`demo/` 里有一个小例子，单位、数值和脚本都是自编的，用来检查脚本编译器、虚拟机和战斗模拟，不需要游戏，也不需要任何库。在项目文件夹里运行（Linux，或者装有 MinGW 的 Windows）：

```sh
mkdir work
g++ -std=c++17 -O2 -w -pthread -o work/demo demo/demo.cpp src/galaxy.cpp src/host.cpp src/host_data.cpp src/battle.cpp src/battle_fx.cpp
work/demo demo
```

两支小队会打一场，最后几行写明谁赢了。每次改动后，[自动流程](.github/workflows/ci.yml)也会做同样的检查。

## 用自己的游戏生成本地文件

生成的东西都放在 `work\` 里，git 会忽略这个文件夹。在项目文件夹里依次运行：

```powershell
$env:SC2_DIR = "<你的 StarCraft II 文件夹>"

# 从战网缓存里取出地图和它依赖的文件
python tools\unpack.py

# 游戏的数据表、脚本库和文本
python tools\casc.py $env:SC2_DIR get "^(mods/(core|liberty|swarm|void|voidmulti)\.sc2mod|campaigns/(liberty|swarm|void)\.sc2campaign)/(base\.sc2data/(gamedata|triggerlibs)|zhcn\.sc2data/localizeddata)/.*\.(xml|galaxy|txt)$" work\sc2
Copy-Item work\sc2\mods\voidmulti.sc2mod work\voidmulti -Recurse

# 可选：自带的电脑玩家，按你那份地图里的名字生成；不做这一步就用地图原来的逻辑
python tools\ai_build.py

# 把全部规则合成一个文件（Switch 必需，PC 上载入更快）
.\work\test_run.exe work src 1 "save=work\tavern.rules*abil,actor,behavior,effect,mover,requirement,requirementnode,reward,skin,skinpack,targetsort,unit,upgrade,validator,weapon"

# 地图用到的模型、贴图、界面、字体和声音
python tools\pack.py work\tavern.pak
```

## 开始玩

PC 版：

```powershell
.\work\tavern.exe work src                 # 可选：size=1600x900  mute=1  bank=<存档文件夹>
```

Switch 版：`tools\make_card.ps1 <存储卡或文件夹>` 会把 `tavern.nro`、`tavern.rules` 和 `tavern.pak` 放进 `switch\tavern`。请按住 R 键打开任意一个已安装的游戏来进入自制程序菜单；从相册进入时内存不够。程序旁边的 `log.txt` 记录了运行情况，`tools\crash.ps1` 可以把里面的地址换成函数名和行号。

安卓版：把 `tavern.apk` 复制到手机上点开安装，或者运行 `adb install work\android\tavern.apk`。程序不需要任何权限，也不联网。日志 `log.txt`、`log_before.txt` 和 `log_crash.txt` 在 `Android/data/io.github.opentavern/files` 里。`tools\phone_test.ps1` 可以通过 `adb` 操作程序并截图。

## 测试模拟部分

下面这些都不需要窗口：

```powershell
.\work\test_run.exe work src 300           # 运行 300 秒游戏时间，报告脚本错误、缺少的函数和战斗统计
.\work\arena.exe work src 1 4200 1=0001 2=0001 3=0002 4=0002 5=0001 6=0001 7=0001      # 电脑玩家之间打一整局，随机种子为 1
python tools\arena.py 20 1 "smart=1" "smart=0"                                          # 自带的电脑玩家对地图原来的逻辑，打 20 局
```

`tools/armhost/run.sh` 可以在 PC 上启动真正的 Switch 程序，主机的系统内核和显卡用替身代替。它能查出崩溃、测量内存，但不画画面。

## 目录

| 位置 | 内容 |
|---|---|
| `src/galaxy.*` | Galaxy 脚本的编译器和虚拟机 |
| `src/host*.cpp` | 脚本调用的函数、数据表、存档 |
| `src/battle*.cpp` | 单位、移动、武器、技能、效果 |
| `src/scene.*`、`src/render.*`、`src/ui.*`、`src/sound.*` | 画面、界面、声音 |
| `src/game.*`、`src/main_pc.cpp`、`src/main_nx.cpp`、`src/heap_nx.cpp`、`src/main_android.cpp` | 主程序，以及 PC、Switch 和安卓的入口 |
| `android/` | 安卓版另外需要的东西：界面外壳、清单文件和编译配置 |
| `src/brain.cpp` | 用小型神经网络操作的电脑玩家；读取 `work/brain.net`，该文件不在仓库里 |
| `src/tavern_ai.txt`、`src/weights.tsv` | 自带的电脑玩家，以及它和自己对战学到的数值 |
| `src/test_run.cpp`、`src/arena.cpp`、`src/test_compile.cpp`、`src/ask.cpp` | 不带画面的测试程序 |
| `tools/` | 读取你自己的游戏、地图和录像，生成数据包，练习对局 |
| `tools/armhost/` | 在模拟环境里运行 Switch 程序（MIT，许可证在该文件夹内） |
| `demo/` | 不含游戏内容的小例子（CC0） |

## 许可

Copyright (C) 2026 WhitePepperLambSoup

采用 GPL-3.0-or-later，见 [LICENSE](LICENSE)；`tools/armhost` 采用 MIT 许可，`demo` 采用 CC0-1.0。许可只适用于本仓库里的代码，不适用于游戏、地图，以及你用它们生成的文件。第三方权利和所用的库见 [NOTICE.md](NOTICE.md)。
