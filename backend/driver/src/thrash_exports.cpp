// THRASH entry points.

#include <windows.h>

#include <cstdint>
#include <cstring>

#include "driver.h"
#include "render_thread.hpp"

#include <algorithm>
#include <string>
#include <unordered_set>
#include <vector>

HMODULE g_Module = nullptr;

// The render thread (render_thread.hpp): Run waits for a call's turn and result, Queue copies what the call reads from
// the caller (data) and goes on. With the thread off (VrRenderThread=0) both call straight through, as before.
namespace
{
    using dx11z::RenderThread;
    std::uint64_t g_FrontFlips = 0; // THRASH_pageflip calls, on the game thread
    std::int64_t g_XrBeginDone = 0;  // when NL_XrBegin came back to the game thread (frame trace)
    std::int64_t g_MainBegin = 0, g_MainEnd = 0; // NL_BeginOwner / NL_EndOwner on the game thread (frame trace)
    std::atomic<std::uint32_t> g_EndRejected{ 0 }; // NL_EndOwner: a rejection the render thread found, for the next call
    bool g_TwoUv = false; // setstate 0x2A as the game set it: the vertex stride (Driver::VertexStride) of the draws it queues

    // The observer names its (the game's) thread in an owner's identity and the consumer checks it against the thread
    // the driver runs on: with the render thread that is this one, so the caller's id is swapped in and back out.
    void ToRenderThread( nfs5_live::Identity & identity, DWORD caller ) { if (identity.thread == caller) identity.thread = ::GetCurrentThreadId(); }
    void ToCaller( nfs5_live::Identity & identity, DWORD caller ) { if (identity.thread == ::GetCurrentThreadId()) identity.thread = caller; }

    // Answers the render thread publishes for the game thread to take without waiting: the last flip's stage times
    // (NL_LastFlipStages, statistics) and the last small frame read (the sun's glare block, already a frame or two
    // old in Driver::ReadRectAsync, now one more).
    SRWLOCK g_AnswerLock = SRWLOCK_INIT;
    volatile LONG g_SunReference = 0; // NL_SetSunRect flag 2: the next small read is the lens flare's reference block
    double g_FlipStages[dx11z::Driver::FlipStages] = {};
    struct SmallRead { int width = 0, height = 0, result = 0; std::size_t bytes = 0; std::uint8_t data[32 * 32 * 4]; } g_SmallRead;

    std::int64_t g_SyncTicks = 0; // QPC ticks the game thread waited in Run (frame trace)

    template <class F> auto Run( F && f ) -> decltype( f() )
    {
        auto & thread = RenderThread::Get();
        if (!thread.Active()) return f();
        struct Clock { LARGE_INTEGER t0; Clock() { ::QueryPerformanceCounter( &t0 ); } ~Clock() { LARGE_INTEGER t1; ::QueryPerformanceCounter( &t1 ); g_SyncTicks += t1.QuadPart - t0.QuadPart; } } clock;
        return thread.Call( std::forward<F>( f ) );
    }

    template <class F> void Queue( F && f, const void * data = nullptr, std::size_t bytes = 0 )
    {
        auto & thread = RenderThread::Get();
        if (thread.Active()) thread.Post( std::forward<F>( f ), data, bytes );
        else f( static_cast<const std::uint8_t *>( data ) );
    }

    // The texture handles the game holds (talloc .. tfree), for settexture's answer without asking the render thread.
    SRWLOCK g_HandleLock = SRWLOCK_INIT;
    std::unordered_set<std::uintptr_t> g_Handles;
    void HandleAdd( const void * t ) { if (!t) return; AcquireSRWLockExclusive( &g_HandleLock ); g_Handles.insert( reinterpret_cast<std::uintptr_t>( t ) ); ReleaseSRWLockExclusive( &g_HandleLock ); }
    void HandleRemove( const void * t ) { AcquireSRWLockExclusive( &g_HandleLock ); g_Handles.erase( reinterpret_cast<std::uintptr_t>( t ) ); ReleaseSRWLockExclusive( &g_HandleLock ); }
    void HandlesClear() { AcquireSRWLockExclusive( &g_HandleLock ); g_Handles.clear(); ReleaseSRWLockExclusive( &g_HandleLock ); }
    bool HandleHeld( std::uintptr_t t ) { AcquireSRWLockShared( &g_HandleLock ); const bool held = g_Handles.count( t ) != 0; ReleaseSRWLockShared( &g_HandleLock ); return held; }

    // What Driver::SetTexture / Driver::SetState answer, from the arguments alone (keep in step with them).
    std::intptr_t TextureAnswer( std::uintptr_t handle ) { return handle < 16 || HandleHeld( handle ) ? 1 : 0; }
    std::intptr_t StateAnswer( std::uint32_t id, std::uintptr_t value )
    {
        const std::uint32_t v = static_cast<std::uint32_t>( value );
        switch (id & 0xFFFF)
        {
            case 1: return TextureAnswer( value );
            case 2: case 4: case 6: case 7: return v <= 2 ? 1 : 0;
            case 0x0A: return v == 0 || v == 2 ? 1 : 0;
            case 0x0B: return v == 0 || v == 1 || v == 3 ? 1 : 0;
            case 0x0C: case 0x10: case 0x11: case 0x31: case 0x32: case 0x33: return 0;
            case 0x0D: case 0x41: case 0x42: return v <= 2 ? 1 : 0;
            case 0x15: return v == 0 || v == 1 || v == 2 || v == 4 || v == 8 ? 1 : 0;
            case 0x25: case 0x26: case 0x3F: case 0x193: return 0;
            case 0x38: case 0x68: return v <= 3 ? 1 : 0;
            default: return 1;
        }
    }

