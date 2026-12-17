# 开发说明

工具默认这样找东西（见 `tools/paths.py`），都可以用环境变量改：

| 内容 | 默认位置（仓库旁边） | 环境变量 |
|---|---|---|
| 测试用的游戏复制品，下文叫 testgame | `..\testgame` | `NFS5VR_GAME` |
| 玩的那份游戏（`build_deploy.ps1 -Play`） | 没有默认 | `NFS5VR_PLAY` |
| zig 0.15.2 | `..\toolchain\zig\zig.exe`，或 PATH | `NFS5VR_ZIG` |
| SteamVR（虚拟头显测试） | Steam 的默认目录 | `NFS5VR_STEAMVR` |

自动测试只对测试用的那份游戏运行；测试日志在 `testgame\VRLogs`。

## 编译

先确认 nfs5.exe 没在运行。

```
python tools\prepare_game.py              第一次编译前运行一次；车模改了以后再运行
python backend\build.py                   → backend\dx11z_live_native.dll
python integration\build.py               → integration\LiveNative.asi（嵌入驱动的 SHA，必须在 backend 之后）
python launcher\build.py                  → launcher\NFS5 VR Launcher.exe
python desktop_hud\build_validate_hud.py  → desktop_hud\DesktopHUD_rc3.asi
python backend\build_xr_tests.py          → 全部单元测试（x86 和 x86_64）
tools\build_deploy.ps1                    编译前三个并安装到 testgame
```

`prepare_game.py` 生成的 `*_table.hpp`、`side_mirrors.hpp`、`dash_gauges_fixture.hpp` 和 `native_font_fixture.h`
来自游戏文件，不能提交，也不能公开；`.gitignore` 已经排除它们。

`race_test.py` 等测试工具需要 `testgame\fe_template.txt`：从菜单正常开一场比赛，退出后把游戏写出的 `fe_out.txt` 复制成这个名字。

## 代码和工具

