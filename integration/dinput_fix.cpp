// DirectInput fixes for nfs5.exe, through its import of DINPUT.dll!DirectInputCreateA (ANSI, DirectInput 5-era):
//  - Device names: on a non-English Windows the keyboard and mouse are called e.g. "键盘"; the game's menu font has no such
//    characters (the controller list showed garbage), so names outside ASCII become "Keyboard" / "Mouse".
//  - The spring (the game's grip / centering force): the game creates every effect on two axes (X, Y) in polar form, as for
//    the force feedback joysticks of its time, and fills only the first axis's DICONDITION; the second one is whatever lies
//    on its stack (offsets counting up, coefficients in the millions). A wheel has one force axis, so condition effects are
//    rewritten to X alone with the first condition, at creation and on every update. Its strength (coefficient and
//    saturation, the game's own reaching ~2200 of 10000) is scaled by [VR] WheelSpring (NFS5_SPRING_SCALE overrides).
//  - Force feedback trace ([Diag] DInputTrace=1 in NFS5VRPreview.ini): every effect the game creates or updates and the
//    driver's answer, to see what a wheel accepts.
//  - PlayStation VR2 Sense controllers: switched on, they are HID game controllers with joystick numbers of their own
//    (one of them held number 1, before the wheel). The game reads joysticks through winmm (WINMM.dll!joyGetDevCapsA /
//    joyGetPosEx, numbered by their place in its list) and binds controls to that number, so with the headset on its
//    bindings pointed at a VR controller and the wheel did nothing. They are hidden from the game (winmm and DirectInput):
//    its controller list is the same with or without the headset. The observer reads them through OpenXR.
//  - Devices kept alive: Steam's overlay DLL (also there with the overlay off: Steam Input) polls the game's DirectInput
//    devices from its Present hook without a reference of its own; when the game released them on leaving a race for
//    the menu, its next poll locked a freed device and the game crashed (2026-10-31 dump: dxgi Present ->
//    gameoverlayrenderer -> dinput.dll -> EnterCriticalSection). Every device the game creates gets one reference of
//    ours; when the game lets go of its last one the device is unacquired (the wheel free for the game's next device)
//    and kept: a poll then fails with "not acquired". A few small objects per race stay allocated.
// The interfaces are patched through their vtables, which DirectInput shares between objects of one kind.
#ifndef UNICODE
#define UNICODE
#endif
#define DIRECTINPUT_VERSION 0x0700
#include <windows.h>
#include <mmsystem.h>
#include <dinput.h>
#include <cstdio>
#include <cstring>
#include "dinput_fix.hpp"

namespace
{
    using CreateFn = HRESULT( WINAPI * )( HINSTANCE, DWORD, LPDIRECTINPUTA *, LPUNKNOWN );
    using EnumFn = HRESULT( WINAPI * )( void *, DWORD, LPDIENUMDEVICESCALLBACKA, void *, DWORD );
    using CreateDeviceFn = HRESULT( WINAPI * )( void *, REFGUID, void **, LPUNKNOWN );
    using QueryFn = HRESULT( WINAPI * )( void *, REFIID, void ** );
    using InfoFn = HRESULT( WINAPI * )( void *, LPDIDEVICEINSTANCEA );
    using CreateEffectFn = HRESULT( WINAPI * )( void *, REFGUID, LPCDIEFFECT, void **, LPUNKNOWN );
    using SetParamsFn = HRESULT( WINAPI * )( void *, LPCDIEFFECT, DWORD );
    using StartFn = HRESULT( WINAPI * )( void *, DWORD, DWORD );

    CreateFn g_Create = nullptr;
    FILE * g_Trace = nullptr;
    float g_SpringScale = 1.f;
    void * g_Conditions[16] = {};   // condition effects (spring, ...) created on a single axis
    unsigned g_SetLogged = 0, g_StartLogged = 0;