    // Hybrid CPUs: the logical processors of the fastest efficiency class (empty: one kind of core).
    std::vector<ULONG> FastCpuSets()
    {
        std::vector<ULONG> fast;
        ULONG bytes = 0;
        ::GetSystemCpuSetInformation( nullptr, 0, &bytes, ::GetCurrentProcess(), 0 );
        std::vector<unsigned char> buffer( bytes );
        if (!bytes || !::GetSystemCpuSetInformation( reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>( buffer.data() ), bytes, &bytes, ::GetCurrentProcess(), 0 )) return fast;
        unsigned char lowest = 255, top = 0;
        for (ULONG at = 0; at < bytes;)
        {
            const auto * info = reinterpret_cast<const SYSTEM_CPU_SET_INFORMATION *>( buffer.data() + at );
            if (!info->Size) break;
            if (info->Type == CpuSetInformation && info->CpuSet.Group == 0)
            {
                const auto c = info->CpuSet.EfficiencyClass;
                lowest = std::min( lowest, c );
                if (c > top) { top = c; fast.clear(); }
                if (c == top) fast.push_back( info->CpuSet.Id );
            }
            at += info->Size;
        }
        if (lowest == top) fast.clear();
        return fast;
    }
}

namespace dx11z
{
    void RenderThread::Start()
    {
        static SRWLOCK once = SRWLOCK_INIT;
        AcquireSRWLockExclusive( &once );
        if (m_State.load() == 0)
        {
            char path[MAX_PATH] = {};
            ::GetModuleFileNameA( nullptr, path, MAX_PATH );
            std::string ini = path;
            const std::size_t slash = ini.find_last_of( "\\/" );
            ini = (slash != std::string::npos ? ini.substr( 0, slash + 1 ) : std::string()) + "nfs5_enhanced.ini";
            const bool on = ::GetPrivateProfileIntA( "Dx11", "VrRenderThread", 1, ini.c_str() ) != 0;
            const bool fastCores = ::GetPrivateProfileIntA( "Dx11", "VrPerformanceCores", 1, ini.c_str() ) != 0;
            int state = 1;
            if (on)
            {
                m_Ring = static_cast<std::uint8_t *>( ::VirtualAlloc( nullptr, Capacity, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE ) );
                m_WakeEvent = ::CreateEventA( nullptr, FALSE, FALSE, nullptr );
                HANDLE thread = m_Ring && m_WakeEvent ? ::CreateThread( nullptr, 0, &Main, this, CREATE_SUSPENDED, &m_WorkerId ) : nullptr;
                if (thread)
                {
                    // The game thread and the render thread on the performance cores (see Driver::PreferPerformanceCores).
                    const auto fast = fastCores ? FastCpuSets() : std::vector<ULONG>();
                    if (!fast.empty())
                    {
                        ::SetThreadSelectedCpuSets( ::GetCurrentThread(), fast.data(), ULONG( fast.size() ) );
                        ::SetThreadSelectedCpuSets( thread, fast.data(), ULONG( fast.size() ) );
                    }
                    ::SetThreadDescription( thread, L"NFS5 VR render" );
                    ::ResumeThread( thread );
                    ::CloseHandle( thread );
                    state = 2;
                }
            }
            m_State.store( state, std::memory_order_release );
        }
        ReleaseSRWLockExclusive( &once );
    }
}

template<class T>static bool liveInput(const T*p,std::uint32_t bytes,T&out){SIZE_T read=0;return p&&bytes==sizeof(T)&&ReadProcessMemory(GetCurrentProcess(),p,&out,sizeof(T),&read)&&read==sizeof(T);}

extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_Configure(const nfs5_live::Config*p,std::uint32_t bytes){return Run([&]()->std::uint32_t{const DWORD saved=GetLastError();std::uint32_t r=nfs5_live::BadAbi;try{nfs5_live::Config copy;if(liveInput(p,bytes,copy))r=dx11z::Driver::GetInstance().NativeConfigure(copy);}catch(...){r=nfs5_live::Device;}SetLastError(saved);return r;});}
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_BeginOwner(const nfs5_live::Owner*p,std::uint32_t bytes){{LARGE_INTEGER t;QueryPerformanceCounter(&t);g_MainBegin=t.QuadPart;}const DWORD caller=GetCurrentThreadId();return Run([&]()->std::uint32_t{const DWORD saved=GetLastError();std::uint32_t r=nfs5_live::BadAbi;try{nfs5_live::Owner copy;if(liveInput(p,bytes,copy)){ToRenderThread(copy.identity,caller);r=dx11z::Driver::GetInstance().NativeBegin(copy);}}catch(...){r=nfs5_live::Device;}SetLastError(saved);return r;});}
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_BindOwner(const nfs5_live::Owner*p,std::uint32_t bytes){const DWORD caller=GetCurrentThreadId();return Run([&]()->std::uint32_t{const DWORD saved=GetLastError();std::uint32_t r=nfs5_live::BadAbi;try{nfs5_live::Owner copy;if(liveInput(p,bytes,copy)){ToRenderThread(copy.identity,caller);r=dx11z::Driver::GetInstance().NativeBind(copy);}}catch(...){r=nfs5_live::Device;}SetLastError(saved);return r;});}
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_AppendNative(const nfs5_live::Command*p,std::uint32_t bytes){const DWORD caller=GetCurrentThreadId();return Run([&]()->std::uint32_t{const DWORD saved=GetLastError();std::uint32_t r=nfs5_live::BadAbi;try{nfs5_live::Command copy;if(liveInput(p,bytes,copy)){ToRenderThread(copy.owner,caller);r=dx11z::Driver::GetInstance().NativeAppend(copy);}}catch(...){r=nfs5_live::Device;}SetLastError(saved);return r;});}
// NL_EndOwner without waiting for the render thread to draw the main view (it waited ~0.65 ms a frame): the answer is Ok;
// a rejection found on the render thread aborts that owner there and comes back with the next call (the observer then
// aborts and stops, a frame later than before). Unknown (nothing appended, a statistic) is not reported.
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_EndOwner(const nfs5_live::Owner*p,std::uint32_t bytes){{LARGE_INTEGER t;QueryPerformanceCounter(&t);g_MainEnd=t.QuadPart;}const DWORD caller=GetCurrentThreadId();
 if(!RenderThread::Get().Active())return Run([&]()->std::uint32_t{const DWORD saved=GetLastError();std::uint32_t r=nfs5_live::BadAbi;try{nfs5_live::Owner copy;if(liveInput(p,bytes,copy)){ToRenderThread(copy.identity,caller);r=dx11z::Driver::GetInstance().NativeEnd(copy);}}catch(...){r=nfs5_live::Device;}SetLastError(saved);return r;});
 nfs5_live::Owner copy;if(!liveInput(p,bytes,copy))return nfs5_live::BadAbi;
 Queue([copy,caller](const std::uint8_t*)mutable{std::uint32_t r=nfs5_live::Device;try{ToRenderThread(copy.identity,caller);r=dx11z::Driver::GetInstance().NativeEnd(copy);}catch(...){}
  if(r!=nfs5_live::Ok&&r!=nfs5_live::Unknown){try{dx11z::Driver::GetInstance().NativeAbort(copy.identity.session,copy.identity.ownerSerial);}catch(...){}g_EndRejected.store(r);}});
 const std::uint32_t late=g_EndRejected.exchange(0);return late?late:nfs5_live::Ok;}
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_AbortOwner(std::uint64_t session,std::uint64_t owner){Queue([session,owner](const std::uint8_t*){try{dx11z::Driver::GetInstance().NativeAbort(session,owner);}catch(...){}});return nfs5_live::Ok;} // answer not looked at
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_LocateOwner(nfs5_live::Owner*p,std::uint32_t bytes){const DWORD caller=GetCurrentThreadId();return Run([&]()->std::uint32_t{const DWORD saved=GetLastError();std::uint32_t r=nfs5_live::BadAbi;try{nfs5_live::Owner copy;if(liveInput(p,bytes,copy)){ToRenderThread(copy.identity,caller);r=dx11z::Driver::GetInstance().NativeLocate(copy);ToCaller(copy.identity,caller);if(r==nfs5_live::Ok){SIZE_T wrote=0;if(!WriteProcessMemory(GetCurrentProcess(),p,&copy,sizeof(copy),&wrote)||wrote!=sizeof(copy))r=nfs5_live::BadAbi;}}}catch(...){r=nfs5_live::Device;}SetLastError(saved);return r;});}
// The HUD begins (domain 1): with the render thread on, the game's HUD layout is read here, once a frame, and handed over.
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_PresentationDomain(std::uint32_t domain,std::uint64_t serial){
 static std::uint64_t hudFlip=~0ull;
 if(domain==1&&hudFlip!=g_FrontFlips&&RenderThread::Get().Active()){hudFlip=g_FrontFlips;const auto read=dx11z::Driver::ReadHudLayoutMemory();
  Queue([domain,serial,read](const std::uint8_t*){try{auto&d=dx11z::Driver::GetInstance();d.SetHudLayoutRead(read);d.NativePresentation(domain,serial);}catch(...){}});}
 else Queue([domain,serial](const std::uint8_t*){try{dx11z::Driver::GetInstance().NativePresentation(domain,serial);}catch(...){}});
 return nfs5_live::Ok;} // the observer does not look at the answer
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_Recenter(){return Run([&]()->std::uint32_t{const DWORD saved=GetLastError();std::uint32_t r=nfs5_live::Device;try{r=dx11z::Driver::GetInstance().NativeRecenter();}catch(...){}SetLastError(saved);return r;});}
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_StopXR(){return Run([&]()->std::uint32_t{const DWORD saved=GetLastError();std::uint32_t r=nfs5_live::Device;try{r=dx11z::Driver::GetInstance().NativeStopXR();}catch(...){}SetLastError(saved);return r;});}
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_RequestSnapshot(){Queue([](const std::uint8_t*){try{dx11z::Driver::GetInstance().NativeSnapshot();}catch(...){}});return nfs5_live::Ok;} // answer not looked at
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_Counters(nfs5_live::Counters*p,std::uint32_t bytes){return Run([&]()->std::uint32_t{const DWORD saved=GetLastError();std::uint32_t r=nfs5_live::BadAbi;if(p&&bytes==sizeof(*p)){const auto copy=dx11z::Driver::GetInstance().NativeCounters();SIZE_T wrote=0;if(WriteProcessMemory(GetCurrentProcess(),p,&copy,sizeof(copy),&wrote)&&wrote==sizeof(copy))r=nfs5_live::Ok;}SetLastError(saved);return r;});}

extern "C" __declspec(dllexport) std::uint32_t __stdcall NFW_ObserveCPU(nfw_backend::Snapshot *out,std::uint32_t bytes)
{
    return Run([&]()->std::uint32_t{
    const DWORD saved=::GetLastError();std::uint32_t result=0;
    if(out&&bytes==sizeof(*out))result=dx11z::Driver::GetInstance().ObserveCPU(*out);
    ::SetLastError(saved);return result;
});
}
extern "C" __declspec(dllexport) std::uint32_t __stdcall NFW_QueryTexture(std::uint32_t handle,nfw_backend::Texture *out,std::uint32_t bytes)
{
    return Run([&]()->std::uint32_t{
    const DWORD saved=::GetLastError();std::uint32_t result=0;
    if(out&&bytes==sizeof(*out))result=dx11z::Driver::GetInstance().ObserveTexture(handle,*out);
    ::SetLastError(saved);return result;
});
}

