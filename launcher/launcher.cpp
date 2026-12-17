// NFS5 VR launcher: the game copy's front door, next to nfs5.exe. Starts VR (PSVR2 / SteamVR), the flat game or the
// original game, and edits the main settings, each with a short explanation, in the same ini files the game copy reads.
// "--vr" / "--flat" / "--original" start
// straight away without the window (Steam: add as a non-Steam game, put one of them in the launch options). The launcher
// waits for the game to end, so Steam shows it running.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef UNICODE
#define UNICODE
#endif
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <algorithm>
#include <cmath>
#include <cwchar>
#include <string>
#include <vector>

namespace
{
    enum Kind { Header, Slider, Check, Choice };
    enum File { Enhanced, Preview, Hud, Game };
    const wchar_t * const FileNames[] = {L"nfs5_enhanced.ini", L"NFS5VRPreview.ini", L"DesktopHUD.ini", L"nfs5.ini"};

    struct Option
    {
        Kind kind; File file; const wchar_t * section, * key;
        double lo, hi, step;     // Slider
        const wchar_t * def;     // our default, as written to the ini
        const wchar_t * choices; // Choice: "value\tlabel\n..."
        const wchar_t * format;  // Slider: how the value is shown
        const wchar_t * label, * desc;
        int column;
        bool inverted = false;   // Check: the ini holds the opposite (1 = off, as the game's NoMovies)
    };