    void Trace( const char * format, ... )
    {
        if (!g_Trace) return;
        va_list args; va_start( args, format ); std::vfprintf( g_Trace, format, args ); va_end( args );
        std::fputc( '\n', g_Trace ); std::fflush( g_Trace );
    }

    // Patched vtable slots and what was there before. Different kinds of objects (keyboard, mouse, a HID wheel, the
    // effects) may or may not share a vtable, so each hook finds its original through the object's own vtable.
    struct Slot { void ** table; unsigned slot; void * original; };
    Slot g_Slots[64];
    LONG g_SlotCount = 0;
    CRITICAL_SECTION g_Lock;

    template <typename F> F Original( void * object, unsigned slot )
    {
        void ** table = *static_cast<void ***>( object );
        const LONG n = g_SlotCount;
        for (LONG i = 0; i < n; ++i) if (g_Slots[i].table == table && g_Slots[i].slot == slot) return reinterpret_cast<F>( g_Slots[i].original );
        return nullptr;
    }

    // Puts `hook` into vtable slot `slot` of `object`, once per vtable.
    template <typename F> void Patch( void * object, unsigned slot, F hook )
    {
        void ** table = *static_cast<void ***>( object );
        EnterCriticalSection( &g_Lock );
        if (table[slot] != reinterpret_cast<void *>( hook ) && g_SlotCount < LONG( sizeof( g_Slots ) / sizeof( g_Slots[0] ) ))
        {
            DWORD old = 0;
            if (VirtualProtect( &table[slot], sizeof( void * ), PAGE_EXECUTE_READWRITE, &old ))
            {
                g_Slots[g_SlotCount] = {table, slot, table[slot]};
                InterlockedIncrement( &g_SlotCount );
                table[slot] = reinterpret_cast<void *>( hook );
                VirtualProtect( &table[slot], sizeof( void * ), old, &old );
            }
        }
        LeaveCriticalSection( &g_Lock );
    }

    bool Ascii( const char * s ) { for (; *s; ++s) if (static_cast<unsigned char>( *s ) >= 0x80) return false; return true; }

    void FixNames( DIDEVICEINSTANCEA & d )
    {
        const DWORD type = GET_DIDEVICE_TYPE( d.dwDevType );
        const char * name = type == DIDEVTYPE_KEYBOARD ? "Keyboard" : type == DIDEVTYPE_MOUSE ? "Mouse" : "Game controller";
        if (!Ascii( d.tszInstanceName )) lstrcpynA( d.tszInstanceName, name, MAX_PATH );
        if (!Ascii( d.tszProductName )) lstrcpynA( d.tszProductName, name, MAX_PATH );
    }

    bool SenseController( WORD vendor, WORD product ) { return vendor == 0x054C && (product == 0x0E45 || product == 0x0E46); }

    struct EnumContext { LPDIENUMDEVICESCALLBACKA callback; void * ref; };
    BOOL CALLBACK EnumHook( LPCDIDEVICEINSTANCEA device, LPVOID context )
    {
        auto * c = static_cast<EnumContext *>( context );
        DIDEVICEINSTANCEA copy{};
        std::memcpy( &copy, device, device->dwSize < sizeof( copy ) ? device->dwSize : sizeof( copy ) );
        FixNames( copy );
        // HID product GUIDs are {PID VID-0000-0000-0000-"PIDVID"}
        const bool hidden = SenseController( LOWORD( copy.guidProduct.Data1 ), HIWORD( copy.guidProduct.Data1 ) );
        Trace( "device type %08lx \"%s\" / \"%s\" ff %d%s", copy.dwDevType, copy.tszInstanceName, copy.tszProductName, (copy.dwDevType & DIDEVTYPE_HID) ? 1 : 0, hidden ? " (hidden)" : "" );
        return hidden ? DIENUM_CONTINUE : c->callback( &copy, c->ref );
    }
    HRESULT WINAPI EnumDevices( void * self, DWORD type, LPDIENUMDEVICESCALLBACKA callback, void * ref, DWORD flags )
    {
        EnumContext context{callback, ref};
        return Original<EnumFn>( self, 4 )( self, type, callback ? EnumHook : nullptr, &context, flags );
    }