extern "C" __declspec(dllexport) std::uint32_t __stdcall NFW_RetainTexture(std::uint32_t handle,std::uint64_t identity,std::uint64_t revision,nfw_backend::Texture *out,std::uint32_t bytes)
{
    return Run([&]()->std::uint32_t{
    const DWORD saved=::GetLastError();std::uint32_t result=0;
    if(out&&bytes==sizeof(*out))result=dx11z::Driver::GetInstance().RetainTexture(handle,identity,revision,*out);
    ::SetLastError(saved);return result;
});
}

namespace
{
    // The observer export above does not bind, upload, flush or draw.
    using dx11z::Driver;

    constexpr std::uint32_t DEFAULT_SPRITE_STRIDE = 32;
    constexpr std::uint32_t STATE_SPRITE_STRIDE = 0x1E;

    Driver & Get()
    {
        return Driver::GetInstance();
    }

    std::vector<std::uint8_t> & RawCopy()
    {
        thread_local std::vector<std::uint8_t> copy;
        return copy;
    }


    const std::uint8_t * Bytes(
        const void * pointer
    )
    {
        return static_cast<const std::uint8_t *>(pointer);
    }


    // 'drawsprite' builds a quad from the top left and bottom right corners.
    void DrawSprite(
        const void * first,
        const void * second
    )
    {
        if (first == nullptr || second == nullptr)
            return;

        const Driver & driver = Get();
        const std::uint32_t stride = driver.VertexStride();

        std::uint8_t top_right[40];
        std::uint8_t bottom_left[40];
        std::memcpy( top_right, second, stride );
        std::memcpy( bottom_left, second, stride );

        const auto * a = static_cast<const float *>(first);
        auto * tr = reinterpret_cast<float *>(top_right);
        auto * bl = reinterpret_cast<float *>(bottom_left);

        tr[1] = a[1];
        tr[7] = a[7];
        bl[0] = a[0];
        bl[6] = a[6];

        const std::uint8_t * corners[4] = { Bytes( first ), top_right, Bytes( second ), bottom_left };
        Get().DrawPolygon( corners, 4 );
    }
}