    // Two columns: left the settings both modes share, right flat and VR only.
    const Option Options[] = {
        {Header, Enhanced, nullptr, nullptr, 0, 0, 0, nullptr, nullptr, nullptr, L"画面（平面和 VR 共用）", nullptr, 0},
        {Slider, Preview, L"VR", L"ViewDistance", 1, 3, 0.1, L"1.5", nullptr, L"%.1f 倍", L"前方景物距离",
         L"远处的树和房子在多远的地方开始出现，1 = 原版。最远 690 米（游戏的上限）。后视镜跟着一起变远。", 0},
        {Slider, Preview, L"VR", L"SceneLod", 1, 4, 0.5, L"2", nullptr, L"%.1f 倍", L"景物精细度距离",
         L"房子、谷仓、地面换成粗糙模型或消失的距离，1 = 原版。比赛和回放中按 Insert 可以即时对比。", 0},
        {Slider, Preview, L"VR", L"LodScale", 1, 8, 0.5, L"4", nullptr, L"%.1f 倍", L"其他车精细度距离",
         L"对手和路上车辆降成粗糙模型的距离，1 = 原版。车只有几辆，负担很小。", 0},
        // The slider's first stop is the original 1/3 (see IsOneThird), then 0.35, 0.40, ...
        {Slider, Preview, L"VR", L"MirrorDistance", 0.3, 1.5, 0.05, L"1.0", nullptr, L"%.2f", L"后视镜景物距离",
         L"后视镜里画多远，以前方为 1。原版只有 1/3，远处的景物会在镜子里突然消失。", 0},
        {Check, Enhanced, L"Dx11", L"VrDynamicReflections", 0, 0, 0, L"1", nullptr, nullptr, L"实时车身反射",
         L"车身反射周围实际的天空、路面和景物；关掉是原版那张固定的天空贴图。每帧约多 0.3 ms。", 0},
        {Choice, Enhanced, L"Dx11", L"VrReflectionSize", 0, 0, 0, L"512", L"256\t标准（256）\n512\t高（512）\n1024\t最高（1024）", nullptr, L"反射清晰度",
         L"车身反射里景物的清晰度（反射立方体每面的像素）。越高越清楚，只多用显卡，处理器负担不变。", 0},
        {Choice, Enhanced, L"Dx11", L"Antialiasing", 0, 0, 0, L"4", L"1\t关\n2\t2x\n4\t4x\n8\t8x", nullptr, L"平面抗锯齿",
         L"平面画面边缘的平滑程度（MSAA）。数字越大越平滑，越耗显卡。", 0},
        // The game's own switch (nfs5.ini, config.exe's "No movies"); the movies reach the headset's screen like the menus.
        {Header, Enhanced, nullptr, nullptr, 0, 0, 0, nullptr, nullptr, nullptr, L"游戏", nullptr, 0},
        {Check, Game, L"NFS5", L"NoMovies", 0, 0, 0, L"0", nullptr, nullptr, L"启动动画",
         L"开游戏时的 EA 标志和片头动画，点一下鼠标或按 Esc 跳过。关掉时游戏里的动画都不播；「原版」也照这个。", 0, true},
        {Header, Enhanced, nullptr, nullptr, 0, 0, 0, nullptr, nullptr, nullptr, L"平面", nullptr, 1},
        {Slider, Hud, L"HUD", L"Scale", 0.5, 1.5, 0.05, L"0.8", nullptr, L"%.2f", L"HUD 大小",
         L"仪表、地图、名次等平面 HUD 的大小，1 = 原版比例。暂停菜单和回放条的鼠标也跟着缩放。", 1},
        {Header, Enhanced, nullptr, nullptr, 0, 0, 0, nullptr, nullptr, nullptr, L"方向盘（平面和 VR）", nullptr, 1},
        {Slider, Preview, L"VR", L"WheelSpring", 0.5, 4, 0.25, L"1.0", nullptr, L"%.2f 倍", L"回正力强度",
         L"力回馈方向盘的回正力，1 = 游戏原本的强度（原版很弱，最多约满力的 1/5）。「原版」启动时固定为 1。", 1},
        {Header, Enhanced, nullptr, nullptr, 0, 0, 0, nullptr, nullptr, nullptr, L"VR（PSVR2）", nullptr, 1},
        {Check, Preview, L"VR", L"Interpolate", 0, 0, 0, L"1", nullptr, nullptr, L"帧插值",
         L"游戏的物理只有每秒 64 步；在两步之间插值车辆和镜头，头显里转弯才平顺。关掉会明显卡顿。", 1},
        {Choice, Preview, L"VR", L"EyeSamples", 0, 0, 0, L"2", L"1\t关\n2\t2x\n4\t4x", nullptr, L"VR 抗锯齿",
         L"头显画面的 MSAA。4x 更平滑，但在重的赛道上可能掉帧。", 1},
        {Choice, Preview, L"VR", L"ControllerDrive", 0, 0, 0, L"analog",
         L"analog\t扳机和摇杆（线性）\nkeyboard\t模拟键盘\njoystick\t虚拟摇杆", nullptr, L"手柄驾驶方式",
         L"PSVR2 手柄怎么开车。手柄不动时不影响方向盘和键盘。虚拟摇杆会多出一个摇杆设备，接着方向盘时不要选。", 1},
        {Check, Preview, L"VR", L"SideMirrors", 0, 0, 0, L"1", nullptr, nullptr, L"左右后视镜",
         L"车外左右后视镜的玻璃上显示实际的后方画面。", 1},
        {Slider, Enhanced, L"Dx11", L"VrSideMirrorStereo", 0, 100, 10, L"100", nullptr, L"%.0f%%", L"左右后视镜立体感",
         L"左右后视镜里两只眼睛看到的差别：100% 和中间后视镜一样，0 是一张平面画面。比赛中按 Page Up / Down 调整（不存下来）。", 1},
    };
    constexpr int OptionCount = int( sizeof( Options ) / sizeof( Options[0] ) );

    enum : int { IdVr = 10, IdFlat, IdOriginal, IdSave, IdDefaults, IdTabs, IdControl = 1000, IdValue = 2000 };
    enum Page { PlayPage, SettingsPage };

    std::wstring g_Root;              // game folder, with a trailing backslash
    HWND g_Window = nullptr, g_Tabs = nullptr, g_Status[2] = {};
    HWND g_Controls[OptionCount] = {}, g_Values[OptionCount] = {};
    std::vector<HWND> g_Gray;          // explanation texts
    std::vector<HWND> g_Pages[2];      // the controls of each tab
    int g_Page = PlayPage;             // the page Make() adds to
    HFONT g_Font = nullptr, g_Bold = nullptr, g_Big = nullptr;
    HBRUSH g_Back = nullptr;
    UINT g_Dpi = 96;

    std::wstring Path( File f ) { return g_Root + FileNames[f]; }
    std::wstring Path( const wchar_t * name ) { return g_Root + name; }
    bool Exists( const std::wstring & p ) { return GetFileAttributesW( p.c_str() ) != INVALID_FILE_ATTRIBUTES; }