    HRESULT WINAPI GetDeviceInfo( void * self, LPDIDEVICEINSTANCEA info )
    {
        const HRESULT r = Original<InfoFn>( self, 15 )( self, info );
        if (SUCCEEDED( r ) && info) FixNames( *info );
        return r;
    }

    const char * EffectName( REFGUID g )
    {
        static const char * const names[] = {"ConstantForce", "RampForce", "Square", "Sine", "Triangle", "SawtoothUp", "SawtoothDown",
                                             "Spring", "Damper", "Inertia", "Friction", "CustomForce"};
        const unsigned i = unsigned( g.Data1 - 0x13541C20 );
        return g.Data2 == 0x8E33 && i < 12 ? names[i] : "other";
    }

    void TraceEffect( const char * what, LPCDIEFFECT e, HRESULT r )
    {
        if (!g_Trace || !e) return;
        char axes[64] = "", dirs[64] = "";
        for (DWORD i = 0; i < e->cAxes && i < 4; ++i)
        {
            if (e->rgdwAxes) std::snprintf( axes + std::strlen( axes ), 16, "%lu ", e->rgdwAxes[i] );
            if (e->rglDirection) std::snprintf( dirs + std::strlen( dirs ), 16, "%ld ", e->rglDirection[i] );
        }
        Trace( "%s -> %08lx: flags %lx duration %lu gain %lu trigger %lx axes %lu [%s] dir [%s] envelope %d specific %lu bytes",
               what, static_cast<unsigned long>( r ), e->dwFlags, e->dwDuration, e->dwGain, e->dwTriggerButton, e->cAxes, axes, dirs, e->lpEnvelope ? 1 : 0, e->cbTypeSpecificParams );
        if (e->lpvTypeSpecificParams && e->cbTypeSpecificParams && e->cbTypeSpecificParams % sizeof( DICONDITION ) == 0 && e->cbTypeSpecificParams <= 2 * sizeof( DICONDITION ))
        {
            const auto * c = static_cast<const DICONDITION *>( e->lpvTypeSpecificParams );
            for (DWORD i = 0; i < e->cbTypeSpecificParams / sizeof( DICONDITION ); ++i)
                Trace( "   condition %lu: offset %ld coefficient %ld/%ld saturation %lu/%lu dead band %ld", i, c[i].lOffset, c[i].lPositiveCoefficient,
                       c[i].lNegativeCoefficient, c[i].dwPositiveSaturation, c[i].dwNegativeSaturation, c[i].lDeadBand );
        }
    }

    bool IsCondition( REFGUID g ) { return g.Data2 == 0x8E33 && g.Data1 >= 0x13541C27 && g.Data1 <= 0x13541C2A; }
    bool Tracked( void * effect ) { for (void * p : g_Conditions) if (p == effect) return true; return false; }
    void Track( void * effect ) { for (void *& p : g_Conditions) if (!p) { p = effect; return; } }