extern "C"
{
    void * __stdcall THRASH_about()
    {
        return Run( [&]() -> void * {
            return Get().About();
        } );
    }


    int __stdcall THRASH_init()
    {
        return Run( [&]() -> int {
            return Get().Init();
        } );
    }


    int __stdcall THRASH_is()
    {
        return Run( [&]() -> int {
            return Get().Is();
        } );
    }


    int __stdcall THRASH_selectdisplay(
        int display
    )
    {
        return Run( [&]() -> int {
            return Get().SelectDisplay( display );
        } );
    }


    int __stdcall THRASH_setvideomode(
        int mode,
        int buffers,
        int depth
    )
    {
        return Run( [&]() -> int {
            return Get().SetVideoMode( mode, buffers, depth );
        } );
    }


    int __stdcall THRASH_restore()
    {
        return Run( [&]() -> int {
            return Get().Restore();
        } );
    }


    int __stdcall THRASH_window(
        int window
    )
    {
        return Run( [&]() -> int {
            return Get().Window( window );
        } );
    }


    void __stdcall THRASH_clearwindow()
    {
        Queue( []( const std::uint8_t * ) { Get().ClearWindow(); } );
    }


    int __stdcall THRASH_clip(
        int x0,
        int y0,
        int x1,
        int y1
    )
    {
        Queue( [x0, y0, x1, y1]( const std::uint8_t * ) { Get().Clip( x0, y0, x1, y1 ); } );
        return 1; // as Driver::Clip
    }


    int __stdcall THRASH_flushwindow()
    {
        Queue( []( const std::uint8_t * ) { Get().FlushWindow(); } );
        return 1; // as Driver::FlushWindow
    }


    void __stdcall THRASH_pageflip()
    {
        ++g_FrontFlips;
        Driver::FrontFrame front;
        {
            LARGE_INTEGER t; ::QueryPerformanceCounter( &t ); ULONG64 c = 0; ::QueryThreadCycleTime( ::GetCurrentThread(), &c );
            front = { g_XrBeginDone, t.QuadPart, g_SyncTicks, g_MainBegin, g_MainEnd, c };
        }
        Queue( [front]( const std::uint8_t * )
        {
            Get().SetFrontFrame( front );
            Get().PageFlip();
            double stages[Driver::FlipStages];
            Get().LastFlipStages( stages );
            AcquireSRWLockExclusive( &g_AnswerLock ); std::memcpy( g_FlipStages, stages, sizeof( stages ) ); ReleaseSRWLockExclusive( &g_AnswerLock );
        } );
    }


    int __stdcall THRASH_sync(
        int mode
    )
    {
        Queue( [mode]( const std::uint8_t * ) { Get().Sync( mode ); } );
        return 0; // as Driver::Sync
    }


    void __stdcall THRASH_idle()
    {}


    void * __stdcall THRASH_lockwindow()
    {
        return Run( [&]() -> void * {
            return Get().LockWindow();
        } );
    }


    int __stdcall THRASH_unlockwindow(
        void * lock
    )
    {
        return Run( [&]() -> int {
            return Get().UnlockWindow( static_cast<dx11z::LockInfo *>(lock) );
        } );
    }


    int __stdcall THRASH_readrect(
        int x,
        int y,
        int width,
        int height,
        void * out
    )
    {
        // The lens flare's reference block (NL_SetSunRect flag 2, once a race): read exactly, from the frame as it is now -
        // the published copy is another frame's block, and every later glare read is compared with this one. It is not
        // published: the next glare read is to see the world over the sun, not the reference itself.
        if (out != nullptr && width > 0 && height > 0 && InterlockedExchange( &g_SunReference, 0 ))
            return Run( [&]() -> int { return Get().ReadRect( x, y, width, height, out, true ); } );
        // A small block (the sun's glare, 4x4, every frame): read on the render thread in turn into the published copy,
        // the game gets the last one finished at once; the first read of a size, and any other read, waits as before.
        if (RenderThread::Get().Active() && out != nullptr && width > 0 && height > 0 && width * height <= 32 * 32)
        {
            AcquireSRWLockShared( &g_AnswerLock );
            const bool have = g_SmallRead.width == width && g_SmallRead.height == height;
            int result = 0;
            if (have) { std::memcpy( out, g_SmallRead.data, g_SmallRead.bytes ); result = g_SmallRead.result; }
            ReleaseSRWLockShared( &g_AnswerLock );
            if (have)
            {
                Queue( [x, y, width, height]( const std::uint8_t * )
                {
                    std::uint8_t block[32 * 32 * 4];
                    const int r = Get().ReadRect( x, y, width, height, block );
                    AcquireSRWLockExclusive( &g_AnswerLock );
                    g_SmallRead.width = width; g_SmallRead.height = height; g_SmallRead.result = r;
                    g_SmallRead.bytes = std::size_t( width ) * std::size_t( height ) * Get().FramePixelBytes();
                    std::memcpy( g_SmallRead.data, block, g_SmallRead.bytes );
                    ReleaseSRWLockExclusive( &g_AnswerLock );
                } );
                return result;
            }
            return Run( [&]() -> int
            {
                    const int r = Get().ReadRect( x, y, width, height, out );
                    AcquireSRWLockExclusive( &g_AnswerLock );
                    g_SmallRead.width = width; g_SmallRead.height = height; g_SmallRead.result = r;
                    g_SmallRead.bytes = std::size_t( width ) * std::size_t( height ) * Get().FramePixelBytes();
                    std::memcpy( g_SmallRead.data, out, g_SmallRead.bytes );
                    ReleaseSRWLockExclusive( &g_AnswerLock );
                    return r;
        } );
        }
        return Run( [&]() -> int { return Get().ReadRect( x, y, width, height, out ); } );
    }


    int __stdcall THRASH_writerect(
        int x,
        int y,
        int width,
        int height,
        const void * in
    )
    {
        return Run( [&]() -> int {
            return Get().WriteRect( x, y, width, height, in );
        } );
    }


    void * __stdcall THRASH_talloc(
        int width,
        int height,
        int format,
        int palette_format,
        int mips
    )
    {
        return Run( [&]() -> void * {
            void * t = Get().TextureAlloc( width, height, format, palette_format, mips );
            HandleAdd( t );
            return t;
        } );
    }


    void * __stdcall THRASH_tupdate(
        void * texture,
        const void * pixels,
        const std::uint32_t * palette
    )
    {
        return Run( [&]() -> void * {
            if (texture == nullptr)
            {
                return nullptr;
            }
            return Get().TextureUpdate( static_cast<dx11z::Texture *>(texture), pixels, palette ) != 0 ? texture : nullptr;
        } );
    }


    int __stdcall THRASH_tfree(
        void * texture
    )
    {
        HandleRemove( texture );
        return Run( [&]() -> int { return Get().TextureFree( static_cast<dx11z::Texture *>(texture) ); } );
    }


    int __stdcall THRASH_treset()
    {
        HandlesClear();
        return Run( [&]() -> int { return Get().TextureReset(); } );
    }


    int __stdcall THRASH_settexture(
        std::uintptr_t handle
    )
    {
        Queue( [handle]( const std::uint8_t * ) { Get().SetTexture( handle ); } );
        return TextureAnswer( handle );
    }


    std::intptr_t __stdcall THRASH_setstate(
        std::uint32_t id,
        std::uintptr_t value
    )
    {
        const std::intptr_t result = StateAnswer( id, value );
        const std::uint32_t state = id & 0xFFFF;
        if (state == 0x2A) g_TwoUv = value != 0;
        const auto set = [id]( std::uintptr_t v )
        {
            if (Get().SetState( id, v ) == 0) Get().Trace( "setstate %X %X returned 0", id, static_cast<unsigned>(v) );
        };
        if (state == 0x1B3 && value != 0)
        {
            // A raw TL batch: { primitive, fvf, vertices, vertex count (u16), indices, index count (u16) }, all of it
            // copied (the game reuses its buffers); the render thread draws from the copy.
            const auto * d = reinterpret_cast<const std::uint32_t *>( value );
            const std::size_t stride = (d[1] & 0xF00) == 0x200 ? 40 : 32, vertices = d[2] ? std::size_t( d[3] & 0xFFFF ) * stride : 0,
                indices = d[4] ? std::size_t( d[5] & 0xFFFF ) * 2 : 0;
            if (!RenderThread::Get().Active()) { set( value ); return result; }
            std::vector<std::uint8_t> & copy = RawCopy();
            copy.resize( 24 + vertices + indices );
            std::memcpy( copy.data(), d, 24 );
            if (vertices) std::memcpy( copy.data() + 24, reinterpret_cast<const void *>( std::uintptr_t( d[2] ) ), vertices );
            if (indices) std::memcpy( copy.data() + 24 + vertices, reinterpret_cast<const void *>( std::uintptr_t( d[4] ) ), indices );
            Queue( [set, vertices, indices]( const std::uint8_t * data )
            {
                std::uint32_t description[6];
                std::memcpy( description, data, 24 );
                description[2] = vertices ? std::uint32_t( reinterpret_cast<std::uintptr_t>( data + 24 ) ) : 0;
                description[4] = indices ? std::uint32_t( reinterpret_cast<std::uintptr_t>( data + 24 + vertices ) ) : 0;
                set( reinterpret_cast<std::uintptr_t>( description ) );
            }, copy.data(), copy.size() );
        }
        else if ((state == 0x13 || state == 0x14 || state == 0x69) && value != 0)
        {
            // Callback table / fog table: read from the game's memory when set.
            const std::size_t bytes = state == 0x13 ? 8 * sizeof( std::uint32_t ) : 256;
            Queue( [set]( const std::uint8_t * data ) { set( reinterpret_cast<std::uintptr_t>( data ) ); }, reinterpret_cast<const void *>( value ), bytes );
        }
        else Queue( [set, value]( const std::uint8_t * ) { set( value ); } );
        return result;
    }


    std::intptr_t __stdcall THRASH_getstate(
        std::uint32_t id
    )
    {
        return Run( [&]() -> std::intptr_t {
            return Get().GetState( id );
        } );
    }

    // Triangles.

    void __stdcall THRASH_drawtri(
        const void * a,
        const void * b,
        const void * c
    )
    {
        Run( [&]() {
            const std::uint8_t * corners[3] = { Bytes( a ), Bytes( b ), Bytes( c ) };
            Get().DrawPolygon( corners, 3 );
        } );
    }


    void __stdcall THRASH_drawtrimesh(
        int count,
        const void * vertices,
        const int * indices
    )
    {
        Run( [&]() {
            Get().DrawTriangles( Bytes( vertices ), indices, count, 3 );
        } );
    }


    void __stdcall THRASH_drawtristrip_indexed(
        int count,
        const void * vertices,
        const int * indices
    )
    {
        Run( [&]() {
            Get().DrawStrip( Bytes( vertices ), indices, count, false );
        } );
    }


    void __stdcall THRASH_drawtristrip_plain(
        int count,
        const void * vertices
    )
    {
        Run( [&]() {
            Get().DrawStrip( Bytes( vertices ), nullptr, count, false );
        } );
    }


    void __stdcall THRASH_drawtrifan_indexed(
        int count,
        const void * vertices,
        const int * indices
    )
    {
        Run( [&]() {
            Get().DrawStrip( Bytes( vertices ), indices, count, true );
        } );
    }


    void __stdcall THRASH_drawtrifan_plain(
        int count,
        const void * vertices
    )
    {
        Run( [&]() {
            Get().DrawStrip( Bytes( vertices ), nullptr, count, true );
        } );
    }

    // Quads and sprites.

    void __stdcall THRASH_drawquad(
        const void * a,
        const void * b,
        const void * c,
        const void * d
    )
    {
        Run( [&]() {
            const std::uint8_t * corners[4] = { Bytes( a ), Bytes( b ), Bytes( c ), Bytes( d ) };
            Get().DrawPolygon( corners, 4 );
        } );
    }


    void __stdcall THRASH_drawquadmesh(
        int count,
        const void * vertices,
        const int * indices
    )
    {
        // The HUD's quads (~28 a frame): queued with their vertices and indices, not waited for (the first one waited
        // for the render thread to finish the whole main view).
        if (!RenderThread::Get().Active() || vertices == nullptr || count <= 0)
        {
            Run( [&]() { Get().DrawQuads( Bytes( vertices ), indices, count ); } );
            return;
        }
        const std::size_t stride = g_TwoUv ? 40 : 32, n = std::size_t( count ) * 4;
        int last = int( n ) - 1;
        if (indices) { last = 0; for (std::size_t k = 0; k < n; ++k) last = std::max( last, indices[k] ); }
        if (last < 0 || last > 0xFFFF) { Run( [&]() { Get().DrawQuads( Bytes( vertices ), indices, count ); } ); return; }
        const std::size_t vertexBytes = std::size_t( last + 1 ) * stride, indexBytes = indices ? n * sizeof( int ) : 0;
        std::vector<std::uint8_t> & copy = RawCopy();
        copy.resize( vertexBytes + indexBytes );
        std::memcpy( copy.data(), vertices, vertexBytes );
        if (indexBytes) std::memcpy( copy.data() + vertexBytes, indices, indexBytes );
        Queue( [count, vertexBytes, indexBytes]( const std::uint8_t * data )
        {
            Get().DrawQuads( data, indexBytes ? reinterpret_cast<const int *>( data + vertexBytes ) : nullptr, count );
        }, copy.data(), copy.size() );
    }


    void __stdcall THRASH_drawsprite(
        const void * first,
        const void * second
    )
    {
        Run( [&]() {
            DrawSprite( first, second );
        } );
    }


    void __stdcall THRASH_drawspritemesh(
        int count,
        const void * vertices,
        const int * indices
    )
    {
        Run( [&]() {
            if (vertices == nullptr || indices == nullptr)
                return;

            std::intptr_t stride = Get().GetState( STATE_SPRITE_STRIDE );

            if (stride <= 0)
            {
                stride = DEFAULT_SPRITE_STRIDE;
            }

            for (int i = 0; i < count; ++i)
            {
                DrawSprite( Bytes( vertices ) + indices[i * 2] * stride, Bytes( vertices ) + indices[i * 2 + 1] * stride );
            }
        } );
    }

    // Lines and points.

    void __stdcall THRASH_drawline(
        const void * a,
        const void * b
    )
    {
        Run( [&]() {
            if (a == nullptr || b == nullptr)
                return;

            // Two vertices in a scratch array so the line path can index them.
            std::uint8_t pair[80];
            const std::uint32_t stride = Get().VertexStride();
            std::memcpy( pair, a, stride );
            std::memcpy( pair + stride, b, stride );
            Get().DrawLines( pair, nullptr, 1, false );
        } );
    }


    void __stdcall THRASH_drawlinemesh(
        int count,
        const void * vertices,
        const int * indices
    )
    {
        Run( [&]() {
            Get().DrawLines( Bytes( vertices ), indices, count, false );
        } );
    }


    void __stdcall THRASH_drawlinestrip_indexed(
        int count,
        const void * vertices,
        const int * indices
    )
    {
        Run( [&]() {
            Get().DrawLines( Bytes( vertices ), indices, count, true );
        } );
    }


    void __stdcall THRASH_drawlinestrip_plain(
        int count,
        const void * vertices
    )
    {
        Run( [&]() {
            Get().DrawLines( Bytes( vertices ), nullptr, count, true );
        } );
    }


    void __stdcall THRASH_drawpoint(
        const void * vertex
    )
    {
        Run( [&]() {
            Get().DrawPoints( Bytes( vertex ), nullptr, 1 );
        } );
    }


    void __stdcall THRASH_drawpointmesh(
        int count,
        const void * vertices,
        const int * indices
    )
    {
        Run( [&]() {
            Get().DrawPoints( Bytes( vertices ), indices, count );
        } );
    }


    void __stdcall THRASH_drawpointstrip(
        int count,
        const void * vertices
    )
    {
        Run( [&]() {
            Get().DrawPoints( Bytes( vertices ), nullptr, count );
        } );
    }
}