    std::wstring IniGet( File f, const wchar_t * section, const wchar_t * key, const wchar_t * def )
    {
        wchar_t buffer[128] = {};
        GetPrivateProfileStringW( section, key, def, buffer, 128, Path( f ).c_str() );
        return buffer[0] ? buffer : def;
    }
    bool IniSet( File f, const wchar_t * section, const wchar_t * key, const std::wstring & value )
    {
        return WritePrivateProfileStringW( section, key, value.c_str(), Path( f ).c_str() ) != FALSE;
    }

    bool Running( const wchar_t * exe )
    {
        HANDLE snap = CreateToolhelp32Snapshot( TH32CS_SNAPPROCESS, 0 );
        if (snap == INVALID_HANDLE_VALUE) return false;
        PROCESSENTRY32W entry = {}; entry.dwSize = sizeof( entry );
        bool found = false;
        for (BOOL ok = Process32FirstW( snap, &entry ); ok && !found; ok = Process32NextW( snap, &entry ))
            found = _wcsicmp( entry.szExeFile, exe ) == 0;
        CloseHandle( snap );
        return found;
    }

    // Choice lists: "value\tlabel" lines.
    std::vector<std::pair<std::wstring, std::wstring>> Choices( const Option & o )
    {
        std::vector<std::pair<std::wstring, std::wstring>> out;
        std::wstring all = o.choices;
        size_t at = 0;
        while (at < all.size())
        {
            size_t end = all.find( L'\n', at ); if (end == std::wstring::npos) end = all.size();
            const std::wstring line = all.substr( at, end - at ); const size_t tab = line.find( L'\t' );
            out.push_back( {line.substr( 0, tab ), line.substr( tab + 1 )} );
            at = end + 1;
        }
        return out;
    }

    std::wstring FormatNumber( double v )
    {
        wchar_t s[32]; std::swprintf( s, 32, L"%.2f", v );
        std::wstring t = s;
        while (t.size() > 3 && t.back() == L'0') t.pop_back(); // keep one decimal: "1.5", "2.0", "0.85"
        return t;
    }

    // The mirror distance's first slider stop is the original game's exact 1/3 (the observer leaves the game alone there).
    bool IsOneThird( const Option & o ) { return std::wcscmp( o.key, L"MirrorDistance" ) == 0; }
    int SliderPos( const Option & o, double v )
    {
        if (IsOneThird( o ) && v < 0.34) return 0;
        return int( std::lround( (std::min( std::max( v, o.lo ), o.hi ) - o.lo) / o.step ) );
    }
    double SliderValue( const Option & o, int pos ) { return IsOneThird( o ) && pos == 0 ? 1.0 / 3 : o.lo + pos * o.step; }

    void ShowSliderValue( int i )
    {
        const Option & o = Options[i];
        const int pos = int( SendMessageW( g_Controls[i], TBM_GETPOS, 0, 0 ) );
        wchar_t s[64]; std::swprintf( s, 64, o.format, SliderValue( o, pos ) );
        SetWindowTextW( g_Values[i], IsOneThird( o ) && pos == 0 ? L"1/3（原版）" : s );
    }

    void SetControl( int i, const std::wstring & value )
    {
        const Option & o = Options[i];
        if (o.kind == Slider) { SendMessageW( g_Controls[i], TBM_SETPOS, TRUE, SliderPos( o, _wtof( value.c_str() ) ) ); ShowSliderValue( i ); }
        else if (o.kind == Check) SendMessageW( g_Controls[i], BM_SETCHECK, (_wtoi( value.c_str() ) != 0) != o.inverted ? BST_CHECKED : BST_UNCHECKED, 0 );
        else if (o.kind == Choice)
        {
            const auto list = Choices( o ); int pick = 0;
            for (size_t k = 0; k < list.size(); ++k) if (_wcsicmp( list[k].first.c_str(), value.c_str() ) == 0) pick = int( k );
            SendMessageW( g_Controls[i], CB_SETCURSEL, pick, 0 );
        }
    }