    // The game's two-axis condition as one on its first axis (cartesian), the first DICONDITION scaled.
    struct SingleAxis
    {
        DIEFFECT effect; DWORD axis; LONG direction; DICONDITION condition;
        LPCDIEFFECT Make( LPCDIEFFECT e )
        {
            if (!e || e->cAxes != 2 || e->cbTypeSpecificParams != 2 * sizeof( DICONDITION ) || !e->lpvTypeSpecificParams) return e;
            effect = *e;
            axis = (e->dwFlags & DIEFF_OBJECTOFFSETS) && e->rgdwAxes && e->rgdwAxes[0] < 0x100 ? e->rgdwAxes[0] : DIJOFS_X;
            direction = 0;
            condition = *static_cast<const DICONDITION *>( e->lpvTypeSpecificParams );
            const auto scale = [] ( long v, long limit ) { const double s = double( v ) * g_SpringScale; return LONG( s > limit ? limit : s < -limit ? -limit : s ); };
            condition.lPositiveCoefficient = scale( condition.lPositiveCoefficient, 10000 );
            condition.lNegativeCoefficient = scale( condition.lNegativeCoefficient, 10000 );
            condition.dwPositiveSaturation = DWORD( scale( LONG( condition.dwPositiveSaturation ), 10000 ) );
            condition.dwNegativeSaturation = DWORD( scale( LONG( condition.dwNegativeSaturation ), 10000 ) );
            effect.dwFlags = (e->dwFlags & ~(DIEFF_POLAR | DIEFF_SPHERICAL)) | DIEFF_CARTESIAN;
            effect.cAxes = 1; effect.rgdwAxes = &axis; effect.rglDirection = &direction;
            effect.cbTypeSpecificParams = sizeof( DICONDITION ); effect.lpvTypeSpecificParams = &condition;
            return &effect;
        }
    };

    HRESULT WINAPI SetParameters( void * self, LPCDIEFFECT e, DWORD flags )
    {
        SingleAxis single;
        if (Tracked( self )) e = single.Make( e );
        const HRESULT r = Original<SetParamsFn>( self, 6 )( self, e, flags );
        ++g_SetLogged;
        if (FAILED( r ) || g_SetLogged < 30 || g_SetLogged % 64 == 0) { char what[64]; std::snprintf( what, sizeof( what ), "SetParameters %p flags %lx", self, flags ); TraceEffect( what, e, r ); }
        return r;
    }
    HRESULT WINAPI Start( void * self, DWORD iterations, DWORD flags )
    {
        const HRESULT r = Original<StartFn>( self, 7 )( self, iterations, flags );
        if (FAILED( r ) || g_StartLogged < 40) { ++g_StartLogged; Trace( "Start %p x%lu flags %lx -> %08lx", self, iterations, flags, static_cast<unsigned long>( r ) ); }
        return r;
    }

    HRESULT WINAPI CreateEffect( void * self, REFGUID type, LPCDIEFFECT e, void ** out, LPUNKNOWN outer )
    {
        SingleAxis single;
        const LPCDIEFFECT use = IsCondition( type ) ? single.Make( e ) : e;
        HRESULT r = Original<CreateEffectFn>( self, 18 )( self, type, use, out, outer );
        if (FAILED( r ) && use != e) { Trace( "   single-axis %s refused (%08lx): the game's own", EffectName( type ), static_cast<unsigned long>( r ) ); r = Original<CreateEffectFn>( self, 18 )( self, type, e, out, outer ); }
        else if (SUCCEEDED( r ) && use != e && out && *out) Track( *out );
        char what[80]; std::snprintf( what, sizeof( what ), "CreateEffect %s%s", EffectName( type ), use != e && SUCCEEDED( r ) && Tracked( out ? *out : nullptr ) ? " (single axis)" : "" );
        TraceEffect( what, use != e && Tracked( out ? *out : nullptr ) ? use : e, r );
        if (SUCCEEDED( r ) && out && *out)
        {
            Trace( "   effect %p", *out );
            Patch( *out, 6, SetParameters );
            if (g_Trace) Patch( *out, 7, Start );
        }
        return r;
    }

    // The game's devices and the interfaces it asked them for (one object, one count), each holding one reference of ours.
    void * g_Kept[256] = {};
    LONG g_KeptCount = 0;
    bool Kept( void * p ) { const LONG n = g_KeptCount; for (LONG i = 0; i < n; ++i) if (g_Kept[i] == p) return true; return false; }
    void Keep( void * p ) { EnterCriticalSection( &g_Lock ); if (!Kept( p ) && g_KeptCount < LONG( sizeof( g_Kept ) / sizeof( g_Kept[0] ) )) { g_Kept[g_KeptCount] = p; InterlockedIncrement( &g_KeptCount ); } LeaveCriticalSection( &g_Lock ); }