BOOL WINAPI DllMain(
    HINSTANCE instance,
    DWORD reason,
    LPVOID
)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        g_Module = instance;
        ::DisableThreadLibraryCalls( instance );
    }

    return TRUE;
}
// Per-stage milliseconds of the most recent PageFlip (flush, capture boundary, live eyes, resolve, present).
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_LastFlipStages(double*ms,std::uint32_t count){if(!ms||count!=dx11z::Driver::FlipStages)return nfs5_live::BadAbi;
 if(!RenderThread::Get().Active()){double copy[dx11z::Driver::FlipStages];dx11z::Driver::GetInstance().LastFlipStages(copy);std::memcpy(ms,copy,sizeof(copy));return nfs5_live::Ok;}
 AcquireSRWLockShared(&g_AnswerLock);std::memcpy(ms,g_FlipStages,sizeof(g_FlipStages));ReleaseSRWLockShared(&g_AnswerLock);return nfs5_live::Ok;} // the last finished flip
// Main-camera pinhole (fx, fy, cx, cy in game TL pixels) for TL reprojection of deferred world batches.
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_SetTlCamera(const float*pinhole,std::uint32_t valid){const std::size_t n=(valid&1)&&pinhole?((valid&2)?6:4):0;Queue([valid](const std::uint8_t*d){dx11z::Driver::GetInstance().NativeSetTlCamera(reinterpret_cast<const float*>(d),valid);},pinhole,n*sizeof(float));return nfs5_live::Ok;}
// Camera follow: head pose relative to the seated anchor for the game camera, then commit once written
// (returns the commit serial); NL_CameraUsed names the commit the current frame's camera was built from.
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_CameraHead(float*out,std::uint32_t count){return Run([&]()->std::uint32_t{return dx11z::Driver::GetInstance().NativeCameraHead(out,count);});}
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_CameraCommit(){return Run([&]()->std::uint32_t{return dx11z::Driver::GetInstance().NativeCameraCommit();});}
// Rear-view mirror viewport (x,y,w,h in game TL pixels) for this frame's HUD-layer inset.
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_SetMirrorRect(const float*rect,std::uint32_t valid){Queue([valid](const std::uint8_t*d){dx11z::Driver::GetInstance().NativeSetMirrorRect(reinterpret_cast<const float*>(d),valid);},rect,rect?4*sizeof(float):0);return nfs5_live::Ok;}
// NL_SetMirrorCamera: the mirror pass camera (fx, fy, cx, cy, TL depth dc, e0, mirror->Main source 3x4) while it draws.
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_SetMirrorCamera(const float*camera,std::uint32_t valid){Queue([valid](const std::uint8_t*d){dx11z::Driver::GetInstance().NativeSetMirrorCamera(reinterpret_cast<const float*>(d),valid);},camera,camera?18*sizeof(float):0);return nfs5_live::Ok;}
// NL_SetEnvCapture: at Main, the dynamic reflection capture (Main view matrix 4x4, env normal correction K 3x3, player car position).
// valid & 8 (with the box): the opponents follow, data[40] how many (up to 15), 15 floats each.
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_SetEnvCapture(const float*data,std::uint32_t valid){std::size_t n=(valid&1)&&data?((valid&2)?40:28):0;
 if(n==40&&(valid&8)){const float c=data[40];const std::size_t others=c>=0.f&&c<=15.f?std::size_t(c):0;n=41+15*others;}else valid&=~8u;Queue([valid](const std::uint8_t*d){dx11z::Driver::GetInstance().NativeSetEnvCapture(reinterpret_cast<const float*>(d),valid);},data,n*sizeof(float));return nfs5_live::Ok;}
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_CameraUsed(std::uint32_t serial){Queue([serial](const std::uint8_t*){dx11z::Driver::GetInstance().NativeCameraUsed(serial);});return nfs5_live::Ok;} // answer not looked at
// NL_SetSunRect (observer, at the sun's projection, before the world of this frame is drawn): the 4x4 block at x, y the
// lens flare reads (flags 1: on screen), and its reference read follows at once (flags 2).
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_SetSunRect(std::int32_t x,std::int32_t y,std::uint32_t flags){if(flags&2)InterlockedExchange(&g_SunReference,1);Queue([x,y,flags](const std::uint8_t*){dx11z::Driver::GetInstance().NativeSetSunRect(x,y,(flags&1)!=0);});return nfs5_live::Ok;}
// NL_SetHudRacing: bit 0 racing in the cockpit (sim steps advancing, camera owned): the HUD goes into cockpit panels;
// bit 1 the driver sits on the right: the panels change sides.
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_SetHudRacing(std::uint32_t racing){Queue([racing](const std::uint8_t*){dx11z::Driver::GetInstance().NativeSetHudRacing(racing);});return nfs5_live::Ok;}
// NL_SetHudObstacles: the car's mirrors seen from the seat (up to 3: azimuth from, to, elevation from, to, degrees; count bit 8: the first is the interior one), once per
// car and seat: the cockpit HUD panels step aside (backend/hud_panels_layer.hpp).
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_SetHudObstacles(const float*rects,std::uint32_t count){if((count&0xFF)>3||((count&0xFF)&&!rects))return nfs5_live::Invalid;Queue([count](const std::uint8_t*d){dx11z::Driver::GetInstance().NativeSetHudObstacles(reinterpret_cast<const float*>(d),count);},rects,(count&0xFF)*4*sizeof(float));return nfs5_live::Ok;}
// NL_MirrorNeed: out = the half tangents (across, up) the game's mirror view must hold for the car's mirror (see g_MirrorNeed); returns how often it was worked out.
namespace dx11z{extern volatile float g_MirrorNeed[2];extern volatile long g_MirrorNeedSerial;}
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_MirrorNeed(float*out){if(!out)return 0;out[0]=dx11z::g_MirrorNeed[0];out[1]=dx11z::g_MirrorNeed[1];return static_cast<std::uint32_t>(dx11z::g_MirrorNeedSerial);}
// NL_SetTest: a test switch changed while the game runs (the observer's test command `set`): key 1 = fog (0 as the game
// asks, 1 none).
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_SetTest(std::uint32_t key,std::uint32_t value){Queue([key,value](const std::uint8_t*){dx11z::Driver::GetInstance().NativeSetTest(key,value);});return nfs5_live::Ok;}
// NL_SetPreviewHead: desktop check only, the simulated head written into the game camera (7 floats: quaternion, metres; null: none).
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_SetPreviewHead(const float*head){Queue([](const std::uint8_t*d){dx11z::Driver::GetInstance().NativeSetPreviewHead(reinterpret_cast<const float*>(d));},head,head?7*sizeof(float):0);return nfs5_live::Ok;}
// NL_XrBegin waits for/begins the next XR frame before the game builds it (observer render hook).
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_XrBegin(){const std::uint32_t r=Run([&]()->std::uint32_t{return dx11z::Driver::GetInstance().NativeXrBegin();});LARGE_INTEGER t;QueryPerformanceCounter(&t);g_XrBeginDone=t.QuadPart;return r;}
// NL_SetMirrorQuad: the car mirror glass corners (TL, TR, BL, BR; source-camera coordinates) for this frame.
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_SetMirrorQuad(const float*corners,std::uint32_t valid){Queue([valid](const std::uint8_t*d){dx11z::Driver::GetInstance().NativeSetMirrorQuad(reinterpret_cast<const float*>(d),valid);},corners,corners?12*sizeof(float):0);return nfs5_live::Ok;}
// NL_SetMirrorHold: the car mirror glass of this frame (observer, from the static per-car table; source-camera coordinates).
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_SetMirrorHold(const float*corners,std::uint32_t valid){Queue([valid](const std::uint8_t*d){dx11z::Driver::GetInstance().NativeSetMirrorHold(reinterpret_cast<const float*>(d),valid);},corners,corners?12*sizeof(float):0);return nfs5_live::Ok;}
// NL_SetSideMask: side mirror 0 / 1's or the car mirror's (2) mask this frame (64 x 64 bytes, before NL_SetSideMirror or
// NL_SetMirrorShape with count bit 16).
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_SetSideMask(std::uint32_t side,const unsigned char*mask,std::uint32_t bytes){if(side>2||!mask||bytes!=nfs5_live::Consumer::SideMaskBytes)return nfs5_live::BadAbi;Queue([side,bytes](const std::uint8_t*d){dx11z::Driver::GetInstance().NativeSetSideMask(side,d,bytes);},mask,bytes);return nfs5_live::Ok;}
// NL_SetDashDials: the speedometer / tachometer dials of this frame (observer, from the static per-car table; 20 floats each).
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_SetDashDials(const float*data,std::uint32_t count){const std::size_t n=data&&count<=dx11z::dash_gauges::GaugeCount?count*20u:0;Queue([count](const std::uint8_t*d){dx11z::Driver::GetInstance().NativeSetDashDials(reinterpret_cast<const float*>(d),count);},data,n*sizeof(float));return nfs5_live::Ok;}
// NL_SetMirrorShape (before NL_SetMirrorHold, same frame): the opaque part of the glass texture (4 corners as the glass)
// and the glass outline in its (s, t), 8 points of which count are used (0: the whole rectangle). count bits 8..15: the
// triangles of a faceted glass, after those 28 floats: 9 coordinates each, then 6 (s, t) each.
// NL_SetSideMirror: side mirror 0 (left) / 1 (right) this frame: 4 glass corners (Main source space), 8 outline s/t pairs (count
// used) and the normal of the plane it reflects in (31 floats).
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_SetSideMirror(std::uint32_t side,const float*data,std::uint32_t count){const std::uint32_t outline=count&0xFF,mesh=(count>>8)&0xFF;if(side>1||!data||outline>8||mesh>16)return nfs5_live::BadAbi;Queue([side,count](const std::uint8_t*d){dx11z::Driver::GetInstance().NativeSetSideMirror(side,reinterpret_cast<const float*>(d),count);},data,(31+mesh*15)*sizeof(float));return nfs5_live::Ok;}
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_SetMirrorShape(const float*shape,std::uint32_t count){if(((count>>8)&0xFF)>nfs5_live::Consumer::MirrorMeshMax)return nfs5_live::BadAbi;Queue([count](const std::uint8_t*d){dx11z::Driver::GetInstance().NativeSetMirrorShape(reinterpret_cast<const float*>(d),count);},shape,shape&&(count&0xFF)<=8?(28+((count>>8)&0xFF)*15)*sizeof(float):0);return nfs5_live::Ok;}
// NL_Controller copies up to 10 controller values (see Consumer::controller) and the interaction profile path.
extern "C" __declspec(dllexport) std::uint32_t __stdcall NL_Controller(float*out,std::uint32_t count,char*profile,std::uint32_t profileBytes){return Run([&]()->std::uint32_t{return dx11z::Driver::GetInstance().NativeController(out,count,profile,profileBytes);});}