    std::wstring ControlValue( int i )
    {
        const Option & o = Options[i];
        if (o.kind == Slider)
        {
            const int pos = int( SendMessageW( g_Controls[i], TBM_GETPOS, 0, 0 ) );
            return IsOneThird( o ) && pos == 0 ? std::wstring( L"0.33333334" ) : FormatNumber( SliderValue( o, pos ) );
        }
        if (o.kind == Check) return (SendMessageW( g_Controls[i], BM_GETCHECK, 0, 0 ) == BST_CHECKED) != o.inverted ? L"1" : L"0";
        const auto list = Choices( o ); const LRESULT pick = SendMessageW( g_Controls[i], CB_GETCURSEL, 0, 0 );
        return pick >= 0 && size_t( pick ) < list.size() ? list[size_t( pick )].first : std::wstring( o.def );
    }

    void LoadSettings() { for (int i = 0; i < OptionCount; ++i) if (Options[i].kind != Header) SetControl( i, IniGet( Options[i].file, Options[i].section, Options[i].key, Options[i].def ) ); }
    void DefaultSettings() { for (int i = 0; i < OptionCount; ++i) if (Options[i].kind != Header) SetControl( i, Options[i].def ); }
    bool SaveSettings()
    {
        bool ok = true;
        for (int i = 0; i < OptionCount; ++i) if (Options[i].kind != Header) ok &= IniSet( Options[i].file, Options[i].section, Options[i].key, ControlValue( i ) );
        return ok;
    }

    void Status( const std::wstring & text )
    {
        for (HWND h : g_Status) if (h) { SetWindowTextW( h, text.c_str() ); UpdateWindow( h ); }
    }

    // Waits while keeping the window responsive.
    void Pump( DWORD ms )
    {
        const ULONGLONG end = GetTickCount64() + ms;
        while (GetTickCount64() < end)
        {
            MSG msg;
            while (PeekMessageW( &msg, nullptr, 0, 0, PM_REMOVE )) { TranslateMessage( &msg ); DispatchMessageW( &msg ); }
            Sleep( 50 );
        }
    }