    using ReleaseFn = ULONG( WINAPI * )( void * );
    using UnacquireFn = HRESULT( WINAPI * )( void * );
    ULONG WINAPI Release( void * self )
    {
        const ULONG r = Original<ReleaseFn>( self, 2 )( self );
        if (r == 1 && Kept( self ))
        {
            const HRESULT u = reinterpret_cast<UnacquireFn>( (*static_cast<void ***>( self ))[8] )( self );  // IDirectInputDevice::Unacquire
            Trace( "Release %p: the game's last reference, kept unacquired (%08lx)", self, static_cast<unsigned long>( u ) );
            return 0;
        }
        return r;
    }

    void PatchDevice( void * device, bool ff )
    {
        Patch( device, 15, GetDeviceInfo );
        Patch( device, 2, Release );
        if (ff) Patch( device, 18, CreateEffect );
    }

    HRESULT WINAPI QueryInterface( void * self, REFIID iid, void ** out )
    {
        const HRESULT r = Original<QueryFn>( self, 0 )( self, iid, out );
        Trace( "QueryInterface {%08lx-...} -> %08lx", iid.Data1, static_cast<unsigned long>( r ) );
        if (SUCCEEDED( r ) && out && *out && Kept( self )) Keep( *out ); // another interface of the same device: the same count
        if (SUCCEEDED( r ) && out && *out && (IsEqualIID( iid, IID_IDirectInputDevice2A ) || IsEqualIID( iid, IID_IDirectInputDevice7A )))
            PatchDevice( *out, true );
        return r;
    }

    HRESULT WINAPI CreateDevice( void * self, REFGUID guid, void ** out, LPUNKNOWN outer )
    {
        const HRESULT r = Original<CreateDeviceFn>( self, 3 )( self, guid, out, outer );
        if (SUCCEEDED( r ) && out && *out)
        {
            PatchDevice( *out, false ); Patch( *out, 0, QueryInterface );
            static_cast<IUnknown *>( *out )->AddRef(); Keep( *out );
        }
        Trace( "CreateDevice {%08lx-...} -> %08lx", guid.Data1, static_cast<unsigned long>( r ) );
        return r;
    }

    HRESULT WINAPI DirectInputCreateHook( HINSTANCE instance, DWORD version, LPDIRECTINPUTA * out, LPUNKNOWN outer )
    {
        const HRESULT r = g_Create( instance, version, out, outer );
        Trace( "DirectInputCreateA version %lx -> %08lx", version, static_cast<unsigned long>( r ) );
        if (SUCCEEDED( r ) && out && *out) { Patch( *out, 3, CreateDevice ); Patch( *out, 4, EnumDevices ); }
        return r;
    }

    // winmm joysticks: a number whose device is a Sense controller answers "unplugged". joyGetPosEx runs every frame, so
    // what each number holds comes from the game's own joyGetDevCapsA calls (its controller list) or one query of ours.
    using DevCapsFn = MMRESULT( WINAPI * )( UINT_PTR, LPJOYCAPSA, UINT );
    using PosExFn = MMRESULT( WINAPI * )( UINT, LPJOYINFOEX );
    DevCapsFn g_DevCaps = nullptr;
    PosExFn g_PosEx = nullptr;
    enum : char { Unasked, Shown, Hidden };
    volatile char g_Joysticks[16] = {};

    MMRESULT WINAPI JoyGetDevCaps( UINT_PTR id, LPJOYCAPSA caps, UINT size )
    {
        const MMRESULT r = g_DevCaps( id, caps, size );
        if (id >= 16) return r;
        const bool hidden = r == JOYERR_NOERROR && caps && size >= 2 * sizeof( WORD ) && SenseController( caps->wMid, caps->wPid );
        if (hidden && g_Joysticks[id] != Hidden) Trace( "joystick %u \"%s\" hidden", unsigned( id ), caps->szPname );
        g_Joysticks[id] = hidden ? Hidden : Shown;
        return hidden ? JOYERR_UNPLUGGED : r;
    }
    MMRESULT WINAPI JoyGetPosEx( UINT id, LPJOYINFOEX info )
    {
        if (id < 16 && g_Joysticks[id] == Unasked) { JOYCAPSA caps{}; JoyGetDevCaps( id, &caps, sizeof( caps ) ); }
        return id < 16 && g_Joysticks[id] == Hidden ? JOYERR_UNPLUGGED : g_PosEx( id, info );
    }

