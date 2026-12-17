# NFS5 VR

VR for *Need for Speed: Porsche Unleashed* (2000) on PC: a Direct3D 11 render driver and a plugin that draw the running
game into a headset through OpenXR / SteamVR, with a flat mode as well. Written for the PSVR2; other headsets are untested.
**You need your own copy of the game.** Source code only: there is no ready-made download. English notes are below.

本项目与 EA、保时捷及其授权方没有任何关系，也未得到其认可。免费，不收钱，也不含任何游戏文件。

## 它做什么

让《极品飞车 5：保时捷之旅》在 VR 头显里玩，另外有一个平面模式：

- 双眼立体画面，头可以自由移动；汽车、赛道、菜单都来自原版游戏
- 车内后视镜和车门后视镜是真的镜子，有立体感
- 车身实时反射周围的景物
- 速度表和转速表画在车内真正的仪表上，小地图和名次固定在驾驶舱里
- 画面插值到头显的刷新率，支持 VR 手柄和方向盘

用 PSVR2 和 SteamVR 开发，其他头显没有试过。生涯、工厂车手和多人模式没有测试过。

## 需要什么

- 你自己的游戏，其中 `nfs5.exe` 的文件版本必须是 2019.06.21.027（SHA-256 `c318af393d4c2b7071a820ca3d69e956bbd94769b6e5c2e3e49f498ecbc94906`）。其他版本不会运行。
  本项目不提供游戏，也不提供下载地址。
- Windows 10/11、SteamVR
- [zig 0.15.2](https://ziglang.org/download/)（编译器）
- Python 3.12 和 `pip install -r requirements.txt`
- 32 位的 `openxr_loader.dll`，来自 [Khronos OpenXR-SDK](https://github.com/KhronosGroup/OpenXR-SDK-Source/releases)

## 编译和安装

先复制一份游戏，不要直接在原来的游戏文件夹上做。下面的 `D:\NFS5` 换成这份复制品的位置：

```powershell
$env:NFS5VR_GAME = 'D:\NFS5'
python tools\prepare_game.py                 # 读取你自己的游戏：车模换成最高精度（原文件留在 CarModel.orig），生成编译要用的表
python desktop_hud\build_validate_hud.py
powershell -ExecutionPolicy Bypass -File tools\build_deploy.ps1
```

再把 `openxr_loader.dll` 放进游戏的 `Drivers\dx7`，然后运行游戏文件夹里的 `NFS5 VR Launcher.exe`。
zig 不在 PATH 里时，用环境变量 `NFS5VR_ZIG` 指定 `zig.exe`。

操作和全部设置见[使用说明](tools/game_copy/README-zh.txt)，代码结构和测试工具见[开发说明](docs/development_zh.md)。

**请不要公开编译出来的程序**：里面带着从你的游戏里读出来的数据。

## English

Build and install, on a copy of your game (`nfs5.exe` must be file version 2019.06.21.027; nothing else is accepted):

```powershell
$env:NFS5VR_GAME = 'D:\NFS5'                  # the copy
python tools\prepare_game.py                 # reads your own game: car models at full detail (originals kept in CarModel.orig), tables for the build
python desktop_hud\build_validate_hud.py
powershell -ExecutionPolicy Bypass -File tools\build_deploy.ps1
```

Put the 32-bit `openxr_loader.dll` of a Khronos OpenXR-SDK release into the game's `Drivers\dx7`, then start
`NFS5 VR Launcher.exe` in the game folder. Needs zig 0.15.2 (on the PATH or in `NFS5VR_ZIG`), Python 3.12 and
`pip install -r requirements.txt`. Comments in the sources are in English; the launcher and the manual are in Chinese.

**Please do not publish the programs you build**: they contain data read from your copy of the game.

## License

GPL-3.0, see [LICENSE](LICENSE). The render driver is a modified version of the one in
[NFS5 Enhanced](https://github.com/iArtorias/nfs5_enhanced) by iArtorias; see [NOTICE.md](NOTICE.md).