    // The SteamVR 32-bit OpenXR runtime (the game is 32-bit), for this process and the game only.
    std::wstring SteamVrRuntime()
    {
        HKEY key = nullptr; std::wstring found;
        if (RegOpenKeyExW( HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Khronos\\OpenXR\\1\\AvailableRuntimes", 0, KEY_READ | KEY_WOW64_64KEY, &key ) != ERROR_SUCCESS)
            return found;
        for (DWORD i = 0;; ++i)
        {
            wchar_t name[1024]; DWORD length = 1024;
            if (RegEnumValueW( key, i, name, &length, nullptr, nullptr, nullptr, nullptr ) != ERROR_SUCCESS) break;
            const std::wstring n = name; const std::wstring tail = L"steamxr_win32.json";
            if (n.size() >= tail.size() && _wcsicmp( n.c_str() + n.size() - tail.size(), tail.c_str() ) == 0 && Exists( n )) { found = n; break; }
        }
        RegCloseKey( key );
        return found;
    }

    void Fail( const std::wstring & text )
    {
        Status( text );
        MessageBoxW( g_Window, text.c_str(), L"NFS5 VR", MB_ICONERROR | MB_OK );
    }

    enum Mode { Vr, Flat, Original };

    // VR and flat: the same steps as VR\launch.ps1 (vr / flat). Original: the flat game as it was, with fixed settings
    // and none of the player's: the VR module stays unloaded (preview.enabled set aside; DesktopHUD's showcase crash
    // guard still works) and the HUD keeps the original proportions, for the game only. Returns the game's process.
    HANDLE Launch( Mode mode )
    {
        const bool vr = mode == Vr;
        if (Running( L"nfs5.exe" )) { Fail( L"NFS5 已经在运行，请先关掉。" ); return nullptr; }
        const std::wstring enabled = Path( L"preview.enabled" ), disabled = Path( L"preview.enabled.off" );
        if (mode == Original)
        {
            if (Exists( enabled ) && !(Exists( disabled ) ? DeleteFileW( enabled.c_str() ) : MoveFileW( enabled.c_str(), disabled.c_str() )))
            { Fail( L"无法关闭 VR 模块（preview.enabled）。" ); return nullptr; }
            IniSet( Enhanced, L"Dx11", L"ResolutionScale", L"0" );
            SetEnvironmentVariableW( L"NFS5_HUD_SCALE", L"1.0" );
            SetEnvironmentVariableW( L"NFS5_SPRING_SCALE", L"1" );
        }
        else if (!Exists( enabled ))
        {
            if (!(Exists( disabled ) && MoveFileW( disabled.c_str(), enabled.c_str() )))
            {
                HANDLE f = CreateFileW( enabled.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr );
                if (f != INVALID_HANDLE_VALUE) { DWORD n = 0; WriteFile( f, "Claude NFS5 VR preview\r\n", 24, &n, nullptr ); CloseHandle( f ); }
            }
        }
        if (mode != Original)
        {
            // The flat game draws at the display's size; with a headset the window is only a spectator view at 640x480.
            IniSet( Enhanced, L"Dx11", L"ResolutionScale", vr ? L"1" : L"0" );
            IniSet( Enhanced, L"Dx11", L"VrTlEyes", L"1" );
            IniSet( Enhanced, L"Dx11", L"VrDesktopView", L"0" );
            IniSet( Preview, L"Preview", L"Mode", vr ? L"1" : L"3" );
            IniSet( Preview, L"Preview", L"AutoArm", L"1" );
            IniSet( Preview, L"Preview", L"MouseLook", L"0" );
        }
        if (vr)
        {
            IniSet( Preview, L"Preview", L"CaptureOwners", L"0" );
            IniSet( Preview, L"Preview", L"SnapshotOwner", L"0" );
            IniSet( Preview, L"Preview", L"EyeWidth", L"768" );
            IniSet( Preview, L"Preview", L"EyeHeight", L"576" );
            const std::wstring runtime = SteamVrRuntime();
            if (runtime.empty()) { Fail( L"找不到 SteamVR 的 32 位 OpenXR 运行时（steamxr_win32.json）。请确认已安装 SteamVR。" ); return nullptr; }
            SetEnvironmentVariableW( L"XR_RUNTIME_JSON", runtime.c_str() ); // inherited by the game only
            // Started from a Steam shortcut, the game inherits Steam's id for it (a non-Steam shortcut's, above 2^31) and
            // SteamVR names the app "steam.app.<id>": the PlayStation VR2 app's dialog process cannot read that number and
            // crashed every 2 s for the whole session (stutter). Without them SteamVR names the game by its exe.
            SetEnvironmentVariableW( L"SteamAppId", nullptr );
            SetEnvironmentVariableW( L"SteamGameId", nullptr );
            if (!Running( L"vrserver.exe" ))
            {
                Status( L"正在启动 SteamVR……" );
                ShellExecuteW( nullptr, L"open", L"steam://rungameid/250820", nullptr, nullptr, SW_SHOWNORMAL );
                const ULONGLONG deadline = GetTickCount64() + 90000;
                while (!Running( L"vrserver.exe" ))
                {
                    if (GetTickCount64() > deadline) { Fail( L"SteamVR 在 90 秒内没有启动。" ); return nullptr; }
                    Pump( 1000 );
                }
                Pump( 5000 );
            }
        }
        Status( vr ? L"正在启动游戏（VR）。戴上头显、坐正，进比赛后按 F6 重新居中。" : mode == Flat ? L"正在启动游戏（平面）。" : L"正在启动原版游戏。" );
        std::wstring command = L"\"" + Path( L"nfs5.exe" ) + L"\"";
        STARTUPINFOW si = {}; si.cb = sizeof( si ); PROCESS_INFORMATION pi = {};
        if (!CreateProcessW( nullptr, command.data(), nullptr, nullptr, FALSE, 0, nullptr, g_Root.c_str(), &si, &pi ))
        {
            Fail( L"无法启动 nfs5.exe。" ); return nullptr;
        }
        CloseHandle( pi.hThread );
        return pi.hProcess;
    }

    int S( int v ) { return MulDiv( v, int( g_Dpi ), 96 ); }

    HWND Make( const wchar_t * cls, const wchar_t * text, DWORD style, int x, int y, int w, int h, int id, HFONT font, bool gray = false )
    {
        HWND h_ = CreateWindowExW( 0, cls, text, WS_CHILD | style, S( x ), S( y ), S( w ), S( h ), g_Window,
                                   reinterpret_cast<HMENU>( static_cast<INT_PTR>( id ) ), GetModuleHandleW( nullptr ), nullptr );
        SendMessageW( h_, WM_SETFONT, reinterpret_cast<WPARAM>( font ), FALSE );
        g_Pages[g_Page].push_back( h_ );
        if (gray) g_Gray.push_back( h_ );
        return h_;
    }

    void ShowPage( int page )
    {
        for (int p = 0; p < 2; ++p) for (HWND h : g_Pages[p]) ShowWindow( h, p == page ? SW_SHOW : SW_HIDE );
    }

    constexpr int Top = 56;     // page content starts below the tab headers
    constexpr int Width = 1040; // client width

    void BuildWindow()
    {
        const auto font = [] ( int pt, int weight ) { return CreateFontW( -MulDiv( pt, int( g_Dpi ), 72 ), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI" ); };
        g_Font = font( 9, FW_NORMAL ); g_Bold = font( 10, FW_BOLD ); g_Big = font( 13, FW_BOLD );
        g_Tabs = CreateWindowExW( 0, WC_TABCONTROLW, L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, S( 8 ), S( 8 ), S( Width - 16 ), S( 600 ), g_Window,
                                  reinterpret_cast<HMENU>( static_cast<INT_PTR>( IdTabs ) ), GetModuleHandleW( nullptr ), nullptr );
        SendMessageW( g_Tabs, WM_SETFONT, reinterpret_cast<WPARAM>( g_Bold ), FALSE );
        const wchar_t * titles[] = {L"开始游戏", L"设置"};
        for (int p = 0; p < 2; ++p) { TCITEMW item = {}; item.mask = TCIF_TEXT; item.pszText = const_cast<wchar_t *>( titles[p] ); SendMessageW( g_Tabs, TCM_INSERTITEMW, p, reinterpret_cast<LPARAM>( &item ) ); }

        // Settings: two columns of options, then the three buttons.
        g_Page = SettingsPage;
        int y[2] = {Top + 4, Top + 4};
        for (int i = 0; i < OptionCount; ++i)
        {
            const Option & o = Options[i];
            const int x = 28 + o.column * 506;
            int & row = y[o.column];
            if (o.kind == Header) { Make( L"STATIC", o.label, SS_LEFT, x, row + 6, 470, 24, 0, g_Bold ); row += 36; continue; }
            Make( L"STATIC", o.label, SS_LEFT, x, row + 4, 140, 22, 0, g_Font );
            if (o.kind == Slider)
            {
                g_Controls[i] = Make( TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, x + 140, row, 240, 28, IdControl + i, g_Font );
                SendMessageW( g_Controls[i], TBM_SETRANGE, TRUE, MAKELPARAM( 0, SliderPos( o, o.hi ) ) );
                g_Values[i] = Make( L"STATIC", L"", SS_LEFT, x + 384, row + 4, 96, 22, IdValue + i, g_Font );
            }
            else if (o.kind == Check)
                g_Controls[i] = Make( L"BUTTON", L"开启", BS_AUTOCHECKBOX | WS_TABSTOP, x + 146, row + 2, 200, 24, IdControl + i, g_Font );
            else
            {
                g_Controls[i] = Make( L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, x + 146, row, 220, 200, IdControl + i, g_Font );
                for (const auto & c : Choices( o )) SendMessageW( g_Controls[i], CB_ADDSTRING, 0, reinterpret_cast<LPARAM>( c.second.c_str() ) );
            }
            Make( L"STATIC", o.desc, SS_LEFT, x + 146, row + 30, 334, 36, 0, g_Font, true );
            row += 74;
        }
        const int bottom = std::max( y[0], y[1] ) + 8;
        g_Status[SettingsPage] = Make( L"STATIC", L"按「保存」或开始游戏时写进 ini。", SS_LEFT, 28, bottom + 6, 560, 24, 0, g_Font, true );
        Make( L"BUTTON", L"恢复默认", BS_PUSHBUTTON | WS_TABSTOP, 772, bottom, 110, 32, IdDefaults, g_Font );
        Make( L"BUTTON", L"保存", BS_PUSHBUTTON | WS_TABSTOP, 892, bottom, 110, 32, IdSave, g_Font );
        const int height = bottom + 52;

        // Start: the two buttons, where the game is, and what else helps.
        g_Page = PlayPage;
        Make( L"BUTTON", L"开始 VR（PSVR2）", BS_PUSHBUTTON | WS_TABSTOP, 60, Top + 40, 290, 100, IdVr, g_Big );
        Make( L"BUTTON", L"开始平面版", BS_PUSHBUTTON | WS_TABSTOP, 375, Top + 40, 290, 100, IdFlat, g_Big );
        Make( L"BUTTON", L"原版", BS_PUSHBUTTON | WS_TABSTOP, 690, Top + 40, 290, 100, IdOriginal, g_Big );
        Make( L"STATIC", L"戴头显玩，SteamVR 没开会先帮你开。使用「设置」页的选项。", SS_LEFT, 60, Top + 148, 290, 44, 0, g_Font, true );
        Make( L"STATIC", L"桌面玩，加上实时反射和更远的景物等改进。使用「设置」页的选项。", SS_LEFT, 375, Top + 148, 290, 44, 0, g_Font, true );
        Make( L"STATIC", L"完全原版的平面游戏，固定设置，不用「设置」页：不加载 VR 模块，HUD 原比例。", SS_LEFT, 690, Top + 148, 290, 44, 0, g_Font, true );
        g_Status[PlayPage] = Make( L"STATIC", (L"游戏目录：" + g_Root).c_str(), SS_LEFT, 60, Top + 206, 920, 24, 0, g_Font, true );
        Make( L"STATIC", L"小提示", SS_LEFT, 60, Top + 240, 900, 24, 0, g_Bold );
        Make( L"STATIC",
            L"• VR 和平面版的选项在「设置」页，每项都有说明。「原版」不读这些设置（启动动画除外）；它和平面版共用游戏里的设置（分辨率、细节等）和存档，\n"
            L"   画面仍经过新的 DX11 渲染，车模也是换过的高精度版本。\n"
            L"• 游戏里另外建议：options → graphics 的 screen size 选 16:9（如 1920 x 1080 x 32），texture detail 和 car detail 选 very high。\n"
            L"• VR：进比赛后坐正按 F6 重新居中；右摇杆按下是暂停。\n"
            L"• 加入 Steam：库 → 添加游戏 → 添加非 Steam 游戏 → 选这个程序。属性里的启动选项填 --vr、--flat 或 --original，就会跳过本窗口直接启动"
            L"（可以加几次，各填一个）。",
            SS_LEFT, 60, Top + 272, 920, 160, 0, g_Font, true );

        // Only the tab strip: the pages sit on the window's white, not on the themed tab body.
        SetWindowPos( g_Tabs, nullptr, 0, 0, S( Width - 16 ), S( Top - 14 ), SWP_NOMOVE | SWP_NOZORDER );
        RECT r = {0, 0, S( Width ), S( height )};
        AdjustWindowRectExForDpi( &r, WS_OVERLAPPEDWINDOW & ~(WS_THICKFRAME | WS_MAXIMIZEBOX), FALSE, 0, g_Dpi );
        SetWindowPos( g_Window, nullptr, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER );
        ShowPage( PlayPage );
    }

    HANDLE g_Game = nullptr;

    LRESULT CALLBACK WindowProc( HWND hwnd, UINT msg, WPARAM wp, LPARAM lp )
    {
        switch (msg)
        {
        case WM_CTLCOLORSTATIC:
        {
            HDC dc = reinterpret_cast<HDC>( wp ); HWND control = reinterpret_cast<HWND>( lp );
            SetBkColor( dc, RGB( 255, 255, 255 ) );
            const bool gray = std::find( g_Gray.begin(), g_Gray.end(), control ) != g_Gray.end();
            SetTextColor( dc, gray ? RGB( 110, 110, 110 ) : RGB( 20, 20, 20 ) );
            return reinterpret_cast<LRESULT>( g_Back );
        }
        case WM_HSCROLL:
            for (int i = 0; i < OptionCount; ++i) if (g_Controls[i] == reinterpret_cast<HWND>( lp )) ShowSliderValue( i );
            return 0;
        case WM_NOTIFY:
            if (reinterpret_cast<const NMHDR *>( lp )->hwndFrom == g_Tabs && reinterpret_cast<const NMHDR *>( lp )->code == TCN_SELCHANGE)
                ShowPage( int( SendMessageW( g_Tabs, TCM_GETCURSEL, 0, 0 ) ) );
            return 0;
        case WM_COMMAND:
            switch (LOWORD( wp ))
            {
            case IdVr: case IdFlat:
                if (!SaveSettings()) { Fail( L"设置写不进 ini 文件（游戏目录是否只读？）。" ); return 0; }
                g_Game = Launch( LOWORD( wp ) == IdVr ? Vr : Flat );
                if (g_Game) DestroyWindow( hwnd );
                return 0;
            case IdOriginal:   // the settings page is not saved: the original start does not use it
                g_Game = Launch( Original );
                if (g_Game) DestroyWindow( hwnd );
                return 0;
            case IdSave: Status( SaveSettings() ? L"已保存。" : L"保存失败（游戏目录是否只读？）。" ); return 0;
            case IdDefaults: DefaultSettings(); Status( L"已恢复为推荐值，按「保存」或开始游戏才会写入。" ); return 0;
            }
            break;
        case WM_DPICHANGED:
        {
            const RECT * r = reinterpret_cast<const RECT *>( lp );
            SetWindowPos( hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER );
            return 0;
        }
        case WM_DESTROY: PostQuitMessage( 0 ); return 0;
        }
        return DefWindowProcW( hwnd, msg, wp, lp );
    }
}

int WINAPI WinMain( HINSTANCE instance, HINSTANCE, LPSTR, int show )
{
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW( nullptr, exe, MAX_PATH );
    g_Root = exe; g_Root.erase( g_Root.find_last_of( L'\\' ) + 1 );
    int argc = 0; wchar_t ** argv = CommandLineToArgvW( GetCommandLineW(), &argc );
    int direct = 0; // 1 VR, 2 flat, 3 original
    for (int i = 1; i < argc; ++i)
    {
        if (_wcsicmp( argv[i], L"--vr" ) == 0 || _wcsicmp( argv[i], L"vr" ) == 0) direct = 1;
        if (_wcsicmp( argv[i], L"--flat" ) == 0 || _wcsicmp( argv[i], L"flat" ) == 0) direct = 2;
        if (_wcsicmp( argv[i], L"--original" ) == 0 || _wcsicmp( argv[i], L"original" ) == 0) direct = 3;
    }
    if (!Exists( Path( L"nfs5.exe" ) ))
    {
        MessageBoxW( nullptr, L"这个启动器要放在游戏目录里（和 nfs5.exe 在一起）。", L"NFS5 VR", MB_ICONERROR | MB_OK );
        return 1;
    }
    if (direct)
    {
        HANDLE game = Launch( direct == 1 ? Vr : direct == 2 ? Flat : Original );
        if (!game) return 1;
        WaitForSingleObject( game, INFINITE );
        return 0;
    }

    INITCOMMONCONTROLSEX icc = {sizeof( icc ), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES | ICC_TAB_CLASSES};
    InitCommonControlsEx( &icc );
    g_Back = CreateSolidBrush( RGB( 255, 255, 255 ) );
    WNDCLASSEXW wc = {sizeof( wc )};
    wc.lpfnWndProc = WindowProc; wc.hInstance = instance; wc.hCursor = LoadCursorW( nullptr, IDC_ARROW );
    wc.hbrBackground = g_Back; wc.lpszClassName = L"NFS5VRLauncher";
    RegisterClassExW( &wc );
    g_Window = CreateWindowExW( 0, wc.lpszClassName, L"NFS5 VR 启动器", (WS_OVERLAPPEDWINDOW & ~(WS_THICKFRAME | WS_MAXIMIZEBOX)) | WS_CLIPCHILDREN,
                                CW_USEDEFAULT, CW_USEDEFAULT, 800, 600, nullptr, nullptr, instance, nullptr );
    g_Dpi = GetDpiForWindow( g_Window );
    BuildWindow();
    LoadSettings();
    ShowWindow( g_Window, show );
    MSG msg;
    while (GetMessageW( &msg, nullptr, 0, 0 ) > 0)
        if (!IsDialogMessageW( g_Window, &msg )) { TranslateMessage( &msg ); DispatchMessageW( &msg ); }
    if (g_Game) { WaitForSingleObject( g_Game, INFINITE ); CloseHandle( g_Game ); }
    return 0;
}