```
  backend\        dx7z.dll（DX7→DX11 驱动：渲染、双眼、后视镜、手臂、仪表）和 OpenXR 输出
    driver\src\   驱动本体（driver.cpp / driver.h / shaders.h）和离线生成的表（*_table.hpp）
    test_*.cpp    单元测试（build_xr_tests.py 编译并运行）
  integration\    LiveNative.asi（游戏内观察器：相机、座位、眼点、车内外后视镜位置、VR 输入）
    vendor\       observer 依赖的旧捕获代码（make_observer.py 从 capture_source\observer.cpp 生成 install.inc）
  lifecycle\ producer\ presentation\   observer 和驱动共用的头文件
  launcher\       NFS5 VR Launcher.exe（启动器：VR / 平面两个按钮和常用设置；--vr / --flat 直接启动；launcher\build.py）
  desktop_hud\    DesktopHUD.asi（平面版 HUD 缩放，比赛菜单／回放条的鼠标坐标换算）
  tools\          离线工具和测试脚本
    build_deploy.ps1   编译驱动和 observer，装进测试用的游戏（加 -Play -PlayDir 目录 装进玩的那份）
    run_race.ps1       无人值守跑一局（默认在 testgame）；gamectl.ps1 截图／点击／按键
    race_test.py       无人值守跑完整场比赛：用游戏自己的配置文件 fe.txt 直接开赛（不点菜单）、由游戏的 AI 开玩家的车，
                       不发任何按键和鼠标；按比赛数据截图（开场、发车、贴近对手、终点后的回放）并自动检查日志。
                       --track/--mirror/--reverse/--laps 选比赛，--looks 比赛中转头，--cameras 切镜头，--snaps 双眼快照，
                       --menu 改走菜单开赛。结果在 testgame\VRLogs\race_tests\（sheet.png 总览，result.json 检查结果）
                       --ini enhanced:Dx11:VrDashCheck=1 之类：只在这一场改一个设置，跑完放回；驱动日志复制为 driver.log。
                       头摆正（yaw 0、pitch 0）时按头显的水平视角出图；--game-view 改回游戏自己的座舱视角
                       赛后流程（像玩家那样点，每一步用游戏自己的状态判定）：
                       --leave      终点后：结果面板出现 → 空格翻完各页 → 回放条点“镜头”和“退出”；--leave esc 在面板上直接按 Esc
                       --quit-at N  比赛进行 N 秒后：Esc → 暂停菜单 quit... → exit to game menu
                       --again N    （配合 --menu）回到菜单后再开一场，跑 N 秒，经暂停菜单退出，最后 exit > ok 关游戏
                       短的全流程（约 95 秒）：race_test.py --menu --quit-at 10 --again 8
                       完整的一局（约 7 分钟）：race_test.py --menu --leave --again 8
    gamecursor.py      比赛／回放里游戏自己的光标：按游戏内存里的光标位置移动并点击（回放条、暂停菜单用它）
    glow_check.py      车灯光晕贴近镜头时的红闪：读观察模块写的光晕记录（NFS5VRPreview.ini [Test] GlowTrace=1，
                       race_test.py 会把 glow_trace.csv 收进本次运行的目录），列出规则缩短了多少光晕、缩了多少、
                       最大的光晕四边形占画面多少；--lamps 找出自己车的车灯位置；
                       --run 自己跑一遍重现（约 40 秒）：993 Turbo 停在摩纳哥发车格，镜头放到车左侧 3 米、
                       左尾灯前方 16 厘米处逐厘米移动，检查没有光晕铺满画面；--run --off 关掉规则看红色铺满的样子
    scene_trace.py     远处景物"缺块／晚出现"的排查：读观察模块在每次测试截图时写的景物记录（[Test] OcclusionTrace=1，
                       race_test.py 会把 occlusion_trace.csv 收进本次运行的目录），列出这一帧里游戏对每个景物块的判定：
                       被赛道遮挡墙判掉的、超出视距或 600 米固定上限的、选了哪一档细节、送去画的部件；--snap N 看某一张的明细。
                       配合 race_test.py --pause-at 秒 --pause-steps "set ...;..."：开到某处暂停，现场改设置各拍一张
                       （set viewdist／scenelod／occl／objlimit／decal／fog／panels，见 observer.cpp 的 testControl 说明）
    driver_ref.py      用游戏自带的渲染驱动（原版 D3D7、OpenGL、3dfx/nGlide）把同一场比赛跑到同一时刻并截图，作为"游戏本来
                       长什么样"的对照（雾的浓度就是这样核对的）：--driver d3d7|opengl3|nglide|ours --at 秒,秒 --out 目录。
    shadow_flicker.py  车影闪烁的度量：race_test.py --commands "set shadowtrace 1" 时驱动逐帧、逐眼数出每块车影最终看得见的像素，
                       本脚本按距离统计闪烁次数（现在的做法／抬高 5 厘米／抬高 10 厘米）。set shadowpaint 1 把车影染红，
                       set shadowsplit 1 同一帧左眼用旧做法、右眼用新做法，set shadowlift 米数 改抬高量。
                       注意：黑色十顶点的长条是轮胎印，不是车影；车影是白色的四边形，紧挨在自己的车身之前画。
    background.py      race_test.py --background：游戏在独立的隐藏桌面上跑，不占屏幕、不抢焦点。按键和点击以窗口消息直接发给
                       游戏窗口，所以菜单、暂停、赛后流程也能走；画面来自观察模块的快照和驱动存下的游戏画面（set screen）。
    car_check.py       逐车检查：每辆车在后台起一局，从驾驶座拍五个方向，核对仪表盘和后视镜玻璃的位置误差（毫米），
                       --sheets 拼成总览图。全部 83 辆约 25 分钟。
    track_check.py     逐赛道检查：AI 跑完整场，每一帧两眼各取 32 x 32 个点，找出"闪一下又回来"的帧并附前后画面；
                       --extra=--reverse、--extra "--mirror --weather 1" 等换条件。
    virtual_headset.py 头显模式不用头显也能测：start 在隐藏桌面上起一个独立的 SteamVR（自带虚拟头显，配置和日志在
                       toolchain\virtual_headset，不碰你自己的 SteamVR 设置，也不加载 PSVR2 和 Virtual Desktop），
                       然后 race_test.py --background --mode 1；测完 stop。--headset-head sway 头左右转看，lean 向两侧和前方
                       探身。SteamVR 已经在运行时拒绝启动。帧时间会受同时运行的其他程序影响，不能当性能结论。
    mirror_gaps.py     查快照里后视镜有没有空着没画的部分，--sheet 拼成总览图
    gamemem.py         读写测试副本的游戏内存；mute.ps1 把测试副本静音
    car_sweep.ps1      全部车型和车身各跑一局截图（car_jobs.json），sweep_sheet.py 拼成对照图
    check_models.py    车模结构检查；carmodel_hilod.py 生成座舱最高细节车模；*_table.py 生成驱动里的表
    game_copy\         装进游戏目录的启动脚本和说明（launch.ps1、ini.ps1 放在游戏的 VR\ 下）
  游戏路径不写死：程序按 nfs5.exe 所在目录找设置和写日志，所以游戏目录可以改名或搬家。
```