    // Replaces the game's import dll!name with hook; returns what was there (null: no such import).
    void * PatchImport( const char * dll, const char * name, void * hook )
    {
        auto * base = reinterpret_cast<unsigned char *>( GetModuleHandleW( nullptr ) );
        const auto * dos = reinterpret_cast<const IMAGE_DOS_HEADER *>( base );
        const auto * nt = reinterpret_cast<const IMAGE_NT_HEADERS *>( base + dos->e_lfanew );
        const auto & dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        if (!dir.VirtualAddress) return nullptr;
        for (auto * d = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR *>( base + dir.VirtualAddress ); d->Name; ++d)
        {
            if (lstrcmpiA( reinterpret_cast<const char *>( base + d->Name ), dll ) != 0 || !d->OriginalFirstThunk) continue;
            auto * names = reinterpret_cast<const IMAGE_THUNK_DATA *>( base + d->OriginalFirstThunk );
            auto * slots = reinterpret_cast<IMAGE_THUNK_DATA *>( base + d->FirstThunk );
            for (; names->u1.AddressOfData; ++names, ++slots)
            {
                if (IMAGE_SNAP_BY_ORDINAL( names->u1.Ordinal )) continue;
                const auto * byName = reinterpret_cast<const IMAGE_IMPORT_BY_NAME *>( base + names->u1.AddressOfData );
                if (std::strcmp( reinterpret_cast<const char *>( byName->Name ), name ) != 0) continue;
                DWORD old = 0;
                if (!VirtualProtect( &slots->u1.Function, sizeof( slots->u1.Function ), PAGE_READWRITE, &old )) return nullptr;
                void * previous = reinterpret_cast<void *>( slots->u1.Function );
                slots->u1.Function = reinterpret_cast<decltype( slots->u1.Function )>( hook );
                VirtualProtect( &slots->u1.Function, sizeof( slots->u1.Function ), old, &old );
                return previous;
            }
        }
        return nullptr;
    }
}

bool dinput_fix::install( const wchar_t * trace, float springScale )
{
    g_SpringScale = springScale > 0.f && springScale <= 8.f ? springScale : 1.f;
    InitializeCriticalSection( &g_Lock );
    if (trace) g_Trace = _wfopen( trace, L"a" );
    g_Create = reinterpret_cast<CreateFn>( PatchImport( "DINPUT.dll", "DirectInputCreateA", reinterpret_cast<void *>( &DirectInputCreateHook ) ) );
    // both or neither: a hidden number must answer "unplugged" to the position reads too
    g_DevCaps = reinterpret_cast<DevCapsFn>( PatchImport( "WINMM.dll", "joyGetDevCapsA", reinterpret_cast<void *>( &JoyGetDevCaps ) ) );
    if (g_DevCaps) g_PosEx = reinterpret_cast<PosExFn>( PatchImport( "WINMM.dll", "joyGetPosEx", reinterpret_cast<void *>( &JoyGetPosEx ) ) );
    if (g_DevCaps && !g_PosEx) PatchImport( "WINMM.dll", "joyGetDevCapsA", reinterpret_cast<void *>( g_DevCaps ) );
    Trace( "--- dinput_fix installed (pid %lu), spring x%.2f, DirectInput %d, winmm joysticks %d", GetCurrentProcessId(), g_SpringScale, g_Create ? 1 : 0, g_PosEx ? 1 : 0 );
    return g_Create != nullptr;
}

