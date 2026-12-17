#include "driver.h"
#include "render_thread.hpp"

#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "formats.h"
#include "shaders.h"
#include "vr_projection.hpp"
#include "mirror_glass_table.hpp"
#include "hand_triangles.hpp"
#include "dash_gauges_table.hpp"
#include "../../../integration/fast_read.hpp"

extern HMODULE g_Module;

namespace dx11z
{
    namespace
    {
        using CompileFn = HRESULT( WINAPI * )(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO *, ID3DInclude *, LPCSTR, LPCSTR, UINT, UINT,
            ID3DBlob **, ID3DBlob **);

        constexpr std::uint32_t ABOUT_SIGNATURE = 0x44334437;
        constexpr std::uint32_t DRIVER_VERSION = 0x6B;
        constexpr std::uint32_t TEXTURE_MEMORY = 512u * 1024u * 1024u;

        // Vendor class reported to the game, 0x10 is what dx7z returns for current cards.
        constexpr std::int32_t SUBTYPE = 0x10;
        constexpr std::int32_t DX_VERSION = 11;
        constexpr float DEPTH_BIAS_UNIT = 1.0f / 32768.0f;
        constexpr std::size_t RAW_VERTICES = 65536;
        constexpr std::size_t RAW_INDICES = RAW_VERTICES * 4;
        constexpr std::size_t RING_VERTICES = RAW_VERTICES * 16, RING_INDICES = RAW_INDICES * 16; // see m_VertexRing; a frame fits (deferred eye draws)

        const char AUTHOR[] = "NFS5 Enhanced D3D11 THRASH driver by iArtorias";

        struct DrawConstants
        {
            float m_Target[4];
            std::int32_t m_ColorOp[2][4];
            std::int32_t m_AlphaOp[2][4];
            float m_Factor[4];
            float m_FogColor[4];
            float m_FogParams[4];
            std::int32_t m_Flags[4];
            float m_AlphaRef[4];
        };

        struct PresentConstants
        {
            float m_Rect[4];
            float m_Params[4];
            float m_Source[4];
        };

        struct ClearConstants
        {
            float m_Rect[4];
            float m_Target[4];
            float m_Color[4];
        };

        [[nodiscard]] float AsFloat(
            std::uint32_t bits
        )
        {
            float value;
            std::memcpy( &value, &bits, sizeof( value ) );
            return value;
        }

        [[nodiscard]] std::uint32_t AsBits(
            float value
        )
        {
            std::uint32_t bits;
            std::memcpy( &bits, &value, sizeof( bits ) );
            return bits;
        }

        void ColorToFloat4(
            std::uint32_t color,
            float * out
        )
        {
            out[0] = static_cast<float>((color >> 16) & 0xFF) / 255.0f;
            out[1] = static_cast<float>((color >> 8) & 0xFF) / 255.0f;
            out[2] = static_cast<float>(color & 0xFF) / 255.0f;
            out[3] = static_cast<float>((color >> 24) & 0xFF) / 255.0f;
        }

        // D3DBLEND to D3D11, the alpha channel version maps colour factors to alpha ones.
        [[nodiscard]] D3D11_BLEND ToBlend(
            std::uint32_t blend,
            bool alpha
        )
        {
            switch (blend)
            {
                case 1:
                    return D3D11_BLEND_ZERO;

                case 2:
                    return D3D11_BLEND_ONE;

                case 3:
                    return alpha ? D3D11_BLEND_SRC_ALPHA : D3D11_BLEND_SRC_COLOR;

                case 4:
                    return alpha ? D3D11_BLEND_INV_SRC_ALPHA : D3D11_BLEND_INV_SRC_COLOR;

                case 5:
                    return D3D11_BLEND_SRC_ALPHA;

                case 6:
                    return D3D11_BLEND_INV_SRC_ALPHA;

                case 7:
                    return D3D11_BLEND_DEST_ALPHA;

                case 8:
                    return D3D11_BLEND_INV_DEST_ALPHA;

                case 9:
                    return alpha ? D3D11_BLEND_DEST_ALPHA : D3D11_BLEND_DEST_COLOR;

                case 10:
                    return alpha ? D3D11_BLEND_INV_DEST_ALPHA : D3D11_BLEND_INV_DEST_COLOR;

                case 11:
                    return D3D11_BLEND_SRC_ALPHA_SAT;

                default:
                    return D3D11_BLEND_ONE;
            }
        }

        [[nodiscard]] D3D11_TEXTURE_ADDRESS_MODE ToAddress(
            std::uint32_t mode
        )
        {
            switch (mode)
            {
                case 2:
                    return D3D11_TEXTURE_ADDRESS_MIRROR;

                case 3:
                    return D3D11_TEXTURE_ADDRESS_CLAMP;
                case 4:
                    return D3D11_TEXTURE_ADDRESS_BORDER;

                default:
                    return D3D11_TEXTURE_ADDRESS_WRAP;
            }
        }

        [[nodiscard]] D3D11_COMPARISON_FUNC ToCompare(
            std::uint32_t func
        )
        {
            if (func < 1 || func > 8)
            {
                return D3D11_COMPARISON_ALWAYS;
            }

            return static_cast<D3D11_COMPARISON_FUNC>(func);
        }

        [[nodiscard]] D3D11_STENCIL_OP ToStencilOp(
            std::uint32_t op
        )
        {
            if (op < 1 || op > 8)
            {
                return D3D11_STENCIL_OP_KEEP;
            }

            return static_cast<D3D11_STENCIL_OP>(op);
        }

    }

    namespace
    {
        void ToRgb565(
            const std::uint8_t * source,
            std::uint32_t source_pitch,
            std::uint8_t * destination,
            std::uint32_t destination_pitch,
            int width,
            int height
        )
        {
            for (int y = 0; y < height; ++y)
            {
                const auto * in = reinterpret_cast<const std::uint32_t *>( source + static_cast<std::size_t>( y ) * source_pitch );
                auto * out = reinterpret_cast<std::uint16_t *>( destination + static_cast<std::size_t>( y ) * destination_pitch );
                for (int x = 0; x < width; ++x)
                {
                    const std::uint32_t c = in[x];
                    out[x] = static_cast<std::uint16_t>( ((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F) );
                }
            }
        }

        void FromRgb565(
            const std::uint8_t * source,
            std::uint32_t source_pitch,
            std::uint8_t * destination,
            std::uint32_t destination_pitch,
            int width,
            int height
        )
        {
            for (int y = 0; y < height; ++y)
            {
                const auto * in = reinterpret_cast<const std::uint16_t *>( source + static_cast<std::size_t>( y ) * source_pitch );
                auto * out = reinterpret_cast<std::uint32_t *>( destination + static_cast<std::size_t>( y ) * destination_pitch );
                for (int x = 0; x < width; ++x)
                {
                    const std::uint32_t v = in[x];
                    const std::uint32_t r = (v >> 11) & 31;
                    const std::uint32_t g = (v >> 5) & 63;
                    const std::uint32_t b = v & 31;
                    out[x] = 0xFF000000u | (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
                }
            }
        }
    }

    namespace
    {
        using SetForegroundWindowFn = BOOL( WINAPI * )(HWND);
        using SetActiveWindowFn = HWND( WINAPI * )(HWND);

        SetForegroundWindowFn g_SetForegroundWindow = nullptr;
        SetActiveWindowFn g_SetActiveWindow = nullptr;
        using ConvertPointFn = BOOL( WINAPI * )(HWND, LPPOINT);
        ConvertPointFn g_ScreenToClient = nullptr;
        ConvertPointFn g_ClientToScreen = nullptr;

        bool KnownMouseCall(HMODULE module, std::uintptr_t callRva, std::uintptr_t slotRva)
        {
            const auto * base = reinterpret_cast<const std::uint8_t *>(module);
            const auto * dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(base);
            if (!base || dos->e_magic != IMAGE_DOS_SIGNATURE)
                return false;
            const auto * nt = reinterpret_cast<const IMAGE_NT_HEADERS *>(base + dos->e_lfanew);
            if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC || nt->OptionalHeader.SizeOfImage <= std::max(callRva + 6,slotRva + 4))
                return false;
            const auto * call = base + callRva;
            std::uintptr_t slot = 0;
            std::memcpy( &slot, call + 2, 4 );
            return call[0] == 0xff && call[1] == 0x15 && slot == reinterpret_cast<std::uintptr_t>(base + slotRva);
        }

        // Replaces one import of a module, returns the previous target.
        void * PatchImport(
            HMODULE module,
            const char * dll,
            const char * name,
            void * replacement,
            void * expected = nullptr
        )
        {
            auto * base = reinterpret_cast<std::uint8_t *>(module);
            const auto * dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(base);
            const auto * nt = reinterpret_cast<const IMAGE_NT_HEADERS *>(base + dos->e_lfanew);
            const IMAGE_DATA_DIRECTORY & directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];

            if (directory.VirtualAddress == 0)
            {
                return nullptr;
            }

            for (auto * entry = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR *>(base + directory.VirtualAddress); entry->Name != 0; ++entry)
            {
                if (_stricmp( reinterpret_cast<const char *>(base + entry->Name), dll ) != 0 || entry->OriginalFirstThunk == 0)
                    continue;

                auto * names = reinterpret_cast<IMAGE_THUNK_DATA *>(base + entry->OriginalFirstThunk);
                auto * slots = reinterpret_cast<IMAGE_THUNK_DATA *>(base + entry->FirstThunk);

                for (; names->u1.AddressOfData != 0; ++names, ++slots)
                {
                    if (IMAGE_SNAP_BY_ORDINAL( names->u1.Ordinal ))
                        continue;

                    const auto * by_name = reinterpret_cast<const IMAGE_IMPORT_BY_NAME *>(base + names->u1.AddressOfData);

                    if (std::strcmp( reinterpret_cast<const char *>(by_name->Name), name ) != 0)
                        continue;

                    void * previous = reinterpret_cast<void *>(slots->u1.Function);
                    if (expected != nullptr && previous != expected)
                        return nullptr;
                    DWORD protection = 0;
                    if (!::VirtualProtect( &slots->u1.Function, sizeof( slots->u1.Function ), PAGE_READWRITE, &protection ))
                        return nullptr;
                    slots->u1.Function = reinterpret_cast<std::uintptr_t>(replacement);
                    ::VirtualProtect( &slots->u1.Function, sizeof( slots->u1.Function ), protection, &protection );
                    return previous;
                }
            }

            return nullptr;
        }
    }

    Driver & Driver::GetInstance()
    {
        static Driver * instance = new Driver();
        return *instance;
    }

    void Driver::Log(
        const char * format,
        ...
    )
    {
        if (m_LogPath.empty())
        {
            char path[MAX_PATH] = {};
            ::GetModuleFileNameA( g_Module, path, MAX_PATH );

            m_LogPath = path;

            const std::size_t dot = m_LogPath.find_last_of( '.' );

            if (dot != std::string::npos)
            {
                m_LogPath.resize( dot );
            }

            // The logs of the last three runs stay as dx7z.1.log (newest) .. dx7z.3.log: a play session's hitches survive
            // the next launch.
            const std::string base = m_LogPath;
            m_LogPath += ".log";
            for (int k = 3; k > 0; --k)
            {
                const std::string from = k > 1 ? base + "." + std::to_string( k - 1 ) + ".log" : m_LogPath, to = base + "." + std::to_string( k ) + ".log";
                ::MoveFileExA( from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING );
            }

            if (FILE * file = std::fopen( m_LogPath.c_str(), "w" ))
            {
                std::fclose( file );
            }
        }

        char buffer[1024];
        va_list args;
        va_start( args, format );
        std::vsnprintf( buffer, sizeof( buffer ), format, args );
        va_end( args );

        if (FILE * file = std::fopen( m_LogPath.c_str(), "a" ))
        {
            std::fprintf( file, "%s\n", buffer );
            std::fclose( file );
        }
    }


    void Driver::Trace(
        const char * format,
        ...
    )
    {
        if (m_TraceLines <= 0)
            return;

        --m_TraceLines;
        char buffer[512];
        va_list args;
        va_start( args, format );
        std::vsnprintf( buffer, sizeof( buffer ), format, args );
        va_end( args );
        Log( "[%u] %s", m_FlipCount, buffer );
    }

    // Device and resources.

    bool Driver::CreateDevice()
    {
        if (m_Device)
            return true;

        const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
        D3D_FEATURE_LEVEL obtained = {};
        HRESULT hr = ::D3D11CreateDevice( nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels,
            static_cast<UINT>(std::size( levels )), D3D11_SDK_VERSION, m_Device.Put(), &obtained, m_Context.Put() );

        if (FAILED( hr ))
        {
            Log( "D3D11CreateDevice failed %08lX", static_cast<unsigned long>(hr) );
            return false;
        }

        Log( "D3D11 device created, feature level %04X", static_cast<unsigned>(obtained) );

        if (!CreateShaders())
            return false;

        D3D11_BUFFER_DESC desc = {};
        desc.Usage = D3D11_USAGE_DYNAMIC;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

        desc.ByteWidth = static_cast<UINT>(RING_VERTICES * sizeof( TlVertex ));
        desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        m_Device->CreateBuffer( &desc, nullptr, m_VertexBuffer.Put() );

        desc.ByteWidth = static_cast<UINT>(RING_INDICES * sizeof( std::uint16_t ));
        desc.BindFlags = D3D11_BIND_INDEX_BUFFER;
        m_Device->CreateBuffer( &desc, nullptr, m_IndexBuffer.Put() );
        m_VertexRing = m_IndexRing = 0;

        desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        desc.ByteWidth = sizeof( DrawConstants );
        m_Device->CreateBuffer( &desc, nullptr, m_DrawConstants.Put() ); m_DrawConstantsHeld = false;
        D3D11_BUFFER_DESC eye_desc = {};
        eye_desc.ByteWidth = sizeof(vr_dx11::EyeConstants);
        eye_desc.Usage = D3D11_USAGE_DEFAULT;
        eye_desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        const vr_dx11::EyeConstants disabled_eye = {};
        D3D11_SUBRESOURCE_DATA eye_initial = {};
        eye_initial.pSysMem = &disabled_eye;
        if (FAILED(m_Device->CreateBuffer(&eye_desc, &eye_initial, m_EyeConstants.Put())))
            return false;
        for (unsigned eye = 0; eye < 2; ++eye)
        {
            if (FAILED(m_Device->CreateBuffer(&eye_desc, &eye_initial, m_EyeBuffers[eye].Put())) ||
                FAILED(m_Device->CreateBuffer(&eye_desc, &eye_initial, m_MirrorBuffers[eye].Put())))
                return false;
            m_EyeCachedValid[eye] = false;
        }
        desc.ByteWidth = sizeof( PresentConstants );
        m_Device->CreateBuffer( &desc, nullptr, m_PresentConstants.Put() );
        desc.ByteWidth = sizeof( ClearConstants );
        m_Device->CreateBuffer( &desc, nullptr, m_ClearConstants.Put() );

        D3D11_SAMPLER_DESC sampler = {};
        sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler.MaxLOD = D3D11_FLOAT32_MAX;
        m_Device->CreateSamplerState( &sampler, m_PresentSampler.Put() );
        sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        m_Device->CreateSamplerState( &sampler, m_PointSampler.Put() );

        D3D11_BLEND_DESC blend = {};
        blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        m_Device->CreateBlendState( &blend, m_OpaqueBlend.Put() );

        D3D11_RASTERIZER_DESC raster = {};
        raster.FillMode = D3D11_FILL_SOLID;
        raster.CullMode = D3D11_CULL_NONE;
        raster.DepthClipEnable = TRUE;
        m_Device->CreateRasterizerState( &raster, m_PlainRaster.Put() );

        D3D11_DEPTH_STENCIL_DESC depth = {};
        depth.DepthEnable = TRUE;
        depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        depth.DepthFunc = D3D11_COMPARISON_ALWAYS;
        depth.StencilEnable = TRUE;
        depth.StencilReadMask = 0xFF;
        depth.StencilWriteMask = 0xFF;
        depth.FrontFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
        depth.FrontFace.StencilPassOp = D3D11_STENCIL_OP_REPLACE;
        depth.FrontFace.StencilFailOp = D3D11_STENCIL_OP_REPLACE;
        depth.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_REPLACE;
        depth.BackFace = depth.FrontFace;
        m_Device->CreateDepthStencilState( &depth, m_ClearDepth.Put() );

        D3D11_DEPTH_STENCIL_DESC color_only = {};
        m_Device->CreateDepthStencilState( &color_only, m_ClearColorOnly.Put() );

        m_BatchVertices.reserve( BATCH_VERTICES );
        m_BatchIndices.reserve( BATCH_INDICES );
        return true;
    }


    bool Driver::CreateShaders()
    {
        m_Compiler = ::LoadLibraryA( "d3dcompiler_47.dll" );

        if (m_Compiler == nullptr)
        {
            Log( "d3dcompiler_47.dll not found" );
            return false;
        }

        const auto compile = reinterpret_cast<CompileFn>(reinterpret_cast<void *>(::GetProcAddress( m_Compiler, "D3DCompile" )));

        if (compile == nullptr)
        {
            return false;
        }

        auto build = [&] ( const char * source, std::size_t length, const char * entry, const char * profile, ComPtr<ID3DBlob> & blob )
        {
            ComPtr<ID3DBlob> errors;
            const HRESULT hr = compile( source, length, nullptr, nullptr, nullptr, entry, profile, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, blob.Put(),
                errors.Put() );

            if (FAILED( hr ))
            {
                Log( "Shader %s failed: %s", entry, errors ? static_cast<const char *>(errors->GetBufferPointer()) : "?" );
                return false;
            }

            return true;
        };

        ComPtr<ID3DBlob> vs;
        ComPtr<ID3DBlob> ps;

        if (!build( shaders::SCENE, sizeof( shaders::SCENE ) - 1, "MainVS", "vs_4_0", vs ) ||
            !build( shaders::SCENE, sizeof( shaders::SCENE ) - 1, "MainPS", "ps_4_0", ps ))
        {
            return false;
        }

        m_Device->CreateVertexShader( vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, m_SceneVs.Put() );
        m_Device->CreatePixelShader( ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, m_ScenePs.Put() );
        {
            ComPtr<ID3DBlob> gs, rps; // dynamic reflections only: without them they stay off
            if (build( shaders::SCENE, sizeof( shaders::SCENE ) - 1, "ReflectPS", "ps_4_0", rps ))
                m_Device->CreatePixelShader( rps->GetBufferPointer(), rps->GetBufferSize(), nullptr, m_ReflectPs.Put() );
            if (m_ReflectPs && build( shaders::SCENE, sizeof( shaders::SCENE ) - 1, "CubeGS", "gs_4_0", gs ))
                m_Device->CreateGeometryShader( gs->GetBufferPointer(), gs->GetBufferSize(), nullptr, m_CubeGs.Put() );
            ComPtr<ID3DBlob> fgs; // the cars-free side cube: without it opponents read the side cube as before
            const std::string free = std::string( "#define CUBE_FREE 1\n" ) + shaders::SCENE;
            if (m_CubeGs && build( free.c_str(), free.size(), "CubeGS", "gs_4_0", fgs ))
                m_Device->CreateGeometryShader( fgs->GetBufferPointer(), fgs->GetBufferSize(), nullptr, m_CubeFreeGs.Put() );
        }
        {
            ComPtr<ID3DBlob> aps; // the forearm cut (VrHideHands=2): without it the forearms are left out whole
            const std::string source = std::string( shaders::SCENE ) + shaders::ARM;
            if (build( source.c_str(), source.size(), "ArmPS", "ps_4_0", aps ))
                m_Device->CreatePixelShader( aps->GetBufferPointer(), aps->GetBufferSize(), nullptr, m_ArmPs.Put() );
            D3D11_BUFFER_DESC bd = {}; bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER; bd.ByteWidth = 64;
            if (m_ArmPs) m_Device->CreateBuffer( &bd, nullptr, m_ArmBuffer.Put() );
        }

        const D3D11_INPUT_ELEMENT_DESC layout[] =
        {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "COLOR", 1, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 20, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        };

        m_Device->CreateInputLayout( layout, static_cast<UINT>(std::size( layout )), vs->GetBufferPointer(), vs->GetBufferSize(), m_SceneLayout.Put() );

        if (!build( shaders::PRESENT, sizeof( shaders::PRESENT ) - 1, "MainVS", "vs_4_0", vs ) ||
            !build( shaders::PRESENT, sizeof( shaders::PRESENT ) - 1, "MainPS", "ps_4_0", ps ))
        {
            return false;
        }

        m_Device->CreateVertexShader( vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, m_PresentVs.Put() );
        m_Device->CreatePixelShader( ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, m_PresentPs.Put() );

        if (!build( shaders::CLEAR, sizeof( shaders::CLEAR ) - 1, "MainVS", "vs_4_0", vs ) ||
            !build( shaders::CLEAR, sizeof( shaders::CLEAR ) - 1, "MainPS", "ps_4_0", ps ))
        {
            return false;
        }

        m_Device->CreateVertexShader( vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, m_ClearVs.Put() );
        m_Device->CreatePixelShader( ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, m_ClearPs.Put() );
        return m_SceneVs && m_ScenePs && m_SceneLayout && m_PresentVs && m_PresentPs && m_ClearVs && m_ClearPs;
    }


    void Driver::FitWindow(bool updateSize)
    {
        if (m_Window == nullptr && m_Callbacks[1] != 0)
            m_Window = reinterpret_cast<HWND( * )()>(m_Callbacks[1])();

        if (m_Window == nullptr)
            return;

        SubclassWindow();

        MONITORINFO info = {};
        info.cbSize = sizeof( info );
        ::GetMonitorInfoA( ::MonitorFromWindow( m_Window, MONITOR_DEFAULTTOPRIMARY ), &info );

        const RECT & area = info.rcMonitor;
        const RECT & work = info.rcWork;

        using GetDpiFn = UINT( WINAPI * )(HWND);
        const auto get_dpi = reinterpret_cast<GetDpiFn>(reinterpret_cast<void *>(::GetProcAddress( ::GetModuleHandleA( "user32.dll" ), "GetDpiForWindow" )));

        if (updateSize)
            Log( "Monitor %ldx%ld, window DPI %u, mode %d", area.right - area.left, area.bottom - area.top, get_dpi != nullptr ? get_dpi( m_Window ) : 0u,
                m_ConfigWindowMode );

        if (m_ConfigWindowMode == WINDOW_WINDOWED)
        {
            // Placed once, later mode changes keep the size and position the player chose.
            if (m_WindowPlaced)
            {
                RECT client = {};
                ::GetClientRect( m_Window, &client );

                if (updateSize)
                {
                    m_BackBufferWidth = client.right - client.left;
                    m_BackBufferHeight = client.bottom - client.top;
                }
                return;
            }

            m_WindowPlaced = true;

            const int work_width = work.right - work.left;
            const int work_height = work.bottom - work.top;
            int width = m_ConfigWindowWidth;
            int height = m_ConfigWindowHeight;

            if (width <= 0 || height <= 0)
            {
                // Three quarters of the work area with the monitor aspect ratio.
                width = work_width * 3 / 4;
                height = width * (area.bottom - area.top) / std::max<LONG>( area.right - area.left, 1 );

                if (height > work_height * 3 / 4)
                {
                    height = work_height * 3 / 4;
                    width = height * (area.right - area.left) / std::max<LONG>( area.bottom - area.top, 1 );
                }
            }

            const DWORD style = WS_OVERLAPPEDWINDOW | WS_VISIBLE;
            const DWORD ex_style = static_cast<DWORD>(::GetWindowLongPtrA( m_Window, GWL_EXSTYLE )) & ~static_cast<DWORD>(WS_EX_TOPMOST);
            RECT rect = { 0, 0, width, height };
            ::AdjustWindowRectEx( &rect, style, FALSE, ex_style );
            const int outer_width = rect.right - rect.left;
            const int outer_height = rect.bottom - rect.top;
            const int x = work.left + std::max( (work_width - outer_width) / 2, 0 );
            const int y = work.top + std::max( (work_height - outer_height) / 2, 0 );

            ::SetWindowLongPtrA( m_Window, GWL_STYLE, static_cast<LONG_PTR>(style) );
            ::SetWindowLongPtrA( m_Window, GWL_EXSTYLE, static_cast<LONG_PTR>(ex_style) );
            ::SetWindowPos( m_Window, HWND_NOTOPMOST, x, y, outer_width, outer_height, SWP_FRAMECHANGED | SWP_SHOWWINDOW | SWP_NOACTIVATE );

            // A pre-existing DPI-unaware HWND can have different physical
            // nonclient metrics from AdjustWindowRectEx's calling context.
            // Correct from its measured client size rather than guessing a DPI.
            RECT actual_client = {},actual_outer = {};
            ::GetClientRect(m_Window,&actual_client);
            ::GetWindowRect(m_Window,&actual_outer);
            if (actual_client.right != width || actual_client.bottom != height)
            {
                const int corrected_width = actual_outer.right-actual_outer.left + width-actual_client.right;
                const int corrected_height = actual_outer.bottom-actual_outer.top + height-actual_client.bottom;
                ::SetWindowPos(m_Window,HWND_NOTOPMOST,work.left+std::max((work_width-corrected_width)/2,0),work.top+std::max((work_height-corrected_height)/2,0),corrected_width,corrected_height,SWP_NOACTIVATE);
                ::GetClientRect(m_Window,&actual_client);
            }

            if (updateSize)
            {
                m_BackBufferWidth = actual_client.right;
                m_BackBufferHeight = actual_client.bottom;
            }
            return;
        }

        // Fullscreen is a monitor-sized borderless HWND. Mode 1 remains an
        // accepted alias, without changing the desktop display mode through DXGI.
        m_WindowPlaced = true;
        const DWORD old_style = static_cast<DWORD>(::GetWindowLongPtrA( m_Window, GWL_STYLE ));
        const DWORD style = (old_style & ~(WS_OVERLAPPEDWINDOW | WS_CHILD)) | WS_POPUP;
        if (style != old_style)
            ::SetWindowLongPtrA( m_Window, GWL_STYLE, static_cast<LONG_PTR>(style) );
        RECT current = {};
        ::GetWindowRect( m_Window, &current );
        if (style != old_style || !::EqualRect( &current, &area ))
            ::SetWindowPos( m_Window, HWND_NOTOPMOST, area.left, area.top, area.right - area.left, area.bottom - area.top,
                SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_SHOWWINDOW );
        if (updateSize)
        {
            m_BackBufferWidth = area.right - area.left;
            m_BackBufferHeight = area.bottom - area.top;
        }
    }


    void Driver::SubclassWindow()
    {
        if (m_Window == nullptr || m_SubclassedWindow == m_Window)
            return;

        RestoreWindowProc();
        if (m_SubclassedWindow != nullptr)   // an older window still chains through us: one original procedure only
            return;
        PatchFocusImports();
        PatchMouseImports();
        m_OriginalWndProc = reinterpret_cast<WNDPROC>(::SetWindowLongPtrA( m_Window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&WindowProc) ));
        m_SubclassedWindow = m_OriginalWndProc != nullptr ? m_Window : nullptr;
    }


    void Driver::PatchFocusImports()
    {
        if (m_FocusPatched)
            return;

        m_FocusPatched = true;

        const HMODULE game = ::GetModuleHandleA( nullptr );
        g_SetForegroundWindow = reinterpret_cast<SetForegroundWindowFn>(
            PatchImport( game, "USER32.dll", "SetForegroundWindow", reinterpret_cast<void *>(&SetForegroundWindowFilter) ));
        g_SetActiveWindow = reinterpret_cast<SetActiveWindowFn>(
            PatchImport( game, "USER32.dll", "SetActiveWindow", reinterpret_cast<void *>(&SetActiveWindowFilter) ));

        Log( "Focus imports patched %d %d", g_SetForegroundWindow != nullptr ? 1 : 0, g_SetActiveWindow != nullptr ? 1 : 0 );
    }


    BOOL WINAPI Driver::SetForegroundWindowFilter(
        HWND window
    )
    {
        Driver & self = GetInstance();

        if (self.m_Inactive && window == self.m_Window)
        {
            self.Trace( "'SetForegroundWindow' from the game ignored" );
            return TRUE;
        }

        return g_SetForegroundWindow != nullptr ? g_SetForegroundWindow( window ) : ::SetForegroundWindow( window );
    }


    HWND WINAPI Driver::SetActiveWindowFilter(
        HWND window
    )
    {
        Driver & self = GetInstance();

        if (self.m_Inactive && window == self.m_Window)
        {
            self.Trace( "'SetActiveWindow' from the game ignored" );
            return nullptr;
        }

        return g_SetActiveWindow != nullptr ? g_SetActiveWindow( window ) : ::SetActiveWindow( window );
    }


    void Driver::RestoreWindowProc()
    {
        if (m_SubclassedWindow != nullptr && m_OriginalWndProc != nullptr && ::IsWindow( m_SubclassedWindow ))
        {
            if (reinterpret_cast<WNDPROC>(::GetWindowLongPtrA( m_SubclassedWindow, GWLP_WNDPROC )) != &WindowProc)
            {
                // Subclassed again above us (the Steam overlay does): that procedure still calls ours, so ours keeps
                // forwarding to the game's, and this module stays loaded after the game frees it. Dropping the
                // original here sent everything to DefWindowProc: the game's quit message (0x466) was lost, nfs5 hung on exit.
                HMODULE self = nullptr;
                ::GetModuleHandleExA( GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCSTR>(&WindowProc), &self );
                Log( "Window procedure left chained: the window was subclassed again after us" );
                return;
            }
            ::SetWindowLongPtrA( m_SubclassedWindow, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(m_OriginalWndProc) );
        }

        m_SubclassedWindow = nullptr;
        m_OriginalWndProc = nullptr;
    }


    void Driver::RestoreImports()
    {
        const HMODULE game = ::GetModuleHandleA( nullptr );
        if (g_SetForegroundWindow != nullptr)
            PatchImport( game, "USER32.dll", "SetForegroundWindow", reinterpret_cast<void *>(g_SetForegroundWindow), reinterpret_cast<void *>(&SetForegroundWindowFilter) );
        if (g_SetActiveWindow != nullptr)
            PatchImport( game, "USER32.dll", "SetActiveWindow", reinterpret_cast<void *>(g_SetActiveWindow), reinterpret_cast<void *>(&SetActiveWindowFilter) );
        if (g_ScreenToClient != nullptr)
            PatchImport( game, "USER32.dll", "ScreenToClient", reinterpret_cast<void *>(g_ScreenToClient), reinterpret_cast<void *>(&ScreenToClientFilter) );
        if (g_ClientToScreen != nullptr)
            PatchImport( game, "USER32.dll", "ClientToScreen", reinterpret_cast<void *>(g_ClientToScreen), reinterpret_cast<void *>(&ClientToScreenFilter) );
        m_FocusPatched = false;
        m_MousePatched = false;
    }


    void Driver::PatchMouseImports()
    {
        if (m_MousePatched)
            return;
        const HMODULE game = ::GetModuleHandleA( nullptr );
        // Byte-verified game cursor read and cursor warp only. Other window
        // management calls through these imports retain their original meaning.
        if (!KnownMouseCall(game,0x136fea,0x1b228c) || !KnownMouseCall(game,0x13a995,0x1b231c))
            return;
        g_ScreenToClient = reinterpret_cast<ConvertPointFn>(PatchImport(game,"USER32.dll","ScreenToClient",reinterpret_cast<void *>(&ScreenToClientFilter)));
        g_ClientToScreen = reinterpret_cast<ConvertPointFn>(PatchImport(game,"USER32.dll","ClientToScreen",reinterpret_cast<void *>(&ClientToScreenFilter)));
        m_MousePatched = g_ScreenToClient != nullptr && g_ClientToScreen != nullptr;
        if (!m_MousePatched)
        {
            if (g_ScreenToClient)
                PatchImport(game,"USER32.dll","ScreenToClient",reinterpret_cast<void *>(g_ScreenToClient),reinterpret_cast<void *>(&ScreenToClientFilter));
            if (g_ClientToScreen)
                PatchImport(game,"USER32.dll","ClientToScreen",reinterpret_cast<void *>(g_ClientToScreen),reinterpret_cast<void *>(&ClientToScreenFilter));
        }
        Log("Aspect pointer callsites patched %d",m_MousePatched?1:0);
    }


    desktop_aspect::Rect Driver::ContentRect() const
    {
        return desktop_aspect::Fit(m_RenderWidth,m_RenderHeight,m_BackBufferWidth,m_BackBufferHeight);
    }


    desktop_aspect::Rect Driver::PointerRect() const
    {
        // WM coordinates use the HWND's DPI context; direct point APIs use
        // their caller's context. GetClientRect in that same context keeps
        // the fitted rectangle in the matching units, even for a legacy HWND.
        RECT client = {};
        if (!::GetClientRect(m_Window,&client))
            return {};
        return desktop_aspect::Fit(m_RenderWidth,m_RenderHeight,client.right-client.left,client.bottom-client.top);
    }


    BOOL WINAPI Driver::ScreenToClientFilter(HWND window, POINT * point)
    {
        const BOOL converted = g_ScreenToClient ? g_ScreenToClient(window,point) : ::ScreenToClient(window,point);
        Driver & self = GetInstance();
        const auto caller = reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
        const auto image = reinterpret_cast<std::uintptr_t>(::GetModuleHandleA(nullptr));
        if (converted && point && self.m_MousePatched && window == self.m_Window && caller == image + 0x136ff0 && self.m_FrameView)
        {
            int x=point->x,y=point->y;
            desktop_aspect::ClientToLogical(self.PointerRect(),self.m_Width,self.m_Height,point->x,point->y,x,y);
            point->x=x;point->y=y;
        }
        return converted;
    }


    BOOL WINAPI Driver::ClientToScreenFilter(HWND window, POINT * point)
    {
        Driver & self = GetInstance();
        const auto caller = reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
        const auto image = reinterpret_cast<std::uintptr_t>(::GetModuleHandleA(nullptr));
        if (point && self.m_MousePatched && window == self.m_Window && caller == image + 0x13a99b && self.m_FrameView)
        {
            int x=point->x,y=point->y;
            desktop_aspect::LogicalToClient(self.PointerRect(),self.m_Width,self.m_Height,point->x,point->y,x,y);
            point->x=x;point->y=y;
        }
        return g_ClientToScreen ? g_ClientToScreen(window,point) : ::ClientToScreen(window,point);
    }


    LRESULT CALLBACK Driver::WindowProc(
        HWND window,
        UINT message,
        WPARAM wparam,
        LPARAM lparam
    )
    {
        Driver & self = GetInstance();

        if (self.m_MousePatched && self.m_FrameView)
        {
            const bool down = message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN || message == WM_MBUTTONDOWN || message == WM_XBUTTONDOWN || message == WM_LBUTTONDBLCLK || message == WM_RBUTTONDBLCLK || message == WM_MBUTTONDBLCLK || message == WM_XBUTTONDBLCLK;
            const bool up = message == WM_LBUTTONUP || message == WM_RBUTTONUP || message == WM_MBUTTONUP || message == WM_XBUTTONUP;
            if (down || up || message == WM_MOUSEMOVE)
            {
                int x=static_cast<short>(LOWORD(lparam)),y=static_cast<short>(HIWORD(lparam));
                const bool inside = desktop_aspect::ClientToLogical(self.PointerRect(),self.m_Width,self.m_Height,x,y,x,y);
                if (down && !inside)
                    return 0;
                lparam = MAKELPARAM(static_cast<WORD>(x),static_cast<WORD>(y));
            }
        }

        const WNDPROC original = self.m_OriginalWndProc;
        const LRESULT result = original != nullptr ? ::CallWindowProcA( original, window, message, wparam, lparam )
            : ::DefWindowProcA( window, message, wparam, lparam );

        // The legacy host restyles/resizes the window after setvideomode.
        // Apply the fullscreen contract after its handler has had its turn.
        // A minimized or inactive application is free to leave the desktop.
        if (self.m_WindowPlaced && self.m_ConfigWindowMode != WINDOW_WINDOWED && !self.m_Inactive && !::IsIconic( window ))
        {
            if (message == WM_STYLECHANGING && wparam == static_cast<WPARAM>(GWL_STYLE))
            {
                auto * change = reinterpret_cast<STYLESTRUCT *>(lparam);
                change->styleNew = (change->styleNew & ~(WS_OVERLAPPEDWINDOW | WS_CHILD)) | WS_POPUP;
            }
            else if (message == WM_WINDOWPOSCHANGING)
            {
                auto * change = reinterpret_cast<WINDOWPOS *>(lparam);
                MONITORINFO monitor = {};
                monitor.cbSize = sizeof( monitor );
                if (::GetMonitorInfoA( ::MonitorFromWindow( window, MONITOR_DEFAULTTOPRIMARY ), &monitor ))
                {
                    change->x = monitor.rcMonitor.left;
                    change->y = monitor.rcMonitor.top;
                    change->cx = monitor.rcMonitor.right - monitor.rcMonitor.left;
                    change->cy = monitor.rcMonitor.bottom - monitor.rcMonitor.top;
                    change->flags &= ~(SWP_NOSIZE | SWP_NOMOVE);
                }
            }
        }

        if (message == WM_ACTIVATEAPP)
        {
            self.Trace( "WM_ACTIVATEAPP %u iconic %d", static_cast<unsigned>(wparam), ::IsIconic( window ) ? 1 : 0 );
            self.m_Inactive = wparam == FALSE;

            if (wparam != FALSE)
            {
                self.m_ReenterFullscreen = self.m_ConfigWindowMode == WINDOW_FULLSCREEN;
            }

            // The full screen modes behave like the exclusive mode of the original driver on
            // alt tab, the window gets out of the way and comes back when activated again.
            if (self.m_ConfigMinimize && self.m_ConfigWindowMode != WINDOW_WINDOWED)
            {
                if (wparam == FALSE)
                {
                    ::ShowWindow( window, SW_SHOWMINNOACTIVE );
                }
                else if (::IsIconic( window ))
                {
                    ::ShowWindow( window, SW_RESTORE );
                }
            }
        }

        return result;
    }


    void Driver::EnterFullscreen()
    {
        m_ReenterFullscreen = false;
        if (m_ConfigWindowMode != WINDOW_WINDOWED && !m_Inactive && !::IsIconic( m_Window ))
            FitWindow( false );
    }


    bool Driver::CreateSwapChain()
    {
        if (m_Window == nullptr && m_Callbacks[1] != 0)
        {
            m_Window = reinterpret_cast<HWND( * )()>(m_Callbacks[1])();
        }

        if (m_Window == nullptr)
        {
            Log( "No window for the swap chain" );
            return false;
        }

        if (m_BackBufferWidth <= 0 || m_BackBufferHeight <= 0)
        {
            RECT client = {};
            ::GetClientRect( m_Window, &client );
            m_BackBufferWidth = std::max<LONG>( client.right - client.left, 1 );
            m_BackBufferHeight = std::max<LONG>( client.bottom - client.top, 1 );
        }

        if (m_SwapChain)
        {
            m_BackBufferView.Reset();
            m_Context->OMSetRenderTargets( 0, nullptr, nullptr );
            const HRESULT resized = m_SwapChain->ResizeBuffers( 0, static_cast<UINT>(m_BackBufferWidth), static_cast<UINT>(m_BackBufferHeight), DXGI_FORMAT_UNKNOWN, m_SwapChainFlags );
            if (FAILED( resized ))
            {
                // Recover the still-owned previous buffer view. Leave its real
                // dimensions recorded so a later pageflip can retry the resize.
                Log( "ResizeBuffers %dx%d failed %08lX", m_BackBufferWidth, m_BackBufferHeight, static_cast<unsigned long>(resized) );
                ComPtr<ID3D11Texture2D> previous;
                if (SUCCEEDED( m_SwapChain->GetBuffer( 0, __uuidof(ID3D11Texture2D), reinterpret_cast<void **>(previous.Put()) ) ))
                {
                    D3D11_TEXTURE2D_DESC desc = {};
                    previous->GetDesc( &desc );
                    m_BackBufferWidth = static_cast<int>(desc.Width);
                    m_BackBufferHeight = static_cast<int>(desc.Height);
                    m_Device->CreateRenderTargetView( previous.Get(), nullptr, m_BackBufferView.Put() );
                }
                return false;
            }
        }
        else
        {
            ComPtr<IDXGIDevice> dxgi_device;
            ComPtr<IDXGIAdapter> adapter;
            ComPtr<IDXGIFactory2> factory;
            m_Device->QueryInterface( __uuidof(IDXGIDevice), reinterpret_cast<void **>(dxgi_device.Put()) );

            if (dxgi_device)
            {
                dxgi_device->GetAdapter( adapter.Put() );
            }

            if (adapter)
            {
                adapter->GetParent( __uuidof(IDXGIFactory2), reinterpret_cast<void **>(factory.Put()) );
            }

            if (!factory)
            {
                Log( "IDXGIFactory2 not available" );
                return false;
            }

            DXGI_SWAP_CHAIN_DESC1 desc = {};
            desc.Width = static_cast<UINT>(m_BackBufferWidth);
            desc.Height = static_cast<UINT>(m_BackBufferHeight);
            desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            desc.BufferCount = 2;
            desc.Scaling = DXGI_SCALING_STRETCH;
            desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

            // Without vsync the flip model needs tearing support to show frames at once.
            m_AllowTearing = false;

            if (!m_ConfigVsync)
            {
                ComPtr<IDXGIFactory5> factory5;
                factory->QueryInterface( __uuidof(IDXGIFactory5), reinterpret_cast<void **>(factory5.Put()) );
                BOOL tearing = FALSE;

                if (factory5 && SUCCEEDED( factory5->CheckFeatureSupport( DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof( tearing ) ) ))
                {
                    m_AllowTearing = tearing != FALSE;
                }
            }

            m_SwapChainFlags = m_AllowTearing ? static_cast<UINT>(DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING) : 0u;
            desc.Flags = m_SwapChainFlags;

            HRESULT hr = factory->CreateSwapChainForHwnd( m_Device.Get(), m_Window, &desc, nullptr, nullptr, m_SwapChain.Put() );
            if (FAILED( hr ))
            {
                // Windows 8.1 and older have no flip discard.
                desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
                hr = factory->CreateSwapChainForHwnd( m_Device.Get(), m_Window, &desc, nullptr, nullptr, m_SwapChain.Put() );
            }
            if (FAILED( hr ))
            {
                Log( "CreateSwapChainForHwnd failed %08lX", static_cast<unsigned long>(hr) );
                return false;
            }

            factory->MakeWindowAssociation( m_Window, DXGI_MWA_NO_ALT_ENTER );
        }

        ComPtr<ID3D11Texture2D> back_buffer;
        const HRESULT buffer_result = m_SwapChain->GetBuffer( 0, __uuidof(ID3D11Texture2D), reinterpret_cast<void **>(back_buffer.Put()) );
        if (FAILED( buffer_result ))
        {
            Log( "GetBuffer failed %08lX", static_cast<unsigned long>(buffer_result) );
            return false;
        }
        const HRESULT view_result = m_Device->CreateRenderTargetView( back_buffer.Get(), nullptr, m_BackBufferView.Put() );
        if (FAILED( view_result ))
        {
            Log( "Back buffer view failed %08lX", static_cast<unsigned long>(view_result) );
            return false;
        }

        Log( "Swap chain %dx%d", m_BackBufferWidth, m_BackBufferHeight );

        return static_cast<bool>(m_BackBufferView);
    }


    bool Driver::CreateFrame(
        int width,
        int height
    )
    {
        ReleaseFrame();
        if (!m_Device || width <= 0 || height <= 0)
            return false;
        auto failed = [this](HRESULT result,const char *operation)
        {
            if (SUCCEEDED(result))
                return false;
            Log("CreateFrame %s failed %08lX",operation,static_cast<unsigned long>(result));
            ReleaseFrame();
            return true;
        };

        m_Width = width;
        m_Height = height;

        ComputeRenderSize();

        // Highest supported sample count up to the configured one.
        m_Samples = 1;
        for (UINT samples = static_cast<UINT>(std::clamp( m_ConfigSamples, 1, 8 )); samples > 1; samples >>= 1)
        {
            UINT color_levels = 0;
            UINT depth_levels = 0;
            m_Device->CheckMultisampleQualityLevels( DXGI_FORMAT_B8G8R8A8_UNORM, samples, &color_levels );
            m_Device->CheckMultisampleQualityLevels( DXGI_FORMAT_D24_UNORM_S8_UINT, samples, &depth_levels );

            if (color_levels > 0 && depth_levels > 0)
            {
                m_Samples = samples;
                break;
            }
        }

        m_Resolve = m_Samples > 1;

        D3D11_TEXTURE2D_DESC desc = {};
        desc.Width = static_cast<UINT>(m_RenderWidth);
        desc.Height = static_cast<UINT>(m_RenderHeight);
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = m_Samples;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | (m_Resolve ? 0u : static_cast<UINT>(D3D11_BIND_SHADER_RESOURCE));

        if (failed(m_Device->CreateTexture2D( &desc, nullptr, m_Frame.Put() ),"frame texture"))
            return false;

        if (failed(m_Device->CreateRenderTargetView( m_Frame.Get(), nullptr, m_FrameView.Put() ),"frame RTV")) return false;

        if (m_Resolve)
        {
            desc.SampleDesc.Count = 1;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            if (failed(m_Device->CreateTexture2D( &desc, nullptr, m_Resolved.Put() ),"resolve texture")) return false;
        }
        else
        {
            m_Resolved = m_Frame;
        }

        if (failed(m_Device->CreateShaderResourceView( m_Resolved.Get(), nullptr, m_ResolvedView.Put() ),"resolve SRV")) return false;

        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (failed(m_Device->CreateTexture2D( &desc, nullptr, m_Front.Put() ),"front texture")) return false;
        if (failed(m_Device->CreateRenderTargetView( m_Front.Get(), nullptr, m_FrontTarget.Put() ),"front RTV")) return false;
        if (failed(m_Device->CreateShaderResourceView( m_Front.Get(), nullptr, m_FrontView.Put() ),"front SRV")) return false;

        // Depth, D24S8 is what every sample count above supports.
        desc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
        desc.SampleDesc.Count = m_Samples;
        desc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        if (failed(m_Device->CreateTexture2D( &desc, nullptr, m_Depth.Put() ),"depth texture")) return false;
        if (failed(m_Device->CreateDepthStencilView( m_Depth.Get(), nullptr, m_DepthView.Put() ),"depth DSV")) return false;

        // Game sized copies for locks and rectangle copies.
        desc.Width = static_cast<UINT>(width);
        desc.Height = static_cast<UINT>(height);
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET;

        if (failed(m_Device->CreateTexture2D( &desc, nullptr, m_GameFrame.Put() ),"readback texture")) return false;
        if (failed(m_Device->CreateRenderTargetView( m_GameFrame.Get(), nullptr, m_GameFrameView.Put() ),"readback RTV")) return false;

        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (failed(m_Device->CreateTexture2D( &desc, nullptr, m_Upload.Put() ),"upload texture")) return false;
        if (failed(m_Device->CreateShaderResourceView( m_Upload.Get(), nullptr, m_UploadView.Put() ),"upload SRV")) return false;

        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = 0;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ | D3D11_CPU_ACCESS_WRITE;
        if (failed(m_Device->CreateTexture2D( &desc, nullptr, m_Staging.Put() ),"staging texture")) return false;

        m_Clip = { 0, 0, width, height };

        const float black[4] = { 0, 0, 0, 1 };
        m_Context->ClearRenderTargetView( m_FrameView.Get(), black );
        m_Context->ClearRenderTargetView( m_FrontTarget.Get(), black );
        m_Context->ClearDepthStencilView( m_DepthView.Get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0 );

        Log( "Frame %dx%d rendered at %dx%d with %u samples", width, height, m_RenderWidth, m_RenderHeight, m_Samples );
        return m_FrameView && m_DepthView && m_ResolvedView && m_FrontView && m_GameFrameView && m_UploadView && m_Staging;
    }


    void Driver::ReleaseFrame()
    {
        if (m_Context)
        {
            m_Context->OMSetRenderTargets( 0, nullptr, nullptr );
            ID3D11ShaderResourceView * none[MAX_STAGES] = {};
            m_Context->PSSetShaderResources( 0, MAX_STAGES, none );
        }

        m_Frame.Reset();
        m_FrameView.Reset();
        m_Resolved.Reset();
        m_ResolvedView.Reset();
        m_Front.Reset();
        m_FrontTarget.Reset();
        m_FrontView.Reset();
        m_Depth.Reset();
        m_DepthView.Reset();
        m_GameFrame.Reset();
        m_GameFrameView.Reset();
        m_Upload.Reset();
        m_UploadView.Reset();
        m_Staging.Reset();
    }


    void Driver::ComputeRenderSize()
    {
        int width = m_Width;
        int height = m_Height;

        if (m_ConfigScale > 0)
        {
            width = m_Width * m_ConfigScale;
            height = m_Height * m_ConfigScale;
        }
        else if (m_ConfigScale == 0 && m_BackBufferWidth > 0 && m_BackBufferHeight > 0)
        {
            // The size the frame covers on the display, never below the game resolution.
            const double fit = std::min( static_cast<double>(m_BackBufferWidth) / m_Width, static_cast<double>(m_BackBufferHeight) / m_Height );
            if (fit > 1.0)
            {
                width = static_cast<int>(std::lround( m_Width * fit ));
                height = static_cast<int>(std::lround( m_Height * fit ));
            }
        }

        // D3D11 texture limit.
        const double limit = std::min( 16384.0 / width, 16384.0 / height );
        if (limit < 1.0)
        {
            width = static_cast<int>( width * limit );
            height = static_cast<int>( height * limit );
        }

        m_RenderWidth = std::max( width, m_Width );
        m_RenderHeight = std::max( height, m_Height );
        m_ScaleX = static_cast<float>( m_RenderWidth ) / static_cast<float>( m_Width );
        m_ScaleY = static_cast<float>( m_RenderHeight ) / static_cast<float>( m_Height );
    }


    D3D11_RECT Driver::ScaledClip() const
    {
        D3D11_RECT rect;
        rect.left = static_cast<LONG>(std::lround( static_cast<float>(m_Clip.left) * m_ScaleX ));
        rect.top = static_cast<LONG>(std::lround( static_cast<float>(m_Clip.top) * m_ScaleY ));
        rect.right = static_cast<LONG>(std::lround( static_cast<float>(m_Clip.right) * m_ScaleX ));
        rect.bottom = static_cast<LONG>(std::lround( static_cast<float>(m_Clip.bottom) * m_ScaleY ));
        return rect;
    }


    void Driver::ResolveFrame()
    {
        if (m_Resolve && m_Frame && m_Resolved)
        {
            m_Context->ResolveSubresource( m_Resolved.Get(), 0, m_Frame.Get(), 0, DXGI_FORMAT_B8G8R8A8_UNORM );
        }
    }


    void Driver::DownsampleFrame(
        bool front
    )
    {
        if (!front)
            ResolveFrame();

        const float destination[4] = { 0, 0, static_cast<float>(m_Width), static_cast<float>(m_Height) };
        const float source[4] = { 0, 0, 1, 1 };

        Blit( front ? m_FrontView.Get() : m_ResolvedView.Get(), m_GameFrameView.Get(), m_Width, m_Height, destination, source, 1.0f,
            m_PresentSampler.Get() );
    }


    void Driver::Blit(
        ID3D11ShaderResourceView * source,
        ID3D11RenderTargetView * target,
        int target_width,
        int target_height,
        const float * destination_rect,
        const float * source_rect,
        float brightness,
        ID3D11SamplerState * sampler
    )
    {
        PresentConstants constants = {};
        std::memcpy( constants.m_Rect, destination_rect, sizeof( constants.m_Rect ) );
        std::memcpy( constants.m_Source, source_rect, sizeof( constants.m_Source ) );

        constants.m_Params[0] = brightness;
        constants.m_Params[1] = static_cast<float>(target_width);
        constants.m_Params[2] = static_cast<float>(target_height);

        D3D11_MAPPED_SUBRESOURCE mapped = {};
        if (FAILED( m_Context->Map( m_PresentConstants.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped ) ))
            return;
        std::memcpy( mapped.pData, &constants, sizeof( constants ) );
        m_Context->Unmap( m_PresentConstants.Get(), 0 );

        ID3D11ShaderResourceView * none[MAX_STAGES] = {};
        m_Context->PSSetShaderResources( 0, MAX_STAGES, none );
        m_Context->OMSetRenderTargets( 1, &target, nullptr );
        D3D11_VIEWPORT viewport = { 0, 0, static_cast<float>(target_width), static_cast<float>(target_height), 0, 1 };
        m_Context->RSSetViewports( 1, &viewport );
        m_Context->RSSetState( m_PlainRaster.Get() );

        const float factor[4] = {};
        m_Context->OMSetBlendState( m_OpaqueBlend.Get(), factor, 0xFFFFFFFF );
        m_Context->OMSetDepthStencilState( m_ClearColorOnly.Get(), 0 );
        m_Context->IASetInputLayout( nullptr );
        m_Context->IASetPrimitiveTopology( D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP );
        m_Context->VSSetShader( m_PresentVs.Get(), nullptr, 0 );
        m_Context->PSSetShader( m_PresentPs.Get(), nullptr, 0 );

        ID3D11Buffer * buffer = m_PresentConstants.Get();
        m_Context->VSSetConstantBuffers( 0, 1, &buffer );
        m_Context->PSSetConstantBuffers( 0, 1, &buffer );
        m_Context->PSSetShaderResources( 0, 1, &source );
        m_Context->PSSetSamplers( 0, 1, &sampler );
        m_Context->Draw( 4, 0 );
        m_Context->PSSetShaderResources( 0, MAX_STAGES, none );
    }


    void Driver::BuildModeList()
    {
        m_Modes.clear();
        m_Modes.resize( 6 );

        // Entries 1 to 5 are the fixed slots the game expects
        const int fixed[5][2] = { { 640, 480 }, { 800, 600 }, { 1024, 768 }, { 1280, 1024 }, { 1600, 1200 } };

        for (int i = 0; i < 5; ++i)
        {
            ModeRecord & mode = m_Modes[i + 1];
            mode.m_Width = fixed[i][0];
            mode.m_Height = fixed[i][1];
            mode.m_Bpp = 16;
            mode.m_Format = formats::RGB565;
            mode.m_Valid = 1;
            mode.m_Buffers = 3;
            mode.m_Capability = 2;
        }

        auto add = [&] ( int width, int height )
        {
            for (int bpp : { 16, 32 })
            {
                const bool exists = std::any_of( m_Modes.begin() + 1, m_Modes.end(), [&] ( const ModeRecord & mode )
                {
                    return mode.m_Width == width && mode.m_Height == height && mode.m_Bpp == bpp;
                } );

                if (!exists)
                {
                    ModeRecord mode = {};
                    mode.m_Width = width;
                    mode.m_Height = height;
                    mode.m_Bpp = bpp;
                    mode.m_Format = bpp == 32 ? formats::ARGB8888 : formats::RGB565;
                    mode.m_Valid = 1;
                    mode.m_Buffers = 3;
                    mode.m_Capability = 2;
                    m_Modes.push_back( mode );
                }
            }
        };

        // Every mode of the primary display, the frame is rendered at any size anyway.
        DEVMODEA dev = {};
        dev.dmSize = sizeof( dev );

        for (DWORD i = 0; ::EnumDisplaySettingsA( nullptr, i, &dev ) != FALSE; ++i)
        {
            if (dev.dmBitsPerPel >= 16 && dev.dmPelsWidth >= 640 && dev.dmPelsHeight >= 480)
            {
                add( static_cast<int>(dev.dmPelsWidth), static_cast<int>(dev.dmPelsHeight) );
            }
        }

        for (const auto & fixed_mode : fixed)
        {
            add( fixed_mode[0], fixed_mode[1] );
        }

        Log( "%d display modes", static_cast<int>(m_Modes.size()) - 1 );
    }

    // THRASH entry points.

    AboutBlock * Driver::About()
    {
        if (m_Modes.empty())
            BuildModeList();

        m_FormatFlags.fill( 0 );
        m_FormatFlags[formats::ARGB1555] = 1;
        m_FormatFlags[formats::RGB565] = 1;
        m_FormatFlags[formats::ARGB8888] = 1;
        m_FormatFlags[formats::ARGB4444] = 1;

        AboutBlock & about = m_About;
        about = {};
        about.m_Signature = ABOUT_SIGNATURE;
        about.m_Size = sizeof( AboutBlock );
        about.m_Version = DRIVER_VERSION;

        // Square textures, power of 2 width and height, windowed capable.
        about.m_Flags = 0x01 | 0x02 | 0x04 | 0x08 | 0x20;
        about.m_TextureWidthMin = 1;
        about.m_TextureWidthMax = 4096;
        about.m_TextureWidthMultiple = 1;
        about.m_TextureHeightMin = 1;
        about.m_TextureHeightMax = 4096;
        about.m_TextureHeightMultiple = 1;
        about.m_FormatCount = static_cast<std::int32_t>(m_FormatFlags.size());
        about.m_Formats = m_FormatFlags.data();
        about.m_PaletteFormatCount = static_cast<std::int32_t>(m_PaletteFlags.size());
        about.m_PaletteFormats = m_PaletteFlags.data();
        about.m_ModeCount = static_cast<std::int32_t>(m_Modes.size()) - 1;
        about.m_Modes = m_Modes.data();
        about.m_Stages = MAX_STAGES;
        about.m_Subtype = SUBTYPE;
        about.m_TextureMemory = TEXTURE_MEMORY;
        about.m_Author = AUTHOR;
        about.m_DxVersion = DX_VERSION;
        std::strncpy( about.m_Name, "Direct3D 11", sizeof( about.m_Name ) - 1 );
        return &about;
    }


    int Driver::Init()
    {
        Log( "THRASH_init" );

        LoadConfig();
        MakeDpiAware();

        if (!CreateDevice())
        {
            return 0;
        }

        BuildModeList();
        m_D3D.Reset();
        m_StateStore.clear();
        return 1;
    }


    void Driver::LoadConfig()
    {
        if (m_ConfigLoaded)
            return;

        m_ConfigLoaded = true;

        char path[MAX_PATH] = {};
        ::GetModuleFileNameA( nullptr, path, MAX_PATH );

        std::string ini = path;
        const std::size_t slash = ini.find_last_of( "\\/" );
        ini = (slash != std::string::npos ? ini.substr( 0, slash + 1 ) : std::string()) + "nfs5_enhanced.ini";

        m_ConfigScale = static_cast<int>(::GetPrivateProfileIntA( "Dx11", "ResolutionScale", 0, ini.c_str() ));
        m_ConfigSamples = static_cast<int>(::GetPrivateProfileIntA( "Dx11", "Antialiasing", 4, ini.c_str() ));
        m_ConfigAnisotropy = static_cast<int>(::GetPrivateProfileIntA( "Dx11", "Anisotropy", 0, ini.c_str() ));
        m_ConfigWindowMode = std::clamp( static_cast<int>(::GetPrivateProfileIntA( "Dx11", "WindowMode", 0, ini.c_str() )), 0, 2 );
        m_ConfigWindowWidth = static_cast<int>(::GetPrivateProfileIntA( "Dx11", "WindowWidth", 0, ini.c_str() ));
        m_ConfigWindowHeight = static_cast<int>(::GetPrivateProfileIntA( "Dx11", "WindowHeight", 0, ini.c_str() ));
        m_ConfigVsync = ::GetPrivateProfileIntA( "Dx11", "VSync", 1, ini.c_str() ) != 0;
        m_ConfigMinimize = ::GetPrivateProfileIntA( "Dx11", "MinimizeOnFocusLoss", 1, ini.c_str() ) != 0;
        m_TraceLines = static_cast<int>(::GetPrivateProfileIntA( "Dx11", "Trace", 0, ini.c_str() ));

        Log( "Config ResolutionScale %d Antialiasing %d Anisotropy %d WindowMode %d Window %dx%d", m_ConfigScale, m_ConfigSamples, m_ConfigAnisotropy,
            m_ConfigWindowMode, m_ConfigWindowWidth, m_ConfigWindowHeight );
        Log( "Config VSync %d MinimizeOnFocusLoss %d", m_ConfigVsync ? 1 : 0, m_ConfigMinimize ? 1 : 0 );
        m_ConfigTlEyes = ::GetPrivateProfileIntA( "Dx11", "VrTlEyes", 0, ini.c_str() ) != 0;
        m_ConfigCarMirror = ::GetPrivateProfileIntA( "Dx11", "VrCarMirror", 1, ini.c_str() ) != 0;
        // VrCarMirrorCheck=1 (tests): also match the glass in the game's TL and log its distance to the static glass.
        m_ConfigCarMirrorCheck = ::GetPrivateProfileIntA( "Dx11", "VrCarMirrorCheck", 0, ini.c_str() ) != 0;
        // VrDashCheck=1 (tests): search the dials in the batches as before and log their distance to the static ones.
        m_ConfigDashCheck = ::GetPrivateProfileIntA( "Dx11", "VrDashCheck", 0, ini.c_str() ) != 0;
        m_ConfigSkyInfinity = ::GetPrivateProfileIntA( "Dx11", "VrSkyInfinity", 1, ini.c_str() ) != 0;
        m_ConfigForceMips = ::GetPrivateProfileIntA( "Dx11", "ForceMipFilter", 1, ini.c_str() ) != 0;
        m_ConfigDesktopWorld = static_cast<int>( ::GetPrivateProfileIntA( "Dx11", "VrDesktopWorld", -1, ini.c_str() ) );
        m_ConfigProfile = ::GetPrivateProfileIntA( "Dx11", "VrProfile", 0, ini.c_str() ) != 0;
        m_ShadowLiftM = std::clamp( static_cast<int>(::GetPrivateProfileIntA( "Dx11", "VrShadowLift", 10, ini.c_str() )), 0, 30 ) * 0.01f; // centimetres
        m_ConfigStereoMirror = ::GetPrivateProfileIntA( "Dx11", "VrStereoMirror", 1, ini.c_str() ) != 0;
        m_ConfigPerformanceCores = ::GetPrivateProfileIntA( "Dx11", "VrPerformanceCores", 1, ini.c_str() ) != 0;
        // VrSideMirrorStereo (percent): the eyes' distance the door mirrors are drawn with, 100 as the mirror is (flat: far
        // things 6.5 cm apart on the small glass, too far to fuse; convex, VrSideMirrorZoom: 1/zoom of that), 0 one picture.
        m_SideMirrorStereo = float( std::clamp( ::GetPrivateProfileIntA( "Dx11", "VrSideMirrorStereo", 100, ini.c_str() ), 0u, 100u ) ) / 100.0f;
        m_ConfigDynReflect = ::GetPrivateProfileIntA( "Dx11", "VrDynamicReflections", 1, ini.c_str() ) != 0;
        m_ConfigDeferEyes = ::GetPrivateProfileIntA( "Dx11", "VrDeferEyes", 1, ini.c_str() ) != 0;
        m_DumpCubes = ::GetPrivateProfileIntA( "Dx11", "VrDumpCubes", 0, ini.c_str() ) != 0;
        m_SnapshotFrames = std::clamp( static_cast<unsigned>( ::GetPrivateProfileIntA( "Dx11", "VrSnapshotFrames", 1, ini.c_str() ) ), 1u, 16u );
        m_EnvSize = std::clamp( static_cast<UINT>( ::GetPrivateProfileIntA( "Dx11", "VrReflectionSize", 512, ini.c_str() ) ), 32u, 1024u );
        m_SkySize = std::clamp( m_EnvSize / 2, 64u, 512u ); // the sky is soft: half the scenery cubes' size
        m_ConfigFaces = ::GetPrivateProfileIntA( "Dx11", "VrReflectionFaces", 1, ini.c_str() ) != 0;
        m_EnvSources = std::clamp( static_cast<int>( ::GetPrivateProfileIntA( "Dx11", "VrReflectionSources", 0, ini.c_str() ) ), 0, 2 );
        m_EnvShiftMode = std::clamp( static_cast<int>( ::GetPrivateProfileIntA( "Dx11", "VrReflectionShift", 2, ini.c_str() ) ), 0, 2 );
        m_EnvOrigin = ::GetPrivateProfileIntA( "Dx11", "VrReflectionOrigin", 1, ini.c_str() ) != 0;
        {
            char text[32] = {};
            ::GetPrivateProfileStringA( "Dx11", "VrReflectionNear", "", text, sizeof( text ), ini.c_str() );
            if (text[0]) { const float v = float( std::atof( text ) ); if (v >= 0.1f && v <= 20.0f) m_EnvNear = v; }
            ::GetPrivateProfileStringA( "Dx11", "VrReflectionMix", "", text, sizeof( text ), ini.c_str() );
            if (text[0]) { const float v = float( std::atof( text ) ); if (v >= 0.0f && v <= 1.0f) m_EnvMix = v; }
            ::GetPrivateProfileStringA( "Dx11", "VrReflectionBlur", "", text, sizeof( text ), ini.c_str() );
            if (text[0]) { const float v = float( std::atof( text ) ); if (v >= 0.0f && v <= 6.0f) m_EnvBlur = v; }
            const int smooth = std::clamp( static_cast<int>( ::GetPrivateProfileIntA( "Dx11", "VrReflectionSmooth", 60, ini.c_str() ) ), 0, 90 );
            m_EnvSmoothCos = smooth > 0 ? float( std::cos( smooth * 0.017453292519943295 ) ) : 1.0f;
        }
        {
            char text[32] = {};
            ::GetPrivateProfileStringA( "Dx11", "VrMirrorZoom", "", text, sizeof( text ), ini.c_str() );
            const float zoom = text[0] ? float( std::atof( text ) ) : 0.0f;
            if (zoom >= 1.0f && zoom <= 8.0f) m_MirrorZoom = zoom;
            // VrSideMirrorZoom: the door mirrors convex the same way (the observer widens their pass to match).
            ::GetPrivateProfileStringA( "Dx11", "VrSideMirrorZoom", "", text, sizeof( text ), ini.c_str() );
            const float side = text[0] ? float( std::atof( text ) ) : 0.0f;
            if (side >= 1.0f && side <= 8.0f) m_SideMirrorZoom = side;
        }
        m_DesktopView = std::min( 3u, static_cast<unsigned>( ::GetPrivateProfileIntA( "Dx11", "VrDesktopView", 0, ini.c_str() ) ) );
        // HUD panels in the cockpit: VrHudMap / Info / Gauges / Gear / Center / Damage = x,y,z,width (metres in the
        // seated frame: +x right, +y up, +z forward from the recentred head) or 0 to hide; defaults in hud_panels_layer.hpp.
        m_LiveNative.setHudPanels( ::GetPrivateProfileIntA( "Dx11", "VrHudPanels", 1, ini.c_str() ) != 0 );
        m_LiveNative.setHudAvoid( ::GetPrivateProfileIntA( "Dx11", "VrHudAvoid", 1, ini.c_str() ) != 0 ); // the map and the positions step aside from the car's mirrors
        {
            static const char * const keys[] = {"VrHudMap", "VrHudInfo", "VrHudGauges", "VrHudGear", "VrHudCenter", "VrHudDamage", "VrHudMirror"};
            for (unsigned i = 0; i < 7; ++i)
            {
                char text[96] = {};
                ::GetPrivateProfileStringA( "Dx11", keys[i], "", text, sizeof( text ), ini.c_str() );
                float v[4];
                if (std::sscanf( text, "%f,%f,%f,%f", v, v + 1, v + 2, v + 3 ) == 4) m_LiveNative.setHudPanel( i, v, true );
                else if (text[0] == '0' && !text[1]) m_LiveNative.setHudPanel( i, nullptr, false );
                else if (text[0] == '1' && !text[1]) m_LiveNative.setHudPanel( i, nullptr, true );
            }
        }
        m_LiveNative.setReversedDepth( ::GetPrivateProfileIntA( "Dx11", "VrReversedDepth", 1, ini.c_str() ) != 0 );
        {
            m_GlassKeys.assign( std::begin( mirror_glass::kKeys ), std::end( mirror_glass::kKeys ) );
            m_GlassModels.assign( std::begin( mirror_glass::kModels ), std::end( mirror_glass::kModels ) );
            m_GlassOrder.resize( m_GlassKeys.size() );
            for (unsigned k = 0; k < m_GlassOrder.size(); ++k) m_GlassOrder[k] = k;
            std::sort( m_GlassOrder.begin(), m_GlassOrder.end(), [&]( unsigned a, unsigned b ) { return m_GlassKeys[a].u < m_GlassKeys[b].u; } );
            m_GlassCand.assign( m_GlassKeys.size(), GlassCandidates{} );
        }
        {
            // VrDashGauges=1: the game's HUD speedometer/tachometer on the car's own dials (TL eyes only).
            m_ConfigDashGauges = ::GetPrivateProfileIntA( "Dx11", "VrDashGauges", 1, ini.c_str() ) != 0;
            m_DashOrder.resize( std::size( dash_gauges::kKeys ) );
            for (unsigned k = 0; k < m_DashOrder.size(); ++k) m_DashOrder[k] = k;
            std::sort( m_DashOrder.begin(), m_DashOrder.end(), []( unsigned a, unsigned b ) { return dash_gauges::kKeys[a].u < dash_gauges::kKeys[b].u; } );
            m_DashCand.assign( m_DashOrder.size(), dash_gauges::Candidates{} );
            m_DashNeedleOrder.resize( std::size( dash_gauges::kNeedles ) );
            for (unsigned k = 0; k < m_DashNeedleOrder.size(); ++k) m_DashNeedleOrder[k] = k;
            std::sort( m_DashNeedleOrder.begin(), m_DashNeedleOrder.end(), []( unsigned a, unsigned b ) { return dash_gauges::kNeedles[a].u[0] < dash_gauges::kNeedles[b].u[0]; } );
            Log( "Config VrDashGauges %d (%u car models, %u dials)", m_ConfigDashGauges ? 1 : 0, unsigned( std::size( dash_gauges::kModels ) ), unsigned( std::size( dash_gauges::kDials ) ) );
        }
        {
            // VrHideHands: the cockpit driver's arms (default 2: their dark sleeves run from the wheel down past the lower
            // edge of the view and in VR cover it) are drawn only from VrArmNear cm from the eyes on (per pixel, ArmPS): the
            // hands and the forearm by them stay; 1 hands and arms left out, 0 nothing. Recognised by their texture
            // coordinates (hand_triangles) within a metre, pieces the game cut at its screen edge too.
            m_ConfigHideHands = std::clamp( int( ::GetPrivateProfileIntA( "Dx11", "VrHideHands", 2, ini.c_str() ) ), 0, 2 );
            m_ConfigArmNear = std::clamp( int( ::GetPrivateProfileIntA( "Dx11", "VrArmNear", 30, ini.c_str() ) ), 0, 100 );
            // VrArmKeep: the arms are drawn only within this many cm of the hands (their centres, per pixel), so the forearm
            // by the wheel stays and the upper arm by the eyes goes whatever its depth; VrArmNear when no hand is seen.
            m_ConfigArmKeep = std::clamp( int( ::GetPrivateProfileIntA( "Dx11", "VrArmKeep", 22, ini.c_str() ) ), 0, 100 );
            // VrAsyncFrameReads=1: the game's small frame reads (sun glare, every frame) do not wait for the GPU.
            m_ConfigAsyncReads = ::GetPrivateProfileIntA( "Dx11", "VrAsyncFrameReads", 1, ini.c_str() ) != 0;
            Log( "Config VrHideHands %d VrArmNear %d cm VrArmKeep %d cm (%u triangle keys)", m_ConfigHideHands, m_ConfigArmNear, m_ConfigArmKeep, unsigned( std::size( hand_triangles::kKeys ) ) );
        }
        m_LiveNative.setTlEyes( m_ConfigTlEyes );
        m_LiveNative.setCameraFollow( m_ConfigTlEyes && ::GetPrivateProfileIntA( "Dx11", "VrCameraFollow", 1, ini.c_str() ) != 0 );
        if (m_ConfigTlEyes) { fast_read::install(); Log( "Config VrTlEyes 1: eye targets redraw desktop TL batches" ); }
    }

    void Driver::MakeDpiAware()
    {
        // The frame is presented at physical pixels, a DPI virtualized window would be
        // scaled up again by the compositor.
        using SetContextFn = BOOL( WINAPI * )(HANDLE);
        using SetThreadContextFn = HANDLE( WINAPI * )(HANDLE);
        const HMODULE user32 = ::GetModuleHandleA( "user32.dll" );
        const auto set_process = reinterpret_cast<SetContextFn>(reinterpret_cast<void *>(::GetProcAddress( user32, "SetProcessDpiAwarenessContext" )));
        const auto set_thread = reinterpret_cast<SetThreadContextFn>(reinterpret_cast<void *>(::GetProcAddress( user32, "SetThreadDpiAwarenessContext" )));
        const HANDLE per_monitor_v2 = reinterpret_cast<HANDLE>(static_cast<std::intptr_t>(-4));

        if (set_process != nullptr)
        {
            set_process( per_monitor_v2 );
        }

        if (set_thread != nullptr)
        {
            set_thread( per_monitor_v2 );
        }
    }


    int Driver::Is()
    {
        return 0x55;
    }


    int Driver::SelectDisplay(
        int
    )
    {
        return 1;
    }


    int Driver::SetVideoMode(
        int mode,
        int,
        int depth
    )
    {
        if (!CreateDevice())
        {
            return 0;
        }

        if (m_Modes.empty())
        {
            BuildModeList();
        }

        if (mode < 1 || mode >= static_cast<int>( m_Modes.size() ))
        {
            Log( "setvideomode: mode %d out of range", mode );
            return 0;
        }

        const ModeRecord & record = m_Modes[static_cast<std::size_t>( mode )];
        Log( "setvideomode %d: %dx%d depth %d", mode, record.m_Width, record.m_Height, depth );

        Flush();

        if (m_Locked)
        {
            UnlockWindow( nullptr );
        }

        m_Width = record.m_Width;
        m_Height = record.m_Height;

        // Color depth as dx7z picks it, '1' means 16 bit, '2' means 32 bit, capped by the mode.
        int bits = depth == 1 ? 16 : (depth == 2 ? 32 : depth);
        if (record.m_Bpp < bits)
        {
            bits = 16;
        }

        m_FrameBits = bits >= 24 ? 32 : 16;
        FitWindow();

        if (!CreateSwapChain())
        {
            return 0;
        }

        EnterFullscreen();

        if (!CreateFrame( record.m_Width, record.m_Height ))
        {
            return 0;
        }

        // Defaults as dx7z applies them in 6000A630.
        m_D3D.Reset();
        SetState( 0x130, 0 );
        SetState( 1, 0 );
        SetState( 2, 1 );
        SetState( 7, 1 );
        SetState( 6, 1 );
        SetState( 10, 2 );
        SetState( 0x24, 0x10 );
        SetState( 0x0B, 1 );
        SetState( 3, 0 );
        SetState( 0x0C, 0 );
        SetState( 5, 1 );
        SetState( 0x14, 0 );
        SetState( 0x15, 0 );
        SetState( 0x0E, 0 );
        SetState( 0x16, 0 );
        SetState( 0x17, 0x3F800000 );
        SetState( 0x0F, 0xFFFFFFFF );
        SetState( 0x38, 0 );
        SetState( 0x0D, 0 );
        SetState( 0x2E, 0x3F800000 );
        SetState( 0x18, 0 );
        SetState( 8, 0 );
        SetState( 0x2A, 0 );
        SetState( 0x29, 0 );
        SetState( 0x10029, 0 );
        SetState( 0x2F, 0 );
        SetState( 0x3B, 0 );
        SetState( 0x43, 0x3F800000 );
        SetState( 0x3C, 1 );
        SetState( 4, depth >= 1 ? 2 : 0 );
        SetState( 0x28, 3 );

        // State '3E' counts mode changes.
        StoreState( 0x3E, static_cast<std::uint32_t>(GetState( 0x3E ) + 1) );

        // State '1D' points to the frame description taken from a lock of the back buffer, the
        // game reads the pixel format from it right after the mode change.
        m_FrameInfo = {};
        Window( 1 );

        if (const LockInfo * lock = LockWindow())
        {
            m_FrameInfo = *lock;
            UnlockWindow( nullptr );
        }

        Window( 0 );

        if (m_FrameInfo.m_Pitch == 0)
        {
            m_FrameInfo.m_Pitch = m_Width * (m_FrameBits / 8);
            m_FrameInfo.m_Format = m_FrameBits == 16 ? formats::RGB565 : formats::ARGB8888;
            m_FrameInfo.m_Width = m_Width;
            m_FrameInfo.m_Height = m_Height;
        }

        m_FrameInfo.m_Bits = nullptr;
        StoreState( 0x1D, static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&m_FrameInfo)) );

        TextureReset();
        return 1;
    }


    int Driver::Restore()
    {
        Log( "THRASH_restore" );
        Flush();
        m_NativeCapture.abort();

        // The game is leaving: the XR session ends here, while this driver, its OpenXR loader and SteamVR's client are
        // all alive (a later configure starts it again). Left open, it outlived the driver (unloaded next) and SteamVR's
        // client cleaned it up as the process ended, which crashed in a lock (VR exits, 2026-10-30).
        Log( "XR stop: %u", m_LiveNative.stopXR() );

        if (m_Locked)
        {
            UnlockWindow( nullptr );
        }

        TextureReset();

        // The game unloads the driver next, everything is released here and not at unload.
        ReleaseAll();
        return 1;
    }


    void Driver::ReleaseAll()
    {
        m_HudCorner=0; m_LiveNative.reset();
        if (m_Context)
        {
            m_Context->ClearState();
            m_Context->Flush();
        }

        ReleaseFrame();
        m_BackBufferView.Reset();

        if (m_SwapChain)
        {
            m_SwapChain->SetFullscreenState( FALSE, nullptr );
        }

        m_SwapChain.Reset();
        m_BackBufferWidth = 0;
        m_BackBufferHeight = 0;
        m_WindowPlaced = false;
        m_LastPresentResult = S_OK;
        m_Inactive = false;
        m_ReenterFullscreen = false;
        RestoreWindowProc();
        RestoreImports();

        m_Samplers.clear();
        m_Blends.clear();
        m_DepthStates.clear();
        m_Rasters.clear();
        m_DepthStatesReversed.clear();
        m_LastBlend = nullptr; m_LastDepth = m_LastReversed = nullptr; m_LastRaster = nullptr; for (auto & s : m_LastSampler) s = nullptr;
        m_SceneVs.Reset();
        m_ScenePs.Reset();
        m_EyeQueue.clear(); m_CubeQueue.clear(); m_DrawBlocks.clear(); m_EyeBlocks.clear(); m_DrawBlockBuffer.Reset(); m_EyeBlockBuffer.Reset(); m_DrawBlockCapacity = m_EyeBlockCapacity = 0; m_Context1.Reset(); m_DeferReady = false;
        m_CubeGs.Reset(); m_CubeFreeGs.Reset(); m_ReflectPs.Reset(); m_ArmPs.Reset(); m_ArmBuffer.Reset(); m_ArmRasters.clear(); m_EnvDrawConstants.Reset(); m_MainFogValid = false; m_ReflectOn.Reset(); m_ReflectOff.Reset(); m_CubeBuffer.Reset(); m_EnvSampler.Reset(); m_CaptureBlends.clear();
        for (auto & cube : m_EnvCubes) cube = {};
        for (auto & cube : m_SideCubes) cube = {};
        for (auto & cube : m_SideFreeCubes) cube = {};
        m_SideQueue.clear(); m_SideCaptured = m_SideCleared = m_SideReady = false;
        for (auto & cube : m_SkyCubes) cube = {};
        m_SkyQueue.clear(); m_SkyCleared = m_SkyReady = false;
        for (auto & buffer : m_CubeFaceBuffers) buffer.Reset();
        m_EnvPointSampler.Reset();
        m_NoDepthWrite.clear();
        m_FacesOn = false; m_FacesDrawn = m_FacesRead = 0; m_MirrorFace = 0;
        m_EnvCaptured = m_EnvReady = false; m_EnvFlip = ~0ull; m_BlendApplied = nullptr;
        m_SceneLayout.Reset();
        m_PresentVs.Reset();
        m_PresentPs.Reset();
        m_ClearVs.Reset();
        m_ClearPs.Reset();
        m_DrawConstants.Reset();
        m_EyeConstants.Reset();
        m_PresentConstants.Reset();
        m_ClearConstants.Reset();
        m_VertexBuffer.Reset();
        m_IndexBuffer.Reset();
        m_PresentSampler.Reset();
        m_PointSampler.Reset();
        m_OpaqueBlend.Reset();
        m_PlainRaster.Reset();
        m_ClearDepth.Reset();
        m_ClearColorOnly.Reset();
        m_Context.Reset();
        m_Device.Reset();

        Log( "Device released" );
    }


    int Driver::Window(
        int window
    )
    {
        StoreState( 0x3B, static_cast<std::uint32_t>(window) );

        if (window != m_SelectedWindow)
        {
            Trace( "window %d", window );
        }

        m_SelectedWindow = window;
        return window != 0 && m_Frame;
    }


    void Driver::ClearWindow()
    {
        if (!m_FrameView)
            return;

        Flush();

        if (m_Locked)
        {
            UnlockWindow( nullptr );
        }

        if (m_EnvSideActive) return; // a reflection side pass (full-screen viewport) must not clear the frame
        const bool depth_only = m_SelectedWindow == 3 || m_SelectedWindow == 5;
        if (m_TlDump == 2) { ++m_TlDumpLines; Log( "  CLEAR window %d depthOnly %d rect %ld %ld %ld %ld depth %g", m_SelectedWindow, depth_only ? 1 : 0, m_Clip.left, m_Clip.top, m_Clip.right, m_Clip.bottom, m_ClearDepthValue ); }
        const bool full = m_Clip.left <= 0 && m_Clip.top <= 0 && m_Clip.right >= m_Width && m_Clip.bottom >= m_Height;

        float color[4];
        ColorToFloat4( m_BackgroundColor, color );

        if (full)
        {
            if (!depth_only)
            {
                m_Context->ClearRenderTargetView( m_FrameView.Get(), color );
                std::memcpy( m_SkyColor, color, sizeof( m_SkyColor ) ); m_SkyColor[3] = 1;
            }

            m_Context->ClearDepthStencilView( m_DepthView.Get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, m_ClearDepthValue, 0 );
            m_NativeCapture.clear(ScaledClip(),true,depth_only,color,m_ClearDepthValue);
            return;
        }

        ClearConstants constants = {};
        const D3D11_RECT clip = ScaledClip();
        constants.m_Rect[0] = static_cast<float>(clip.left);
        constants.m_Rect[1] = static_cast<float>(clip.top);
        constants.m_Rect[2] = static_cast<float>(clip.right - clip.left);
        constants.m_Rect[3] = static_cast<float>(clip.bottom - clip.top);
        constants.m_Target[0] = static_cast<float>(m_RenderWidth);
        constants.m_Target[1] = static_cast<float>(m_RenderHeight);
        constants.m_Target[2] = m_ClearDepthValue;
        std::memcpy( constants.m_Color, color, sizeof( color ) );

        D3D11_MAPPED_SUBRESOURCE mapped = {};
        if (FAILED( m_Context->Map( m_ClearConstants.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped ) ))
            return;
        std::memcpy( mapped.pData, &constants, sizeof( constants ) );
        m_Context->Unmap( m_ClearConstants.Get(), 0 );

        ID3D11RenderTargetView * target = m_FrameView.Get();
        m_Context->OMSetRenderTargets( 1, &target, m_DepthView.Get() );

        D3D11_VIEWPORT viewport = { 0, 0, static_cast<float>(m_RenderWidth), static_cast<float>(m_RenderHeight), 0, 1 };
        m_Context->RSSetViewports( 1, &viewport );
        m_Context->RSSetState( m_PlainRaster.Get() );

        const float factor[4] = {};
        D3D11_BLEND_DESC mask_desc = {};
        mask_desc.RenderTarget[0].RenderTargetWriteMask = depth_only ? 0 : D3D11_COLOR_WRITE_ENABLE_ALL;
        ComPtr<ID3D11BlendState> mask;
        m_Device->CreateBlendState( &mask_desc, mask.Put() );
        m_Context->OMSetBlendState( mask.Get(), factor, 0xFFFFFFFF );
        m_Context->OMSetDepthStencilState( m_ClearDepth.Get(), 0 );
        m_Context->IASetInputLayout( nullptr );
        m_Context->IASetPrimitiveTopology( D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP );
        m_Context->VSSetShader( m_ClearVs.Get(), nullptr, 0 );
        m_Context->PSSetShader( m_ClearPs.Get(), nullptr, 0 );
        ID3D11Buffer * buffer = m_ClearConstants.Get();
        m_Context->VSSetConstantBuffers( 0, 1, &buffer );
        m_Context->PSSetConstantBuffers( 0, 1, &buffer );
        m_Context->Draw( 4, 0 );
        m_NativeCapture.clear(clip,false,depth_only,color,m_ClearDepthValue);
    }


    int Driver::Clip(
        int x0,
        int y0,
        int x1,
        int y1
    )
    {
        Trace( "clip %d %d %d %d", x0, y0, x1, y1 );
        Flush();

        m_Clip.left = std::clamp( x0, 0, std::max( m_Width, 0 ) );
        m_Clip.top = std::clamp( y0, 0, std::max( m_Height, 0 ) );
        m_Clip.right = std::clamp( x1, 0, std::max( m_Width, 0 ) );
        m_Clip.bottom = std::clamp( y1, 0, std::max( m_Height, 0 ) );
        return 1;
    }


    int Driver::FlushWindow()
    {
        Flush();
        return 1;
    }


    void Driver::BusyFlip()
    {
        if (!m_BusyDisjoint)
        {
            D3D11_QUERY_DESC disjoint = {D3D11_QUERY_TIMESTAMP_DISJOINT, 0}, stamp = {D3D11_QUERY_TIMESTAMP, 0};
            if (FAILED( m_Device->CreateQuery( &disjoint, m_BusyDisjoint.Put() ) )) return;
            m_BusyQueries.resize( 16384 ); m_BusyTags.assign( 8192, 0 );
            for (auto & q : m_BusyQueries) if (FAILED( m_Device->CreateQuery( &stamp, q.Put() ) )) { m_BusyQueries.clear(); m_BusyDisjoint.Reset(); return; }
        }
        if (m_BusySampling) { BusyDone( m_BusyFrameMark, 7 ); m_Context->End( m_BusyDisjoint.Get() ); m_BusySampling = false; m_BusyPending = true; m_BusyFlip = m_FlipCount; }
        else if (m_BusyPending && m_FlipCount - m_BusyFlip >= 3)
        {
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj = {};
            if (m_Context->GetData( m_BusyDisjoint.Get(), &dj, sizeof( dj ), D3D11_ASYNC_GETDATA_DONOTFLUSH ) != S_OK) return;
            double sum = 0, tags[8] = {}; bool ok = !dj.Disjoint && dj.Frequency;
            for (unsigned i = 0; ok && i + 1 < m_BusyUsed; i += 2)
            {
                UINT64 a = 0, b = 0;
                if (m_Context->GetData( m_BusyQueries[i].Get(), &a, 8, D3D11_ASYNC_GETDATA_DONOTFLUSH ) != S_OK || m_Context->GetData( m_BusyQueries[i + 1].Get(), &b, 8, D3D11_ASYNC_GETDATA_DONOTFLUSH ) != S_OK) { ok = false; break; }
                if (b > a) { tags[m_BusyTags[i / 2] & 7] += double( b - a ); if (m_BusyTags[i / 2] == 0) sum += double( b - a ); }
            }
            if (ok && m_BusyUsed) { m_BusySum += sum * 1000.0 / double( dj.Frequency ); ++m_BusyFrames; m_BusyBatches += m_BusyUsed / 2; for (int k = 0; k < 8; ++k) m_BusyTagSum[k] += tags[k] * 1000.0 / double( dj.Frequency ); }
            m_BusyPending = false;
        }
        else if (!m_BusyPending && m_FlipCount % 60 == 0) { m_BusyUsed = 0; m_Context->Begin( m_BusyDisjoint.Get() ); m_BusySampling = true; m_BusyFrameMark = BusyMark(); }
    }

    int Driver::BusyMark()
    {
        if (!m_BusySampling || m_BusyUsed + 2 > m_BusyQueries.size()) return -1;
        const int mark = int( m_BusyUsed );
        m_BusyUsed += 2;
        m_Context->End( m_BusyQueries[mark].Get() );
        return mark;
    }

    void Driver::BusyDone( int mark, unsigned tag )
    {
        if (mark < 0) return;
        m_Context->End( m_BusyQueries[mark + 1].Get() );
        m_BusyTags[mark / 2] = std::uint8_t( tag );
    }

    void Driver::PageFlip()
    {
        // GPU sampling turns over at the end of the flip, so a sampled frame includes its own flip work.
        struct FlipEnd { Driver & d; ~FlipEnd() { if (d.m_ConfigTlEyes && d.m_ConfigProfile && d.m_Context) d.BusyFlip(); // GPU sampling: VrProfile only (each sampled frame cost the render thread ~3 ms)
            LARGE_INTEGER now, f; ::QueryPerformanceCounter( &now ); ::QueryPerformanceFrequency( &f ); d.m_HitchFlipWork = double( now.QuadPart - d.m_HitchFlipStart.QuadPart ) * 1000.0 / double( f.QuadPart ); d.m_TraceFlipTicks = now.QuadPart - d.m_HitchFlipStart.QuadPart; } } flipEnd{ *this };
        m_ObservationThread = ::GetCurrentThreadId();
        if (!m_CoresChecked) PreferPerformanceCores();
        if (m_CoreClass.size() > 1)
        {
            const DWORD cpu = ::GetCurrentProcessorNumber();
            ++m_FlipsCoreSampled;
            if (cpu < m_CoreClass.size() && m_CoreClass[cpu] < m_TopCoreClass) ++m_FlipsSlowCore;
        }
        // Test (NFS5_TEST_MIRROR_DUMP=<side mirror passes>): the mirrors' eye images once that many side passes ran,
        // with the geometry of the last side passes before it in the log (tools: stereo check of the door mirrors).
        static const unsigned mirrorDumpAt = [] { char b[16] = {}; return ::GetEnvironmentVariableA( "NFS5_TEST_MIRROR_DUMP", b, sizeof( b ) ) ? unsigned( std::atoi( b ) ) : 0u; }();
        if (mirrorDumpAt && !m_MirrorDumped && m_SideMirrorPasses >= mirrorDumpAt) { m_MirrorDumped = true; m_LiveNative.dumpMirrorImages(); Log( "mirror images dumped after %llu side passes", (unsigned long long)m_SideMirrorPasses ); }
        m_MirrorDumpLog = mirrorDumpAt && !m_MirrorDumped && m_SideMirrorPasses + 4 >= mirrorDumpAt;
        // Page Up / Page Down: the door mirrors' eye distance by 10% (to try in the headset; VrSideMirrorStereo keeps it).
        {
            const bool focused = ::GetForegroundWindow() == m_Window, up = focused && (::GetAsyncKeyState( VK_PRIOR ) & 0x8000), down = focused && (::GetAsyncKeyState( VK_NEXT ) & 0x8000);
            if ((up && !m_MirrorStereoKeys[0]) || (down && !m_MirrorStereoKeys[1]))
            {
                m_SideMirrorStereo = std::clamp( std::round( m_SideMirrorStereo * 10.0f + (up ? 1.0f : -1.0f) ) / 10.0f, 0.0f, 1.0f );
                Log( "door mirror stereo %.0f%%", m_SideMirrorStereo * 100.0f );
            }
            m_MirrorStereoKeys[0] = up; m_MirrorStereoKeys[1] = down;
        }
        ++m_FlipCount;
        {
            // A flip interval over 25 ms and 2.5x the running average: what this driver did since the last flip.
            LARGE_INTEGER f; ::QueryPerformanceCounter( &m_HitchFlipStart ); ::QueryPerformanceFrequency( &f );
            if (m_HitchLastFlip.QuadPart)
            {
                const double ms = double( m_HitchFlipStart.QuadPart - m_HitchLastFlip.QuadPart ) * 1000.0 / double( f.QuadPart );
                TraceFrame();
                if (m_FlipCount > 200 && ms > 25.0 && ms > 2.5 * m_HitchAverage && m_HitchLogged < 500)
                {
                    ++m_HitchLogged;
                    Log( "hitch: flip %llu %.1f ms (average %.1f); since the last flip: textures uploaded %u (%llu KB, %.1f ms), allocated %u, deferred replays %u, frame reads %u (%.1f ms), world eye draws %.1f ms; last flip's own work %.1f ms",
                        (unsigned long long)m_FlipCount, ms, m_HitchAverage, m_HitchTexUploads, (unsigned long long)(m_HitchTexBytes / 1024), m_HitchTexMs, m_HitchTexAllocs, m_HitchReplays, m_HitchSyncs, m_HitchSyncMs, m_HitchEyeMs, m_HitchFlipWork );
                }
                m_HitchAverage = m_HitchAverage > 0 ? m_HitchAverage + (std::min( ms, 100.0 ) - m_HitchAverage) * 0.02 : ms;
            }
            m_HitchLastFlip = m_HitchFlipStart;
            m_HitchTexUploads = m_HitchTexAllocs = m_HitchReplays = m_HitchSyncs = 0; m_HitchTexBytes = 0; m_HitchTexMs = m_HitchSyncMs = m_HitchEyeMs = 0;
        }
        m_GlassFound = 0; m_GlassHoldValid = false; m_GlassMatched = false; // the observer places the glass again before each frame
        if (m_SunBlockUsed) ++m_SunBlockFrames;
        m_SunBlockUsed = false;
        m_SunBlockValid = false; // the observer gives the sun's block again for each frame (NL_SetSunRect)
        m_SideGlassValid[0] = m_SideGlassValid[1] = false;
        EndDashFrame();
        m_MainDepthWritten = false;
        if (m_FlatReflect) m_FramePinholeValid = m_FrameDepthValid = false; // flat: set again by the next Main (none in menus)
        if (m_ConfigTlEyes && m_TlDrawn)
        {
            if (m_HudHistoryLen >= 120) { std::memmove( m_HudHistory, m_HudHistory + 1, 119 ); m_HudHistoryLen = 119; }
            m_HudHistory[m_HudHistoryLen++] = m_TlHudBatches != m_HudBatchesAtFlip ? '1' : '0';
            m_HudHistory[m_HudHistoryLen] = 0;
            if (m_DecalHistoryLen >= 120) { std::memmove( m_DecalHistory, m_DecalHistory + 1, 119 ); m_DecalHistoryLen = 119; }
            m_DecalHistory[m_DecalHistoryLen++] = m_DecalsFrame > 9 ? '+' : char( '0' + m_DecalsFrame );
            m_DecalHistory[m_DecalHistoryLen] = 0;
            m_DecalsFrame = 0;
            m_HudBatchesAtFlip = m_TlHudBatches;
        }
        const bool dumpCube = m_DumpCubes && m_SnapshotLeft > 0;
        if (m_SnapshotLeft) { --m_SnapshotLeft; m_LiveNative.requestSnapshot(); }
        // VrSnapshotFrames > 1: every saved frame is dumped (until the line budget runs out).
        if (m_TlDump == 2 && m_SnapshotLeft > 0 && m_TlDumpLines <= 80000) Log( "TL dump frame %llu (next)", (unsigned long long)m_FlipCount );
        else if (m_TlDump == 2 || m_TlDumpLines > 80000) m_TlDump = 0; else if (m_TlDump == 1) { m_TlDump = 2; Log( "TL dump frame %llu pinhole %d %g %g %g %g depth %g %g size %dx%d", (unsigned long long)m_FlipCount, m_FramePinholeValid ? 1 : 0, m_FramePinhole[0], m_FramePinhole[1], m_FramePinhole[2], m_FramePinhole[3], m_FrameDepth[0], m_FrameDepth[1], m_Width, m_Height ); }
        LARGE_INTEGER stageStart;
        ::QueryPerformanceCounter( &stageStart );
        std::fill( std::begin( m_FlipStageTicks ), std::end( m_FlipStageTicks ), 0 );
        const auto stage = [&]( unsigned index ) { LARGE_INTEGER now; ::QueryPerformanceCounter( &now ); m_FlipStageTicks[index] = now.QuadPart - stageStart.QuadPart; stageStart = now; };
        Flush();
        ReplayDeferred();
        if (m_FacesDrawn) CommitFaces();
        if (dumpCube) DumpEnvCube();
        if (m_FacesOn && m_FlipCount > m_FaceFlip + 30)
        {
            // The face passes stopped: the cubes go back to the rounds of the other passes.
            m_FacesOn = false; m_FacesRead = 0; m_SideReady = m_SkyReady = false;
            m_SideCaptured = m_SideCleared = m_SkyCleared = m_SideAnchored = false; m_SideKinds = 0;
        }
        if (m_SideReady && m_FlipCount > m_SideDoneFlip + 90) m_SideReady = false; // the side passes stopped
        if (!m_FacesOn && m_FlipCount > m_SkyDoneFlip + 20) EndSkyCycle(); // no side passes: Main's sky alone, every 20 flips
        if (m_SkyReady && m_FlipCount > m_SkyDoneFlip + 90) m_SkyReady = false;
        stage( 0 );
        m_NativeCapture.boundary(m_Device.Get(),m_Context.Get(),m_Frame.Get(),m_FlipCount);
        stage( 1 );
        // Only after the ORIGINAL desktop Flush. No extra desktop Flush/Draw.
        m_HudCorner=0;
        const int flipMark = BusyMark();
        m_LiveNative.flip(m_Device.Get(),m_Context.Get(),m_Frame.Get(),m_FlipCount,
            m_BatchVertices.empty() && m_BatchIndices.empty());
        BusyDone( flipMark, 4 );
        for (std::uint64_t flash; (flash = m_LiveNative.takeFlash()) != 0;) LogFlash( flash );
        stage( 2 );

        if (m_Locked)
            UnlockWindow( nullptr );

        if (!m_SwapChain || !m_ResolvedView)
            return;

        if (::IsIconic(m_Window))
        {
            if (!HeadsetPaced() && !m_DesktopView) ::Sleep(16);
            return;
        }

        // Recheck after the legacy host's post-init positioning and Alt+Tab.
        // FitWindow(false) repairs the HWND without claiming the swapchain has
        // already resized; its dimensions are updated only after ResizeBuffers.
        if (m_ConfigWindowMode != WINDOW_WINDOWED && !m_Inactive && !::IsIconic( m_Window ))
        {
            EnterFullscreen();
        }

        const int presentMark = BusyMark();
        ResolveFrame();
        m_Context->CopyResource( m_Front.Get(), m_Resolved.Get() );
        stage( 3 );

        // Follow the window when something else resized it, the next frame renders at the new size.
        RECT client = {};
        ::GetClientRect( m_Window, &client );

        const int client_width = client.right - client.left;
        const int client_height = client.bottom - client.top;

        if (client_width > 0 && client_height > 0 && (client_width != m_BackBufferWidth || client_height != m_BackBufferHeight))
        {
            m_BackBufferWidth = client_width;
            m_BackBufferHeight = client_height;

            if (CreateSwapChain())
            {
                const int render_width = m_RenderWidth;
                const int render_height = m_RenderHeight;

                ComputeRenderSize();

                if (render_width != m_RenderWidth || render_height != m_RenderHeight)
                {
                    const D3D11_RECT clip = m_Clip;
                    const ComPtr<ID3D11ShaderResourceView> previous = m_FrontView;
                    if (!CreateFrame( m_Width, m_Height ))
                        return;
                    // Keep the last rendered color authoritative through an
                    // automatic-resolution resize, including game readbacks.
                    const float destination[4] = {0,0,static_cast<float>(m_RenderWidth),static_cast<float>(m_RenderHeight)};
                    const float source[4] = {0,0,1,1};
                    Blit(previous.Get(),m_FrontTarget.Get(),m_RenderWidth,m_RenderHeight,destination,source,1.0f,m_PointSampler.Get());
                    Blit(previous.Get(),m_FrameView.Get(),m_RenderWidth,m_RenderHeight,destination,source,1.0f,m_PointSampler.Get());
                    m_Clip = clip;
                }
            }
        }
        PresentFront();
        BusyDone( presentMark, 5 );
        stage( 4 );
        if (m_TlCameraTable == 1)
        {
            m_TlCameraTable = 2;
            Log( "TL camera table (one frame): main pinhole %d %.3f %.3f %.3f %.3f", m_FramePinholeValid ? 1 : 0, m_FramePinhole[0], m_FramePinhole[1], m_FramePinhole[2], m_FramePinhole[3] );
            for (const auto & r : m_TlCameraRows)
                Log( "  eagl %08X batches %llu indices %llu p0 %g p5 %g p8 %g p9 %g p10 %g p11 %g p14 %g p15 %g vp %g %g %g %g", r.eagl, r.batches, r.indices,
                    r.projection[0], r.projection[5], r.projection[8], r.projection[9], r.projection[10], r.projection[11], r.projection[14], r.projection[15],
                    r.viewport[0], r.viewport[1], r.viewport[2], r.viewport[3] );
        }
        else if (m_TlCameraTable == 0 && m_TlDrawn > 20000) { m_TlCameraTable = 1; m_TlCameraRows.clear(); }
        if (m_ConfigTlEyes && m_FlipCount % 600 == 0)
        {
            unsigned gpuFrames = 0;
            const double gpuMs = m_LiveNative.gpuFrameMs( gpuFrames );
            unsigned waitFrames = 0; double inputMs = 0, endMs = 0;
            const double waitMs = m_LiveNative.xrWaitMs( waitFrames, &inputMs, &endMs );
            if (waitFrames) Log( "XR wait %.2f ms per frame over %u frames (the unused part of the frame); controller sync %.2f ms, xrEndFrame %.2f ms", waitMs, waitFrames, inputMs, endMs );
            double fs[11];
            m_LiveNative.xrFrameStats( fs );
            if (fs[0] > 0) Log( "frame time (xrWaitFrame return to the next): p50 %.1f p90 %.1f p99 %.1f max %.1f ms; %.0f of %.0f frames (%.1f%%) over the %.2f ms period; "
                "the thread ran %.2f and waited %.2f ms per frame (late frames: ran %.2f, waited %.2f)",
                fs[3], fs[4], fs[5], fs[6], fs[1], fs[0], 100.0 * fs[1] / fs[0], fs[2], fs[7], fs[8], fs[9], fs[10] );
            if (m_PresentsShown) Log( "desktop picture: shown %llu, held back %llu, hidden behind a window or inactive %llu; longest present %.1f ms%s", (unsigned long long)m_PresentsShown, (unsigned long long)m_PresentsHeld, (unsigned long long)m_PresentsOccluded, m_PresentBlockMs, HeadsetPaced() ? " (headset paces)" : "" );
            m_PresentsShown = m_PresentsHeld = m_PresentsOccluded = 0; m_PresentBlockMs = 0;
            if (m_FlipsCoreSampled) Log( "game thread on efficiency cores in %.1f%% of %llu frames", 100.0 * double( m_FlipsSlowCore ) / double( m_FlipsCoreSampled ), (unsigned long long)m_FlipsCoreSampled );
            m_FlipsSlowCore = m_FlipsCoreSampled = 0;
            Log( "GPU eye frame %.2f ms over %u frames; eye draws busy %.2f ms per frame (%u sampled frames, %.0f batches)", gpuMs, gpuFrames,
                m_BusyFrames ? m_BusySum / m_BusyFrames : 0.0, m_BusyFrames, m_BusyFrames ? double( m_BusyBatches ) / m_BusyFrames : 0.0 );
            if (m_BusyFrames)
            {
                const double f = 1.0 / m_BusyFrames;
                Log( "GPU ms per frame (sampled): eye draws %.2f cube capture %.2f mirror %.2f cube persist/mips %.2f VR flip %.2f desktop present %.2f all batches %.2f | frame span %.2f",
                    m_BusyTagSum[0] * f, m_BusyTagSum[1] * f, m_BusyTagSum[2] * f, m_BusyTagSum[3] * f, m_BusyTagSum[4] * f, m_BusyTagSum[5] * f, m_BusyTagSum[6] * f, m_BusyTagSum[7] * f );
            }
            std::fill( std::begin( m_BusyTagSum ), std::end( m_BusyTagSum ), 0.0 );
            m_BusySum = 0; m_BusyFrames = 0; m_BusyBatches = 0;
            if (m_ConfigDynReflect) Log( "Dynamic reflections: %llu cube frames, %llu capture draws, %llu env batches drawn with the cube, %llu env map textures, %llu side pass batches%s; smoothing: %llu env vertices, %llu at shared corners, %llu moved, %llu batches on kept groups (%zu shapes)",
                (unsigned long long)m_EnvFrames, (unsigned long long)m_EnvDraws, (unsigned long long)m_EnvUsed, (unsigned long long)m_EnvMaps, (unsigned long long)m_EnvSideBatches, m_CubeGs ? "" : " (no geometry shader)",
                (unsigned long long)m_EnvSmoothVerts, (unsigned long long)m_EnvSmoothShared, (unsigned long long)m_EnvSmoothMoved, (unsigned long long)m_SmoothCacheHits, m_SmoothCache.size() );
            if (m_FlatReflect) Log( "Flat reflections: %llu Main batches captured, %llu env batches shaded from the cube", (unsigned long long)m_FlatCaptures, (unsigned long long)m_FlatEnvDraws );
            if (m_ConfigDynReflect) Log( "Sky dome batches: main %llu mirror %llu left %llu right %llu up %llu rear %llu", (unsigned long long)m_DomeBatches[0], (unsigned long long)m_DomeBatches[1], (unsigned long long)m_DomeBatches[2], (unsigned long long)m_DomeBatches[3], (unsigned long long)m_DomeBatches[4], (unsigned long long)m_DomeBatches[5] );
            if (m_ConfigFaces) Log( "Reflection faces: %llu passes, batches +X %llu -X %llu +Y %llu -Y %llu +Z %llu -Z %llu, read %02x%s", (unsigned long long)m_FacePasses,
                (unsigned long long)m_FaceBatches[0], (unsigned long long)m_FaceBatches[1], (unsigned long long)m_FaceBatches[2], (unsigned long long)m_FaceBatches[3], (unsigned long long)m_FaceBatches[4], (unsigned long long)m_FaceBatches[5], m_FacesRead, m_FacesOn ? "" : " (not running)" );
            Log( "decals per flip %s; deferred constant blocks %zu + %zu bytes reserved, %llu draws without eyes; %llu eye batches with a decal's states, %llu of them first passes of two-pass scenery (not pulled)", m_DecalHistory, m_DrawBlocks.capacity(), m_EyeBlocks.capacity(), (unsigned long long)m_TlNoEye, (unsigned long long)m_DecalPulled, (unsigned long long)m_DecalTwins );
            Log( "frame reads by the game: %llu rects (%llu without waiting, %llu waited), %llu locks, on %llu flips; longest %.1f ms; sun block in the frame on %llu flips, %llu batches, last at %d,%d, %.3f ms a flip", (unsigned long long)m_FrameReads, (unsigned long long)m_AsyncServed,
                (unsigned long long)(m_FrameReads - m_AsyncServed), (unsigned long long)m_FrameLocks, (unsigned long long)m_FrameReadFlips, m_FrameReadMax,
                (unsigned long long)m_SunBlockFrames, (unsigned long long)m_SunBlockDraws, m_SunBlock[0] + 1, m_SunBlock[1] + 1,
                m_SunBlockFrames ? double( m_SunBlockTicks ) * 1000.0 / double( []{ LARGE_INTEGER f; ::QueryPerformanceFrequency( &f ); return f.QuadPart; }() ) / double( m_SunBlockFrames ) : 0.0 );
            {
                std::uint32_t sizes[4] = {};
                m_LiveNative.xrEyeSizes( sizes );
                if (sizes[0]) Log( "XR eye size: runtime recommended %ux%u, rendered %ux%u; flips with the last eyes held (no Main) %llu, XR session restarts %llu, red frames caught %llu", sizes[0], sizes[1], sizes[2], sizes[3], (unsigned long long)m_LiveNative.eyesHeld(), (unsigned long long)m_LiveNative.xrRestarts(), (unsigned long long)m_LiveNative.redFrames() );
                float v[11] = {};
                if (sizes[0] && m_LiveNative.xrView( v )) Log( "XR head: orientation %.3f %.3f %.3f %.3f, position %.3f %.3f %.3f m; left eye sees %.1f to %.1f deg across, %.1f up to %.1f down", v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10] );
            }
            Log( "stereo mirror: %llu mirror passes, %llu batches drawn into the glass textures, %llu batches refused (mirror camera not looking back); side mirrors %llu passes, %llu batches",
                (unsigned long long)m_MirrorFrames, (unsigned long long)m_MirrorBatches, (unsigned long long)m_MirrorLockRefused, (unsigned long long)m_SideMirrorPasses, (unsigned long long)m_SideMirrorBatches );
            if (m_ConfigProfile)
            {
                LARGE_INTEGER f; ::QueryPerformanceFrequency( &f );
                const double k = 1000.0 / double( f.QuadPart ) / double( std::max<std::uint64_t>( 1, m_FlipCount - m_ProfFlips ) );
                Log( "driver CPU ms per frame: flush %.3f eyes %.3f mirror %.3f dash %.3f needles %.3f hud %.3f pipeline %.3f upload %.3f capture %.3f desktop draw %.3f", m_Prof[0] * k, m_Prof[1] * k, m_Prof[2] * k, m_Prof[3] * k, m_Prof[4] * k, m_Prof[5] * k, m_Prof[6] * k, m_Prof[7] * k, m_Prof[8] * k, m_Prof[9] * k );
                std::fill( std::begin( m_Prof ), std::end( m_Prof ), 0 ); m_ProfFlips = m_FlipCount;
            }
            Log( "car mirror glass frames %llu (batch rejects: partial %llu fit %llu size %llu shape %llu place %llu) hud per flip %s", (unsigned long long)m_GlassFrames,
                (unsigned long long)m_GlassRejects[0], (unsigned long long)m_GlassRejects[1], (unsigned long long)m_GlassRejects[2], (unsigned long long)m_GlassRejects[3],
                (unsigned long long)m_GlassRejects[4], m_HudHistory ),
            Log( "car mirror static glass: %llu frames; check vs matched: %llu frames, mean %.1f mm, max %.1f mm, %llu over 10 mm", (unsigned long long)m_GlassHoldFrames,
                (unsigned long long)m_GlassChecks, m_GlassChecks ? m_GlassCheckSum / double( m_GlassChecks ) * 1000 : 0.0, m_GlassCheckMax * 1000, (unsigned long long)m_GlassCheckFar ),
            Log( "dash gauges frames %llu (%llu placed from the car table; model rejects: partial %llu fit %llu size %llu shape %llu mirrored %llu place %llu pair %llu) HUD seen %llu/%llu missed %llu/%llu drawn %llu/%llu needles hidden %llu, driver hand/arm triangles hidden %llu",
                (unsigned long long)m_DashFrames, (unsigned long long)m_DashStaticFrames, m_DashRejects[1], m_DashRejects[2], m_DashRejects[3], m_DashRejects[4], m_DashRejects[5], m_DashRejects[6], m_DashRejects[7],
                (unsigned long long)m_DashHudFrames[0], (unsigned long long)m_DashHudFrames[1], (unsigned long long)m_DashHudMisses[0], (unsigned long long)m_DashHudMisses[1],
                (unsigned long long)m_LiveNative.dashFrames( 0 ), (unsigned long long)m_LiveNative.dashFrames( 1 ), (unsigned long long)m_DashNeedlesHidden, (unsigned long long)m_HandsHidden ),
            m_ConfigDashCheck ? Log( "dash check (VrDashCheck): %llu dials searched vs static, largest corner distance mean %.1f mm, max %.1f mm, %llu over 10 mm",
                (unsigned long long)m_DashChecks, m_DashChecks ? m_DashCheckSum / double( m_DashChecks ) * 1000 : 0.0, m_DashCheckMax * 1000, (unsigned long long)m_DashCheckFar ) : void(),
            Log( "TL background at infinity: batches %llu; textured eye batches %llu: one level %llu, mip none %llu, min point %llu", (unsigned long long)m_TlBackground,
                (unsigned long long)m_TlTexStats[0], (unsigned long long)m_TlTexStats[1], (unsigned long long)m_TlTexStats[2], (unsigned long long)m_TlTexStats[3] ),
            Log( "TL eyes: batches %llu hud-layer %llu (frame-pinhole %llu) ortho %llu inset %llu hud %llu no-camera %llu [no-context %llu no-eagl %llu] no-eye %llu",
                m_TlDrawn, m_TlHudBatches, m_TlFrameFallback, m_TlOrtho, m_TlInset, m_TlHud, m_TlNoCamera, m_TlNoContext, m_TlNoEagl, m_TlNoEye );
        }
    }


    void Driver::TrackMirrorGlass()
    {
        ProfScope prof( m_Prof[2], m_ConfigProfile );
        // Glass vertices are found by their texture coordinates (table keys, sorted by u), unprojected with
        // the main pinhole (x = (px-cx)/fx*z, y = (cy-py)/fy*z, z = 1/rhw) and a plane o + s*a + t*b is fitted
        // through them by their place (s, t) in the glass rectangle, so polygon glasses (930, 996) and
        // partly clipped ones work like the 356 quad. A model needs 4 and 60% of its vertices in one batch
        // and a fit of the right size, shape and place (mirror_glass::Corners): the same coordinates on a
        // different face, part or car do not pass. A coordinate on two places of the batch (mirror back,
        // another body style) keeps up to 3 candidates; the one nearest the first fit wins.
        if (m_GlassMatched || m_GlassKeys.empty()) return; // already matched this frame
        constexpr float tolerance = 0.0008f;
        std::fill( m_GlassCand.begin(), m_GlassCand.end(), GlassCandidates{} );
        bool any = false;
        // On the screen border sit only vertices the game clamped there (their own texture coordinate, but not
        // their place: 914 glass corners at the top left while the glass is at the right edge); clipped ones
        // have interpolated coordinates and match no key anyway.
        const auto onScreen = [&]( const TlVertex & v ) { return v.m_Rhw > 0.2f && v.m_X > 0.5f && v.m_Y > 0.5f && v.m_X < float( m_Width ) - 0.5f && v.m_Y < float( m_Height ) - 0.5f; };
        for (const auto & vert : m_BatchVertices)
        {
            if (!onScreen( vert )) continue;
            auto it = std::lower_bound( m_GlassOrder.begin(), m_GlassOrder.end(), vert.m_U0 - tolerance, [&]( unsigned k, float u ) { return m_GlassKeys[k].u < u; } );
            for (; it != m_GlassOrder.end() && m_GlassKeys[*it].u <= vert.m_U0 + tolerance; ++it)
            {
                if (!(std::abs( m_GlassKeys[*it].v - vert.m_V0 ) < tolerance)) continue;
                auto & c = m_GlassCand[*it];
                bool same = false;
                for (unsigned k = 0; k < c.n; ++k) same |= c.v[k]->m_X == vert.m_X && c.v[k]->m_Y == vert.m_Y;
                if (!same && c.n < 3) c.v[c.n++] = &vert, any = true;
            }
        }
        if (!any) return;
        const auto unproject = [&]( const TlVertex & v, double p[3] ) { const double z = 1.0 / v.m_Rhw; p[0] = (v.m_X - m_FramePinhole[2]) / m_FramePinhole[0] * z; p[1] = (m_FramePinhole[3] - v.m_Y) / m_FramePinhole[1] * z; p[2] = z; };
        mirror_glass::Point points[32];
        unsigned pointKey[32];
        const unsigned models = unsigned( m_GlassModels.size() );
        for (unsigned pass = 0; pass < 2 * models; ++pass) // glasses with one coordinate last: it may be a common texel
        {
            const unsigned m = pass % models;
            const auto & model = m_GlassModels[m];
            if ((model.count == 1) != (pass >= models)) continue;
            unsigned n = 0;
            bool several = false;
            if (model.count == 1) // one coordinate on the whole glass: every vertex using it, boxed
            {
                const auto & key = m_GlassKeys[model.first];
                if (!m_GlassCand[model.first].n) continue;
                for (const auto & vert : m_BatchVertices)
                {
                    if (n == 32 || !onScreen( vert ) || !(std::abs( vert.m_U0 - key.u ) < tolerance && std::abs( vert.m_V0 - key.v ) < tolerance)) continue;
                    unproject( vert, points[n].p );
                    bool same = false;
                    for (unsigned i = 0; i < n; ++i) same |= points[i].p[0] == points[n].p[0] && points[i].p[1] == points[n].p[1] && points[i].p[2] == points[n].p[2];
                    if (!same) ++n;
                }
                mirror_glass::Plane plane;
                const mirror_glass::Reject reject = mirror_glass::Box( points, n, plane, model.width, model.height ) ? mirror_glass::Corners( model, points, n, plane, m_GlassMatch ) : mirror_glass::RejectFit;
                if (reject != mirror_glass::Accepted) { ++m_GlassRejects[reject]; continue; }
                if (m != m_GlassModel)
                {
                    Log( "car mirror glass: %s, %u vertices boxed, %.3f x %.3f (table %.3f x %.3f)", model.cars, n,
                        std::sqrt( plane.a[0] * plane.a[0] + plane.a[1] * plane.a[1] + plane.a[2] * plane.a[2] ), std::sqrt( plane.b[0] * plane.b[0] + plane.b[1] * plane.b[1] + plane.b[2] * plane.b[2] ), model.width, model.height );
                    m_GlassModel = m;
                }
                CheckGlass( m );
                m_GlassMatched = true;
                ++m_GlassFrames;
                return;
            }
            for (unsigned k = model.first; k < model.first + model.count && n < 32; ++k)
                if (m_GlassCand[k].n) { unproject( *m_GlassCand[k].v[0], points[n].p ); points[n].s = m_GlassKeys[k].s; points[n].t = m_GlassKeys[k].t; pointKey[n++] = k; several |= m_GlassCand[k].n > 1; }
            if (n < 3) continue;
            if (n < 4 || n * 5 < model.count * 3) { ++m_GlassRejects[0]; continue; }
            // A coordinate used on several faces (another part of the cabin, another body style): the glass's own
            // vertices lie together, so each candidate of the first such coordinate seeds a set of the candidates
            // nearest to it, fitted and refined; the first set that passes is the glass.
            unsigned seedKey = 0, seeds = 1;
            for (unsigned i = 0; i < n; ++i) if (m_GlassCand[pointKey[i]].n > 1) { seedKey = i; seeds = m_GlassCand[pointKey[i]].n; break; }
            mirror_glass::Plane plane;
            mirror_glass::Reject reject = mirror_glass::RejectFit;
            for (unsigned seed = 0; seed < seeds && reject != mirror_glass::Accepted; ++seed)
            {
                if (several)
                {
                    double at[3];
                    unproject( *m_GlassCand[pointKey[seedKey]].v[seed], at );
                    for (unsigned i = 0; i < n; ++i)
                    {
                        const auto & c = m_GlassCand[pointKey[i]];
                        double best = 1e30;
                        for (unsigned j = 0; j < c.n; ++j)
                        {
                            double q[3];
                            unproject( *c.v[j], q );
                            const double d = (q[0] - at[0]) * (q[0] - at[0]) + (q[1] - at[1]) * (q[1] - at[1]) + (q[2] - at[2]) * (q[2] - at[2]);
                            if (d < best) { best = d; std::memcpy( points[i].p, q, sizeof( q ) ); }
                        }
                    }
                }
                if (!mirror_glass::Solve( points, n, plane )) { reject = mirror_glass::RejectFit; continue; }
                if (several)
                {
                    for (unsigned i = 0; i < n; ++i)
                    {
                        const auto & c = m_GlassCand[pointKey[i]];
                        double want[3], best = 1e30;
                        mirror_glass::At( plane, points[i].s, points[i].t, want );
                        for (unsigned j = 0; j < c.n; ++j)
                        {
                            double q[3];
                            unproject( *c.v[j], q );
                            const double d = (q[0] - want[0]) * (q[0] - want[0]) + (q[1] - want[1]) * (q[1] - want[1]) + (q[2] - want[2]) * (q[2] - want[2]);
                            if (d < best) { best = d; std::memcpy( points[i].p, q, sizeof( q ) ); }
                        }
                    }
                    if (!mirror_glass::Solve( points, n, plane )) { reject = mirror_glass::RejectFit; continue; }
                }
                reject = mirror_glass::Corners( model, points, n, plane, m_GlassMatch );
            }
            if (reject != mirror_glass::Accepted)
            {
                ++m_GlassRejects[reject];
                if (m_GlassRejectLogged[std::min<unsigned>( m, 63 )]++ < 3) // the first few per glass: why the model did not fit
                {
                    const double * a = plane.a, * b = plane.b; double c[3]; mirror_glass::At( plane, 0.5, 0.5, c );
                    Log( "car mirror glass rejected (%s): %s, %u of %u vertices, %.3f x %.3f (table %.3f x %.3f) center %.3f %.3f %.3f",
                        reject == mirror_glass::RejectSize ? "size" : reject == mirror_glass::RejectShape ? "shape" : reject == mirror_glass::RejectPlace ? "place" : "fit", model.cars, n, model.count,
                        std::sqrt( a[0] * a[0] + a[1] * a[1] + a[2] * a[2] ), std::sqrt( b[0] * b[0] + b[1] * b[1] + b[2] * b[2] ), model.width, model.height, c[0], c[1], c[2] );
                }
                continue;
            }
            if (m != m_GlassModel)
            {
                const double * a = plane.a, * b = plane.b;
                double c[3];
                mirror_glass::At( plane, 0.5, 0.5, c );
                Log( "car mirror glass: %s, %u of %u vertices, %.3f x %.3f (table %.3f x %.3f) center %.3f %.3f %.3f, texture %dx%d", model.cars, n, model.count,
                    std::sqrt( a[0] * a[0] + a[1] * a[1] + a[2] * a[2] ), std::sqrt( b[0] * b[0] + b[1] * b[1] + b[2] * b[2] ), model.width, model.height, c[0], c[1], c[2],
                    m_Bound[0] ? m_Bound[0]->m_Width : 0, m_Bound[0] ? m_Bound[0]->m_Height : 0 );
                m_GlassModel = m;
            }
            CheckGlass( m );
            m_GlassMatched = true;
            ++m_GlassFrames;
            return;
        }
    }

    void Driver::TrackDashGauges()
    {
        ProfScope prof( m_Prof[3], m_ConfigProfile );
        // Dial face vertices are found by their texture coordinates (dash_gauges::kKeys, sorted by u),
        // unprojected with the main pinhole like the mirror glass, and every car model whose dials have
        // candidates in this batch is fitted (dash_gauges::FindBest: size, shape, unmirrored, in front,
        // dial distance); the best accepted model gives each gauge's square on its dial.
        if (m_DashFound) return; // already sent this frame
        constexpr float tolerance = 0.0008f;
        // Only the keys the last batch filled are cleared: clearing the whole table for every batch of the frame
        // (until the dials are found) was most of this function's time.
        for (const unsigned k : m_DashTouched) m_DashCand[k].n = 0;
        m_DashTouched.clear();
        bool any = false;
        for (const auto & vert : m_BatchVertices)
        {
            if (!(vert.m_Rhw > 0.2f) || vert.m_X < -1 || vert.m_Y < -1 || vert.m_X > float( m_Width ) + 1 || vert.m_Y > float( m_Height ) + 1) continue;
            auto it = std::lower_bound( m_DashOrder.begin(), m_DashOrder.end(), vert.m_U0 - tolerance, []( unsigned k, float u ) { return dash_gauges::kKeys[k].u < u; } );
            for (; it != m_DashOrder.end() && dash_gauges::kKeys[*it].u <= vert.m_U0 + tolerance; ++it)
            {
                if (!(std::abs( dash_gauges::kKeys[*it].v - vert.m_V0 ) < tolerance)) continue;
                auto & c = m_DashCand[*it];
                const double z = 1.0 / vert.m_Rhw;
                const double p[3] = {(vert.m_X - m_FramePinhole[2]) / m_FramePinhole[0] * z, (m_FramePinhole[3] - vert.m_Y) / m_FramePinhole[1] * z, z};
                bool same = false;
                for (unsigned k = 0; k < c.n; ++k) same |= c.p[k][0] == p[0] && c.p[k][1] == p[1] && c.p[k][2] == p[2];
                if (!same && c.n < dash_gauges::MaxCand) { if (!c.n) m_DashTouched.push_back( *it ); std::memcpy( c.p[c.n++], p, sizeof( p ) ); any = true; }
            }
        }
        if (!any) return;
        dash_gauges::Placement place[dash_gauges::GaugeCount];
        bool found[dash_gauges::GaugeCount];
        const int m = dash_gauges::FindBest( dash_gauges::kModels, unsigned( std::size( dash_gauges::kModels ) ), dash_gauges::kDials, dash_gauges::kKeys, m_DashCand.data(), place, found, m_DashRejects, m_DashModel );
        if (m < 0) return;
        const auto & model = dash_gauges::kModels[m];
        if (m != m_DashModel)
        {
            for (unsigned d = 0; d < model.dials; ++d)
            {
                const auto & dial = dash_gauges::kDials[model.firstDial + d];
                const auto & q = place[dial.gauge];
                const float * c = q.corners;
                const auto len = []( const float * a, const float * b ) { return std::sqrt( (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]) ); };
                Log( "dash gauges: %s %s, %.3f x %.3f (table %.3f x %.3f) centre %.3f %.3f %.3f, texture %dx%d", model.cars, dial.gauge ? "tachometer" : "speedometer",
                    len( c, c + 3 ), len( c, c + 6 ), dial.width, dial.height, q.centre[0], q.centre[1], q.centre[2], m_Bound[0] ? m_Bound[0]->m_Width : 0, m_Bound[0] ? m_Bound[0]->m_Height : 0 );
            }
            m_DashModel = m;
        }
        for (unsigned d = 0; d < model.dials; ++d)
        {
            const auto & dial = dash_gauges::kDials[model.firstDial + d];
            if (!found[dial.gauge]) continue;
            if (m_ConfigDashCheck && m_DashStaticValid[dial.gauge])
            {
                double worst = 0;
                for (int k = 0; k < 4; ++k)
                {
                    double d2 = 0;
                    for (int j = 0; j < 3; ++j) { const double e = double( place[dial.gauge].corners[k * 3 + j] ) - m_DashStatic[dial.gauge][k * 3 + j]; d2 += e * e; }
                    worst = std::max( worst, std::sqrt( d2 ) );
                }
                ++m_DashChecks; m_DashCheckSum += worst; m_DashCheckMax = std::max( m_DashCheckMax, worst ); if (worst > 0.01) ++m_DashCheckFar;
                if (worst > 0.01 && m_DashCheckFar <= 3) Log( "dash check: gauge %u searched TL %.3f %.3f %.3f BR %.3f %.3f %.3f, static TL %.3f %.3f %.3f BR %.3f %.3f %.3f", dial.gauge,
                    place[dial.gauge].corners[0], place[dial.gauge].corners[1], place[dial.gauge].corners[2], place[dial.gauge].corners[9], place[dial.gauge].corners[10], place[dial.gauge].corners[11],
                    m_DashStatic[dial.gauge][0], m_DashStatic[dial.gauge][1], m_DashStatic[dial.gauge][2], m_DashStatic[dial.gauge][9], m_DashStatic[dial.gauge][10], m_DashStatic[dial.gauge][11] );
            }
            SetDashDial( dial.gauge, place[dial.gauge].corners, place[dial.gauge].clip, place[dial.gauge].centre );
        }
        m_DashFound = true;
        ++m_DashFrames;
    }

    void Driver::SetDashDial( unsigned gauge, const float corners[12], const float clip[4], const double centre[3] )
    {
        m_LiveNative.setDashDial( gauge, corners, clip, true );
        m_DashDial[gauge] = true;
        for (int j = 0; j < 3; ++j) m_DashNeedleCentre[gauge][j] = centre[j];
        double d2 = 0;
        for (int j = 0; j < 3; ++j) { const double e = double( corners[9 + j] ) - corners[j]; d2 += e * e; }
        m_DashNeedleRadius[gauge] = 0.5 * std::sqrt( d2 );
        m_DashNeedleFlip[gauge] = m_FlipCount;
    }

    std::uint32_t Driver::NativeSetDashDials( const float * data, std::uint32_t count )
    {
        // The dials of this frame, before it is drawn: placed by the observer from the static per-car table
        // (dash_points_table.hpp), so TrackDashGauges does not search the batches for them. Per dial 20 floats:
        // gauge, corners 12 (TL, TR, BL, BR of the HUD gauge image), clip 4, needle pivot 3.
        if (!m_ConfigDashGauges || !data || !count || count > dash_gauges::GaugeCount) return nfs5_live::Ok;
        if (m_ConfigDashCheck)
        {
            for (std::uint32_t i = 0; i < count; ++i) { const unsigned g = unsigned( data[20 * i] ); if (g < dash_gauges::GaugeCount) { std::memcpy( m_DashStatic[g], data + 20 * i + 1, 48 ); m_DashStaticValid[g] = true; } }
            ++m_DashStaticFrames;
            return nfs5_live::Ok;
        }
        for (std::uint32_t i = 0; i < count; ++i)
        {
            const float * d = data + 20 * i;
            const unsigned gauge = unsigned( d[0] );
            const double centre[3] = {d[17], d[18], d[19]};
            if (gauge < dash_gauges::GaugeCount) SetDashDial( gauge, d + 1, d + 13, centre );
        }
        m_DashFound = true;
        ++m_DashFrames; ++m_DashStaticFrames;
        return nfs5_live::Ok;
    }

    Driver::HudLayoutRead Driver::ReadHudLayoutMemory()
    {
        HudLayoutRead out;
        hud_layout::Layout & layout = out.layout;
        std::uint32_t table = 0, rows = 0, record = 0, index = 0;
        std::uint8_t sizes[hud_layout::SizeBytes];
        out.ok = fast_read::copy( layout.position, hud_layout::PositionTable, sizeof( layout.position ) ) &&
            fast_read::copy( &layout.screen[0], hud_layout::ScreenWidth, 4 ) && fast_read::copy( &layout.screen[1], hud_layout::ScreenHeight, 4 ) &&
            fast_read::copy( &table, hud_layout::RecordTable, 4 ) && table && fast_read::copy( &index, hud_layout::RecordIndex, 4 ) && index < 64 &&
            fast_read::copy( &rows, table, 4 ) && rows && fast_read::copy( &record, rows + index * 4, 4 ) && record &&
            fast_read::copy( sizes, record + hud_layout::SizeFirst, sizeof( sizes ) );
        if (out.ok) hud_layout::SizesFrom( sizes, layout );
        out.index = index;
        return out;
    }

    void Driver::ReadHudLayout()
    {
        // Once per frame (first HUD batch): positions (HUD screen pixels, 0x60C828..) and sizes (layout record)
        // of the HUD elements; the cockpit panel rectangles go to the consumer, which keeps its fixed ones when
        // the layout cannot be read. Logged when the record, the HUD screen or the pieces change.
        if (m_HudLayoutFlip == m_FlipCount) return;
        m_HudLayoutFlip = m_FlipCount;
        const HudLayoutRead read = m_HudLayoutReadGiven ? m_HudLayoutRead : ReadHudLayoutMemory();
        m_HudLayoutReadGiven = false;
        const hud_layout::Layout & layout = read.layout;
        const std::uint32_t index = read.index;
        bool ok = read.ok;
        float rects[hud_layout::PieceCount][4];
        ok = ok && hud_layout::PanelRects( layout, float( std::max( m_Width, 1 ) ), float( std::max( m_Height, 1 ) ), rects );
        if (ok)
        {
            m_HudLayout = layout;
            m_HudGearSize[0] = float( layout.size[hud_layout::Gear][0] ) * float( std::max( m_Width, 1 ) ) / float( layout.screen[0] );
            m_HudGearSize[1] = float( layout.size[hud_layout::Gear][1] ) * float( std::max( m_Height, 1 ) ) / float( layout.screen[1] );
            for (const unsigned p : {hud_layout::PieceMap, hud_layout::PieceInfo, hud_layout::PieceGauges, hud_layout::PieceGear, hud_layout::PieceDamage})
                if (m_HudMeasuredValid[p]) std::memcpy( rects[p], m_HudMeasured[p], sizeof( rects[p] ) );
        }
        const bool changed = ok != m_HudLayoutValid || (ok && (index != m_HudLayoutIndex || layout.screen[0] != m_HudLayoutScreen[0] || layout.screen[1] != m_HudLayoutScreen[1]));
        m_HudLayoutValid = ok;
        m_LiveNative.setHudLayout( ok ? rects : nullptr, ok );
        if (changed)
        {
            m_HudLayoutIndex = index; m_HudLayoutScreen[0] = layout.screen[0]; m_HudLayoutScreen[1] = layout.screen[1];
            if (!ok) Log( "HUD layout: not readable, cockpit panels use their fixed rectangles" );
            else
            {
                Log( "HUD layout: record %u, HUD screen %dx%d (TL %dx%d); panels map %.0f %.0f %.0f %.0f info %.0f %.0f %.0f %.0f gauges %.0f %.0f %.0f %.0f gear %.0f %.0f %.0f %.0f damage %.0f %.0f %.0f %.0f",
                    index, layout.screen[0], layout.screen[1], m_Width, m_Height, rects[0][0], rects[0][1], rects[0][2], rects[0][3], rects[1][0], rects[1][1], rects[1][2], rects[1][3],
                    rects[2][0], rects[2][1], rects[2][2], rects[2][3], rects[3][0], rects[3][1], rects[3][2], rects[3][3], rects[5][0], rects[5][1], rects[5][2], rects[5][3] );
                static const char * names[] = {"gear", "speed", "time", "text damage", "positions", "graphic damage", "tachometer", "speedometer", "map", "leader", "rearview"};
                for (unsigned e = 0; e < hud_layout::ElementCount; ++e)
                    Log( "  %s at %d %d size %dx%d", names[e], layout.position[e][0], layout.position[e][1], layout.size[e][0], layout.size[e][1] );
            }
        }
    }

    void Driver::MeasureHudPanels()
    {
        const float W = float( std::max( m_Width, 1 ) ), H = float( std::max( m_Height, 1 ) );
        if (m_HudMeasureFlip != m_FlipCount) // the last flip's boxes become the panels' rectangles
        {
            bool changed = false;
            for (unsigned p = 0; p < hud_layout::PieceCount; ++p)
            {
                if (!m_HudMeasureAny[p]) continue;
                for (int k = 0; k < 4; ++k) changed |= std::abs( m_HudMeasured[p][k] - m_HudMeasure[p][k] ) > 3;
                changed |= !m_HudMeasuredValid[p];
                std::memcpy( m_HudMeasured[p], m_HudMeasure[p], sizeof( m_HudMeasure[p] ) ); m_HudMeasuredValid[p] = true; m_HudMeasureAny[p] = false;
            }
            if (changed && m_HudMeasureFlip != ~0u)
                Log( "HUD panels as drawn: map %.0f %.0f %.0f %.0f info %.0f %.0f %.0f %.0f gauges %.0f %.0f %.0f %.0f gear %.0f %.0f %.0f %.0f damage %.0f %.0f %.0f %.0f",
                    m_HudMeasured[0][0], m_HudMeasured[0][1], m_HudMeasured[0][2], m_HudMeasured[0][3], m_HudMeasured[1][0], m_HudMeasured[1][1], m_HudMeasured[1][2], m_HudMeasured[1][3],
                    m_HudMeasured[2][0], m_HudMeasured[2][1], m_HudMeasured[2][2], m_HudMeasured[2][3], m_HudMeasured[3][0], m_HudMeasured[3][1], m_HudMeasured[3][2], m_HudMeasured[3][3],
                    m_HudMeasured[5][0], m_HudMeasured[5][1], m_HudMeasured[5][2], m_HudMeasured[5][3] );
            m_HudMeasureFlip = m_FlipCount;
        }
        if (m_BatchVertices.empty()) return;
        float b[4] = {1e30f, 1e30f, -1e30f, -1e30f};
        for (const auto & v : m_BatchVertices) { b[0] = std::min( b[0], v.m_X ); b[1] = std::min( b[1], v.m_Y ); b[2] = std::max( b[2], v.m_X ); b[3] = std::max( b[3], v.m_Y ); }
        b[0] = std::max( { b[0], float( m_Clip.left ), 0.f } ); b[1] = std::max( { b[1], float( m_Clip.top ), 0.f } );
        b[2] = std::min( { b[2], float( m_Clip.right ), W } ); b[3] = std::min( { b[3], float( m_Clip.bottom ), H } );
        if (!(b[2] > b[0]) || !(b[3] > b[1]) || b[2] - b[0] > W * 0.3f || b[3] - b[1] > H * 0.35f) return; // fades, the pause menu, the mirror frame, nothing
        const bool left = b[2] <= W * 0.35f, right = b[0] >= W * 0.65f, top = b[3] <= H * 0.45f, bottom = b[1] >= H * 0.55f;
        unsigned p;
        if (top && left) p = hud_layout::PieceDamage;
        else if (top && right) p = hud_layout::PieceInfo;
        else if (bottom && left) p = hud_layout::PieceMap;
        else if (bottom && right)
            p = m_HudGearSize[0] > 0 && b[0] >= W - m_HudGearSize[0] * 1.3f && b[1] >= H - m_HudGearSize[1] - 4 ? hud_layout::PieceGear : hud_layout::PieceGauges;
        else return; // the centre messages, the rear-view mirror
        float * m = m_HudMeasure[p];
        if (!m_HudMeasureAny[p]) { std::memcpy( m, b, sizeof( b ) ); m_HudMeasureAny[p] = true; return; }
        m[0] = std::min( m[0], b[0] ); m[1] = std::min( m[1], b[1] ); m[2] = std::max( m[2], b[2] ); m[3] = std::max( m[3], b[3] );
    }

    void Driver::TrackDashHud()
    {
        // Once per frame: the HUD gauge rectangles from the game's HUD layout (dash_gauges::HudLayout);
        // then every HUD batch: a small batch whose screen bounds are a gauge rectangle is that gauge's
        // image (or its backdrop) drawn this frame.
        if (m_DashHudFlip != m_FlipCount)
        {
            m_DashHudFlip = m_FlipCount;
            m_DashHudQuadCount = 0;
            // From the frame's HUD layout (ReadHudLayout).
            dash_gauges::HudLayout layout{};
            const bool ok = m_HudLayoutValid;
            const unsigned element[dash_gauges::GaugeCount] = {hud_layout::Speedometer, hud_layout::Tachometer};
            for (unsigned g = 0; g < dash_gauges::GaugeCount; ++g)
                for (unsigned k = 0; k < 2; ++k) { layout.position[g][k] = m_HudLayout.position[element[g]][k]; layout.size[g][k] = m_HudLayout.size[element[g]][k]; layout.screen[k] = m_HudLayout.screen[k]; }
            for (unsigned g = 0; g < dash_gauges::GaugeCount; ++g)
                m_DashHudExpected[g] = ok && dash_gauges::HudRect( layout, g, float( m_Width ), float( m_Height ), m_DashHudRect[g] );
        }
        if (m_BatchVertices.empty() || m_BatchVertices.size() > 8 || !m_Bound[0]) return;
        float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
        for (const auto & v : m_BatchVertices) { lo[0] = std::min( lo[0], v.m_X ); lo[1] = std::min( lo[1], v.m_Y ); hi[0] = std::max( hi[0], v.m_X ); hi[1] = std::max( hi[1], v.m_Y ); }
        const float box[4] = {lo[0], lo[1], hi[0] - lo[0], hi[1] - lo[1]};
        if (box[2] >= 32 && box[3] >= 32 && m_DashHudQuadCount < 8) std::memcpy( m_DashHudQuads[m_DashHudQuadCount++], box, sizeof( box ) );
        for (unsigned g = 0; g < dash_gauges::GaugeCount; ++g)
        {
            if (!m_DashHudExpected[g] || m_DashHudSeen[g] || !dash_gauges::SameRect( box, m_DashHudRect[g], 2.5f )) continue;
            m_LiveNative.setDashHud( g, m_DashHudRect[g], true, float( m_Width ), float( m_Height ) );
            m_DashHudSeen[g] = true;
            ++m_DashHudFrames[g];
        }
    }

    UINT Driver::HideDashNeedles( UINT count )
    {
        ProfScope prof( m_Prof[4], m_ConfigProfile );
        // Triangles of this batch that are a car's own needle (dash_gauges::NeedleTexture/NeedlePlaced: texture
        // coordinates, edge lengths, short edge at the dial centre) of a dial the consumer drew the HUD gauge on
        // last flip, placed this or last frame, are left out of the eye draws; the desktop draw is untouched.
        bool active[dash_gauges::GaugeCount], any = false;
        for (unsigned g = 0; g < dash_gauges::GaugeCount; ++g)
        {
            active[g] = m_DashNeedleFlip[g] != ~0u && m_FlipCount - m_DashNeedleFlip[g] <= 1 && m_LiveNative.dashOnDial( g );
            any |= active[g] && m_ConfigDashGauges;
        }
        // The driver's hands and arms (VrHideHands): a batch with a vertex within a metre may hold them. A needle has
        // all three vertices within 5 m (rhw 0.2): a batch without one (nearly all of the scene) has no needle.
        float nearest = 0.0f;
        for (const auto & v : m_BatchVertices) nearest = std::max( nearest, v.m_Rhw );
        any &= nearest > 0.2f;
        const bool hands = m_ConfigHideHands && nearest > 1.0f;
        // A needle triangle lies within its dial's half diagonal of the pivot: on screen, within that circle (a
        // margin for the depth of its tip). Triangles whose first vertex is outside every active dial's are skipped.
        float circle[dash_gauges::GaugeCount][3]; bool bounded[dash_gauges::GaugeCount] = {};
        for (unsigned g = 0; g < dash_gauges::GaugeCount; ++g)
        {
            const double * c = m_DashNeedleCentre[g];
            if (!active[g] || !m_FramePinholeValid || !(c[2] > 0.05) || !(m_DashNeedleRadius[g] > 0)) continue;
            const double r = 1.5 * m_FramePinhole[0] * m_DashNeedleRadius[g] / c[2] + 4;
            circle[g][0] = float( m_FramePinhole[2] + m_FramePinhole[0] * c[0] / c[2] ); circle[g][1] = float( m_FramePinhole[3] - m_FramePinhole[1] * c[1] / c[2] );
            circle[g][2] = float( r * r ); bounded[g] = true;
        }
        const auto nearDial = [&]( const TlVertex & v ) {
            for (unsigned g = 0; g < dash_gauges::GaugeCount; ++g)
            {
                if (!active[g]) continue;
                if (!bounded[g]) return true;
                const float dx = v.m_X - circle[g][0], dy = v.m_Y - circle[g][1];
                if (dx * dx + dy * dy < circle[g][2]) return true;
            }
            return false;
        };
        if ((!any && !hands) || count < 3 || count > m_BatchIndices.size()) return count;
        const std::uint64_t handsBefore = m_HandsHidden;
        const void * const texture = static_cast<const void *>( m_Bound[0] );
        const auto noteHandTexture = [&]() {
            HandTexture * slot = &m_HandTextures[0];
            for (auto & h : m_HandTextures) { if (h.texture == texture) { slot = &h; break; } if (h.flip < slot->flip) slot = &h; }
            slot->texture = texture; slot->flip = m_FlipCount;
        };
        int known = -1; // whether this batch's texture is one of the hands', asked at its first cut piece
        const auto handTexture = [&]( UINT indices ) {
            if (known >= 0) return known != 0;
            known = 0;
            for (const auto & h : m_HandTextures) if (texture && h.texture == texture && m_FlipCount - h.flip <= 120) known = 1;
            for (UINT t = 0; !known && t + 2 < indices; t += 3)
            {
                const std::uint16_t * ix = &m_BatchIndices[t];
                if (ix[0] >= m_BatchVertices.size() || ix[1] >= m_BatchVertices.size() || ix[2] >= m_BatchVertices.size()) continue;
                const TlVertex & a = m_BatchVertices[ix[0]], & b = m_BatchVertices[ix[1]], & d = m_BatchVertices[ix[2]];
                const float uv[3][2] = {{a.m_U0, a.m_V0}, {b.m_U0, b.m_V0}, {d.m_U0, d.m_V0}};
                const bool inside[3] = {};
                if (hand_triangles::Candidate( uv, inside ) && hand_triangles::Find( uv ) >= 0) known = 1;
            }
            return known != 0;
        };
        constexpr float tolerance = 0.0008f;
        const std::size_t vertices = m_BatchVertices.size();
        unsigned dropped = 0;
        m_DashIndices.clear(); m_ArmTris.clear(); m_ArmGroups.clear(); m_HandPoints.clear();
        for (UINT t = 0; t + 2 < count; t += 3)
        {
            const std::uint16_t * ix = &m_BatchIndices[t];
            bool needle = false;
            if (any && ix[0] < vertices && ix[1] < vertices && ix[2] < vertices && m_BatchVertices[ix[0]].m_Rhw > 0.2f && m_BatchVertices[ix[1]].m_Rhw > 0.2f && m_BatchVertices[ix[2]].m_Rhw > 0.2f && nearDial( m_BatchVertices[ix[0]] ))
            {
                const TlVertex * v[3] = {&m_BatchVertices[ix[0]], &m_BatchVertices[ix[1]], &m_BatchVertices[ix[2]]};
                const float lo = std::min( {v[0]->m_U0, v[1]->m_U0, v[2]->m_U0} );
                auto it = std::lower_bound( m_DashNeedleOrder.begin(), m_DashNeedleOrder.end(), lo - tolerance, []( unsigned k, float u ) { return dash_gauges::kNeedles[k].u[0] < u; } );
                for (; any && it != m_DashNeedleOrder.end() && dash_gauges::kNeedles[*it].u[0] <= lo + tolerance && !needle; ++it)
                {
                    const auto & n = dash_gauges::kNeedles[*it];
                    const unsigned g = dash_gauges::kDials[n.dial].gauge;
                    if (!active[g]) continue;
                    const float uv[3][2] = {{v[0]->m_U0, v[0]->m_V0}, {v[1]->m_U0, v[1]->m_V0}, {v[2]->m_U0, v[2]->m_V0}};
                    if (!dash_gauges::NeedleTexture( n, uv )) continue;
                    double p[3][3];
                    bool front = true;
                    for (int k = 0; k < 3; ++k)
                    {
                        front &= v[k]->m_Rhw > 0.2f;
                        const double z = 1.0 / v[k]->m_Rhw;
                        p[k][0] = (v[k]->m_X - m_FramePinhole[2]) / m_FramePinhole[0] * z; p[k][1] = (m_FramePinhole[3] - v[k]->m_Y) / m_FramePinhole[1] * z; p[k][2] = z;
                    }
                    needle = front && dash_gauges::NeedlePlaced( n, p, m_DashNeedleCentre[g] );
                }
            }
            if (!needle && hands && ix[0] < vertices && ix[1] < vertices && ix[2] < vertices)
            {
                const TlVertex & a = m_BatchVertices[ix[0]], & b = m_BatchVertices[ix[1]], & d = m_BatchVertices[ix[2]];
                const float uv[3][2] = {{a.m_U0, a.m_V0}, {b.m_U0, b.m_V0}, {d.m_U0, d.m_V0}};
                if (a.m_Rhw > 1.0f && b.m_Rhw > 1.0f && d.m_Rhw > 1.0f)
                {
                    const auto edge = [&]( const TlVertex & x ) { return x.m_X <= 0.5f || x.m_Y <= 0.5f || x.m_X >= float( m_Width ) - 0.5f || x.m_Y >= float( m_Height ) - 0.5f; };
                    const bool border[3] = {edge( a ), edge( b ), edge( d )};
                    int i = -1;
                    if (hand_triangles::Candidate( uv, border ))
                    {
                        // A piece cut at the screen edge has no coordinates of its own to tell it by, only a table triangle it
                        // would fit in: other cars' windows beside the camera did too, and went to the arm draw. Such pieces
                        // count on the textures whole hand or arm triangles are on (this batch's, or in the last second).
                        i = hand_triangles::Find( uv );
                        if (i >= 0) noteHandTexture();
                        else if (handTexture( count )) i = hand_triangles::FindClipped( uv, border );
                    }
                    const auto * t = i >= 0 ? &hand_triangles::kTris[i] : nullptr;
                    if (t && (m_ConfigHideHands == 1 || t->arm))
                    {
                        // VrHideHands=2: the arm triangles go to the arm draw (ArmPS cuts them per pixel), 1: left out.
                        needle = true; ++m_HandsHidden;
                        if (m_ConfigHideHands == 2 && m_ArmPs) m_ArmTris.push_back( {1.0f, {ix[0], ix[1], ix[2]}} );
                    }
                    else if (t && m_ConfigHideHands == 2 && m_ArmPs)
                    {
                        needle = true; ++m_HandsHidden; m_ArmTris.push_back( {0.0f, {ix[0], ix[1], ix[2]}} ); // the hands: ArmPS uncut, for their dark inside
                        if (m_FramePinholeValid)
                            for (const TlVertex * x : {&a, &b, &d})
                            {
                                const float z = 1.0f / x->m_Rhw;
                                m_HandPoints.insert( m_HandPoints.end(), {(x->m_X - m_FramePinhole[2]) / m_FramePinhole[0] * z, (m_FramePinhole[3] - x->m_Y) / m_FramePinhole[1] * z, z} );
                            }
                    }
                }
            }
            if (needle) ++dropped;
            else m_DashIndices.insert( m_DashIndices.end(), ix, ix + 3 );
        }
        if (!dropped) return count;
        for (UINT t = count - count % 3; t < count; ++t) m_DashIndices.push_back( m_BatchIndices[t] );
        m_DashNeedlesHidden += dropped - (m_HandsHidden - handsBefore);
        const UINT kept = UINT( m_DashIndices.size() );
        TrackHands();
        // The arms after the kept indices: the hands, then the arms.
        std::sort( m_ArmTris.begin(), m_ArmTris.end(), []( const ArmTri & x, const ArmTri & y ) { return x.cut < y.cut; } );
        for (const auto & a : m_ArmTris)
        {
            if (m_ArmGroups.empty() || m_ArmGroups.back().cut != a.cut) m_ArmGroups.push_back( {UINT( m_DashIndices.size() ), 0, a.cut} );
            m_DashIndices.insert( m_DashIndices.end(), a.index, a.index + 3 );
            m_ArmGroups.back().count += 3;
        }
        if (m_DashIndices.empty()) return 0;
        const UINT bytes = UINT( m_DashIndices.size() * sizeof( std::uint16_t ) );
        if (!m_DashIndexBuffer || m_DashIndexCapacity < bytes)
        {
            D3D11_BUFFER_DESC desc = {};
            desc.Usage = D3D11_USAGE_DYNAMIC; desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE; desc.BindFlags = D3D11_BIND_INDEX_BUFFER;
            desc.ByteWidth = std::max( bytes, UINT( RAW_INDICES * sizeof( std::uint16_t ) ) );
            m_DashIndexBuffer.Reset(); m_DashIndexCapacity = 0;
            if (FAILED( m_Device->CreateBuffer( &desc, nullptr, m_DashIndexBuffer.Put() ) )) return count;
            m_DashIndexCapacity = desc.ByteWidth;
        }
        D3D11_MAPPED_SUBRESOURCE mapped = {};
        if (FAILED( m_Context->Map( m_DashIndexBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped ) )) return count;
        std::memcpy( mapped.pData, m_DashIndices.data(), bytes );
        m_Context->Unmap( m_DashIndexBuffer.Get(), 0 );
        m_Context->IASetIndexBuffer( m_DashIndexBuffer.Get(), DXGI_FORMAT_R16_UINT, 0 );
        m_DashIndicesBound = true;
        return kept;
    }

    void Driver::TrackHands()
    {
        // The hands of this batch (vertices of its hand triangles, source space) as one or two centres, 2-means (the
        // wheel's two hands lie apart sideways), each into the slot of the nearest hand seen in the last flips.
        const std::size_t n = m_HandPoints.size() / 3;
        if (!n) return;
        const float * P = m_HandPoints.data();
        const auto dist2 = []( const float * p, const float * q ) { return (p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) + (p[2] - q[2]) * (p[2] - q[2]); };
        float c[2][3];
        std::size_t lo = 0, hi = 0;
        for (std::size_t i = 1; i < n; ++i) { if (P[3 * i] < P[3 * lo]) lo = i; if (P[3 * i] > P[3 * hi]) hi = i; }
        std::memcpy( c[0], P + 3 * lo, sizeof( c[0] ) ); std::memcpy( c[1], P + 3 * hi, sizeof( c[1] ) );
        std::size_t counts[2] = {};
        for (int pass = 0; pass < 4; ++pass)
        {
            double sum[2][3] = {};
            counts[0] = counts[1] = 0;
            for (std::size_t i = 0; i < n; ++i)
            {
                const int k = dist2( P + 3 * i, c[1] ) < dist2( P + 3 * i, c[0] ) ? 1 : 0;
                for (int j = 0; j < 3; ++j) sum[k][j] += P[3 * i + j];
                ++counts[k];
            }
            for (int k = 0; k < 2; ++k) if (counts[k]) for (int j = 0; j < 3; ++j) c[k][j] = float( sum[k][j] / counts[k] );
        }
        int clusters = counts[0] && counts[1] ? 2 : 1;
        if (!counts[0]) std::memcpy( c[0], c[1], sizeof( c[0] ) );
        if (clusters == 2 && dist2( c[0], c[1] ) < 0.12f * 0.12f) // one hand: both halves of it
        {
            for (int j = 0; j < 3; ++j) c[0][j] = (c[0][j] * counts[0] + c[1][j] * counts[1]) / float( counts[0] + counts[1] );
            clusters = 1;
        }
        const auto fresh = [&]( int k ) { return m_HandFlip[k] != ~0u && m_FlipCount - m_HandFlip[k] <= 2; };
        bool taken[2] = {};
        for (int h = 0; h < clusters; ++h)
        {
            int slot = -1;
            for (int k = 0; k < 2; ++k)
                if (!taken[k] && fresh( k ) && dist2( m_Hands[k], c[h] ) < 0.25f * 0.25f && (slot < 0 || dist2( m_Hands[k], c[h] ) < dist2( m_Hands[slot], c[h] ))) slot = k;
            for (int k = 0; k < 2 && slot < 0; ++k) if (!taken[k] && !fresh( k )) slot = k;
            if (slot < 0) slot = taken[0] ? 1 : taken[1] ? 0 : dist2( m_Hands[0], c[h] ) < dist2( m_Hands[1], c[h] ) ? 0 : 1;
            std::memcpy( m_Hands[slot], c[h], sizeof( c[h] ) ); m_HandFlip[slot] = m_FlipCount; taken[slot] = true;
        }
    }

    ID3D11RasterizerState * Driver::OverlayRaster( bool reversed )
    {
        auto & raster = m_OverlayRasters[m_RasterApplied];
        if (!raster)
        {
            D3D11_RASTERIZER_DESC desc = {};
            if (m_RasterApplied) m_RasterApplied->GetDesc( &desc ); else { desc.FillMode = D3D11_FILL_SOLID; desc.CullMode = D3D11_CULL_NONE; desc.DepthClipEnable = TRUE; }
            // Float depth: one unit is one step of the triangle's largest depth, 64 of them a few millionths of its distance.
            desc.DepthBias = reversed ? 64 : -64;
            m_Device->CreateRasterizerState( &desc, raster.Put() );
        }
        return raster ? raster.Get() : m_RasterApplied;
    }

    void Driver::DrawArms( bool envUse, ID3D11Buffer * eyeBuffer, const float * eyeFromSource, UINT width, UINT height, ID3D11RasterizerState * base )
    {
        // The arms of this batch (HideDashNeedles' arm groups) into the bound eye: ArmPS keeps them within VrArmKeep of the
        // hands seen in the last flips (else from VrArmNear on) and shades the tube's inside, which needs both faces.
        // base: the batch's own raster state, which comes back for the next eye (the applied one had no overlay bias: the
        // right eye then lost such a batch to the pass under it).
        auto & raster = m_ArmRasters[base];
        if (!raster)
        {
            D3D11_RASTERIZER_DESC desc = {};
            if (base) base->GetDesc( &desc ); else { desc.FillMode = D3D11_FILL_SOLID; desc.DepthClipEnable = TRUE; }
            desc.CullMode = D3D11_CULL_NONE;
            m_Device->CreateRasterizerState( &desc, raster.Put() );
        }
        if (!raster || !m_ArmBuffer) return;
        m_Context->RSSetState( raster.Get() );
        m_Context->PSSetShader( m_ArmPs.Get(), nullptr, 0 );
        ID3D11Buffer * buffer = m_ArmBuffer.Get(), * pixelEye = nullptr;
        m_Context->PSSetConstantBuffers( 5, 1, &buffer );
        m_Context->PSGetConstantBuffers( 1, 1, &pixelEye ); // the eye's depth mapping, for the cut
        m_Context->PSSetConstantBuffers( 1, 1, &eyeBuffer );
        // b5: nearest depth drawn, inside shade, squared distance kept round the hands (0: by depth); target size; the hands in this eye (w: seen).
        float constants[16] = {0, 0.3f, 0, 0, float( width ), float( height ), 0, 0};
        bool seen = false;
        for (int k = 0; k < 2; ++k)
        {
            if (m_HandFlip[k] == ~0u || m_FlipCount - m_HandFlip[k] > 2) continue;
            const float * h = m_Hands[k];
            for (int r = 0; r < 3; ++r) constants[8 + 4 * k + r] = eyeFromSource[4 * r] * h[0] + eyeFromSource[4 * r + 1] * h[1] + eyeFromSource[4 * r + 2] * h[2] + eyeFromSource[4 * r + 3];
            constants[8 + 4 * k + 3] = 1; seen = true;
        }
        const float keep = float( m_ConfigArmKeep ) * 0.01f;
        for (const auto & g : m_ArmGroups)
        {
            const bool arm = g.cut > 0, round = arm && seen && keep > 0;
            constants[0] = arm && !round ? float( m_ConfigArmNear ) * 0.01f : 0.0f;
            constants[2] = round ? keep * keep : 0.0f;
            m_Context->UpdateSubresource( m_ArmBuffer.Get(), 0, nullptr, constants, 0, 0 );
            m_Context->DrawIndexed( g.count, g.start, INT( m_BatchBaseVertex ) );
        }
        m_Context->RSSetState( base );
        m_Context->PSSetShader( envUse ? m_ReflectPs.Get() : m_ScenePs.Get(), nullptr, 0 );
        m_Context->PSSetConstantBuffers( 1, 1, &pixelEye );
        if (pixelEye) pixelEye->Release();
    }

    void Driver::RestoreDashIndices()
    {
        if (!m_DashIndicesBound) return;
        m_Context->IASetIndexBuffer( m_IndexBuffer.Get(), DXGI_FORMAT_R16_UINT, 0 );
        m_DashIndicesBound = false; m_ArmGroups.clear();
    }

    void Driver::EndDashFrame()
    {
        // At flip: a dial found while the HUD drew no batch at its layout rectangle (for a while) is logged
        // with the large HUD quads of the frame, so a layout mismatch can be read from the log.
        if (m_ConfigDashGauges)
        {
            bool miss = false;
            for (unsigned g = 0; g < dash_gauges::GaugeCount; ++g)
                if (m_DashDial[g] && m_DashHudExpected[g] && m_DashHudFlip == m_FlipCount && m_DashHudQuadCount && !m_DashHudSeen[g]) { ++m_DashHudMisses[g]; miss = true; }
            m_DashHudMissRun = miss ? m_DashHudMissRun + 1 : 0;
            if (m_DashHudMissRun == 120 && m_DashHudLogged < 4)
            {
                ++m_DashHudLogged;
                Log( "dash gauges: HUD gauges not at their layout rectangles: speedometer %.1f %.1f %.1fx%.1f tachometer %.1f %.1f %.1fx%.1f; large HUD quads:",
                    m_DashHudRect[0][0], m_DashHudRect[0][1], m_DashHudRect[0][2], m_DashHudRect[0][3], m_DashHudRect[1][0], m_DashHudRect[1][1], m_DashHudRect[1][2], m_DashHudRect[1][3] );
                for (unsigned i = 0; i < m_DashHudQuadCount; ++i) Log( "  %.1f %.1f %.1fx%.1f", m_DashHudQuads[i][0], m_DashHudQuads[i][1], m_DashHudQuads[i][2], m_DashHudQuads[i][3] );
            }
        }
        m_DashFound = false;
        for (unsigned g = 0; g < dash_gauges::GaugeCount; ++g) m_DashDial[g] = m_DashHudSeen[g] = m_DashStaticValid[g] = false;
    }

    // The cars' env passes give each face its own corners (flat shading): every triangle of a curved panel reflects
    // one direction, seen as facets. The corners at one screen point whose sphere-map normals are within
    // VrReflectionSmooth degrees of each other get their average, so the reflection runs on across the panel; a
    // sharper crease (a wing against the bonnet) keeps its edge. Sphere map: m = 2 uv - 1 = n.xy / sqrt(1 + |nz|).
    // Hybrid CPUs (performance and efficiency cores): Windows moves the threads of a window that is not in front (in the
    // headset the game window often is not) to the efficiency cores, about half as fast, and throttles them (EcoQoS).
    // The game thread (all the game's and the renderer's frame work) keeps to the fastest cores and the process opts out
    // of the throttling. Its own process only; nothing outside the game changes.
    void Driver::PreferPerformanceCores()
    {
        m_CoresChecked = true;
        ULONG bytes = 0;
        ::GetSystemCpuSetInformation( nullptr, 0, &bytes, ::GetCurrentProcess(), 0 );
        std::vector<unsigned char> buffer( bytes );
        if (!bytes || !::GetSystemCpuSetInformation( reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>( buffer.data() ), bytes, &bytes, ::GetCurrentProcess(), 0 )) return;
        std::vector<ULONG> fast;
        unsigned char lowest = 255;
        for (ULONG at = 0; at < bytes;)
        {
            const auto * info = reinterpret_cast<const SYSTEM_CPU_SET_INFORMATION *>( buffer.data() + at );
            if (!info->Size) break;
            if (info->Type == CpuSetInformation && info->CpuSet.Group == 0)
            {
                const auto & set = info->CpuSet;
                if (m_CoreClass.size() <= set.LogicalProcessorIndex) m_CoreClass.resize( set.LogicalProcessorIndex + 1u, 0 );
                m_CoreClass[set.LogicalProcessorIndex] = set.EfficiencyClass;
                lowest = std::min( lowest, set.EfficiencyClass );
                if (set.EfficiencyClass > m_TopCoreClass) { m_TopCoreClass = set.EfficiencyClass; fast.clear(); }
                if (set.EfficiencyClass == m_TopCoreClass) fast.push_back( set.Id );
            }
            at += info->Size;
        }
        if (lowest == m_TopCoreClass) { m_CoreClass.clear(); return; } // one kind of core
        if (!m_ConfigPerformanceCores) { Log( "hybrid CPU: %zu of %zu logical processors are performance cores; scheduling left to Windows (VrPerformanceCores=0)", fast.size(), m_CoreClass.size() ); return; }
        PROCESS_POWER_THROTTLING_STATE throttling = {};
        throttling.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
        throttling.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
        throttling.StateMask = 0; // never throttled
        const BOOL unthrottled = ::SetProcessInformation( ::GetCurrentProcess(), ProcessPowerThrottling, &throttling, sizeof( throttling ) );
        const BOOL kept = ::SetThreadSelectedCpuSets( ::GetCurrentThread(), fast.data(), ULONG( fast.size() ) );
        Log( "hybrid CPU: game thread kept to the %zu performance logical processors of %zu (%s), process power throttling off (%s)",
            fast.size(), m_CoreClass.size(), kept ? "ok" : "failed", unthrottled ? "ok" : "failed" );
    }

    void Driver::SmoothEnvNormals()
    {
        const std::size_t count = m_BatchVertices.size();
        m_EnvSmoothVerts += count;
        if (count < 4) return;
        const auto bits = []( float f ) { std::uint32_t b; std::memcpy( &b, &f, 4 ); return b; };
        const TlVertex * v = m_BatchVertices.data();
        // A car part comes with the same vertex count and indices every frame and its coincident corners stay bit for bit
        // equal: its groups are kept by that shape and reused while every member still sits on its group's first point.
        std::uint64_t shape = 0xCBF29CE484222325ull ^ count;
        for (const std::uint16_t i : m_BatchIndices) shape = (shape ^ i) * 0x100000001B3ull;
        auto & cached = m_SmoothCache[shape];
        bool reuse = cached.count == count;
        for (std::size_t g = 0, first = 0; reuse && g < cached.ends.size(); first = cached.ends[g++])
        {
            const TlVertex & a = v[cached.members[first]];
            for (std::size_t k = first + 1; k < cached.ends[g] && reuse; ++k)
            {
                const TlVertex & b = v[cached.members[k]];
                reuse = bits( a.m_X ) == bits( b.m_X ) && bits( a.m_Y ) == bits( b.m_Y ) && bits( a.m_Rhw ) == bits( b.m_Rhw );
            }
        }
        if (reuse) ++m_SmoothCacheHits;
        else
        {
        if (m_SmoothCache.size() > 4096) { m_SmoothCache.clear(); m_SmoothCache[shape]; }
        auto & entry = m_SmoothCache[shape];
        // The corners at one point (x, y, rhw bit for bit) grouped by hashing, not sorting (sorting every env batch cost
        // ~0.4 ms a frame): an open-addressed table of each group's first vertex, then the vertices placed group by group.
        std::size_t cap = 16;
        while (cap < count * 2) cap <<= 1;
        m_SmoothSlots.assign( cap, ~0u ); m_SmoothGroup.resize( count ); m_SmoothStart.clear();
        for (std::uint32_t i = 0; i < count; ++i)
        {
            const std::uint32_t x = bits( v[i].m_X ), y = bits( v[i].m_Y ), r = bits( v[i].m_Rhw );
            std::uint32_t h = x * 0x9E3779B1u ^ y * 0x85EBCA77u ^ r * 0xC2B2AE3Du;
            for (h = (h ^ (h >> 15)) & std::uint32_t( cap - 1 );; h = (h + 1) & std::uint32_t( cap - 1 ))
            {
                const std::uint32_t f = m_SmoothSlots[h];
                if (f == ~0u) { m_SmoothSlots[h] = i; m_SmoothGroup[i] = std::uint32_t( m_SmoothStart.size() ); m_SmoothStart.push_back( 0 ); break; }
                if (bits( v[f].m_X ) == x && bits( v[f].m_Y ) == y && bits( v[f].m_Rhw ) == r) { m_SmoothGroup[i] = m_SmoothGroup[f]; break; }
            }
            ++m_SmoothStart[m_SmoothGroup[i]];
        }
        const std::size_t groups = m_SmoothStart.size();
        std::uint32_t end = 0;
        for (auto & s : m_SmoothStart) { end += s; s = end; }   // counts -> group ends; placing from the back leaves the starts
        m_SmoothOrder.resize( count );
        for (std::uint32_t i = std::uint32_t( count ); i-- > 0;) m_SmoothOrder[--m_SmoothStart[m_SmoothGroup[i]]] = i;
        entry.count = std::uint32_t( count ); entry.members.clear(); entry.ends.clear();
        for (std::size_t g = 0; g < groups; ++g)
        {
            const std::size_t first = m_SmoothStart[g], last = g + 1 < groups ? m_SmoothStart[g + 1] : count;
            if (last - first < 2 || last - first > 32) continue;
            entry.members.insert( entry.members.end(), m_SmoothOrder.begin() + first, m_SmoothOrder.begin() + last );
            entry.ends.push_back( std::uint32_t( entry.members.size() ) );
        }
        }
        const SmoothGroups & groups = m_SmoothCache[shape];
        m_SmoothUv.resize( count * 5 ); // per vertex: normal xyz, new u v
        // With m_EnvSigned u's lowest bit says the normal leans away from the camera (z < 0): read and written back.
        const auto withSign = []( float u, bool away ) { std::uint32_t b; std::memcpy( &b, &u, 4 ); b = (b & ~1u) | (away ? 1u : 0u); std::memcpy( &u, &b, 4 ); return u; };
        for (const std::uint32_t i : groups.members)
        {
            const float mx = 2.0f * v[i].m_U0 - 1.0f, my = 2.0f * v[i].m_V0 - 1.0f;
            const float z = std::clamp( 1.0f - (mx * mx + my * my), 0.0f, 1.0f ), s = std::sqrt( 1.0f + z );
            float * n = &m_SmoothUv[i * 5]; n[0] = mx * s; n[1] = my * s; n[2] = m_EnvSigned && (bits( v[i].m_U0 ) & 1u) ? -z : z;
        }
        const std::uint32_t * order = groups.members.data();
        for (std::size_t g = 0, first = 0; g < groups.ends.size(); first = groups.ends[g++])
        {
            const std::size_t last = groups.ends[g];
            {
                m_EnvSmoothShared += last - first;
                for (std::size_t a = first; a < last; ++a)
                {
                    const float * na = &m_SmoothUv[order[a] * 5];
                    float sum[3] = {};
                    for (std::size_t b = first; b < last; ++b)
                    {
                        const float * nb = &m_SmoothUv[order[b] * 5];
                        if (na[0] * nb[0] + na[1] * nb[1] + na[2] * nb[2] < m_EnvSmoothCos) continue;
                        sum[0] += nb[0]; sum[1] += nb[1]; sum[2] += nb[2];
                    }
                    const float len = std::sqrt( sum[0] * sum[0] + sum[1] * sum[1] + sum[2] * sum[2] );
                    float * out = &m_SmoothUv[order[a] * 5 + 3];
                    if (len < 1e-6f) { out[0] = v[order[a]].m_U0; out[1] = v[order[a]].m_V0; continue; }
                    const float s = 1.0f / (len * std::sqrt( 1.0f + std::abs( sum[2] ) / len ));
                    out[0] = 0.5f + 0.5f * sum[0] * s; out[1] = 0.5f + 0.5f * sum[1] * s;
                    if (m_EnvSigned) out[0] = withSign( out[0], sum[2] < 0.0f );
                }
                for (std::size_t a = first; a < last; ++a)
                {
                    TlVertex & t = m_BatchVertices[order[a]];
                    const float * out = &m_SmoothUv[order[a] * 5 + 3];
                    if (std::abs( out[0] - t.m_U0 ) + std::abs( out[1] - t.m_V0 ) > 1e-4f) ++m_EnvSmoothMoved;
                    t.m_U0 = out[0]; t.m_V0 = out[1];
                }
            }
        }
    }

    // The env pass's u, v are the game's vertex normals in the env camera's view (sphere map 0x445520: u, v = 0.5 + 0.5
    // n.xy / sqrt( 1 + |n.z| )), which are no good for a real reflection: the sign of n.z is gone, and the car body's
    // stored normals do not follow its shape (fanned out like a ball's: on the 356 and 550 bonnets they lean about 25
    // degrees towards the nose, on the boot towards the tail; inside they match). The flat game's sphere map never
    // shows either. So the normals come from the triangles drawn: each corner gets the normals of the triangles round
    // it (points back from screen x, y and rhw through the pinhole, area weighted, turned towards the camera), turned
    // into the env view (K^T) and written as u, v with the sign of z in u's lowest bit (1 = away); SmoothEnvNormals
    // then joins corners that sit at one point (seams) and the shaders read them back.
    void Driver::EnvGeometryNormals()
    {
        const std::size_t count = m_BatchVertices.size();
        TlVertex * v = m_BatchVertices.data();
        const auto setBit = []( float & u, bool away ) { std::uint32_t b; std::memcpy( &b, &u, 4 ); b = (b & ~1u) | (away ? 1u : 0u); std::memcpy( &u, &b, 4 ); };
        if (!m_FramePinholeValid || m_BatchPrimitive != Primitive::TRIANGLES)
        {
            for (std::size_t i = 0; i < count; ++i) setBit( v[i].m_U0, false );
            return;
        }
        const float fx = m_FramePinhole[0], fy = m_FramePinhole[1], cx = m_FramePinhole[2], cy = m_FramePinhole[3];
        m_GeometryNormals.assign( count * 3, 0.0f );
        const auto point = [&]( const TlVertex & t, float p[3] ) { const float w = 1.0f / t.m_Rhw; p[0] = (t.m_X - cx) / fx * w; p[1] = (cy - t.m_Y) / fy * w; p[2] = w; };
        for (std::size_t i = 0; i + 2 < m_BatchIndices.size(); i += 3)
        {
            const std::uint32_t c[3] = {m_BatchIndices[i], m_BatchIndices[i + 1], m_BatchIndices[i + 2]};
            if (c[0] >= count || c[1] >= count || c[2] >= count || !(v[c[0]].m_Rhw > 0) || !(v[c[1]].m_Rhw > 0) || !(v[c[2]].m_Rhw > 0)) continue;
            float a[3], b[3], d[3];
            point( v[c[0]], a ); point( v[c[1]], b ); point( v[c[2]], d );
            const float e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, e2[3] = {d[0] - a[0], d[1] - a[1], d[2] - a[2]};
            float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
            if (n[0] * a[0] + n[1] * a[1] + n[2] * a[2] > 0.0f) { n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2]; }
            for (const std::uint32_t k : c) { m_GeometryNormals[k * 3] += n[0]; m_GeometryNormals[k * 3 + 1] += n[1]; m_GeometryNormals[k * 3 + 2] += n[2]; }
        }
        for (std::size_t i = 0; i < count; ++i)
        {
            // Main source -> view space (z negated) -> env view: n_env = K^T n.
            const float * g = &m_GeometryNormals[i * 3], n[3] = {g[0], g[1], -g[2]};
            float e[3];
            for (int c = 0; c < 3; ++c) e[c] = m_EnvK[0][c] * n[0] + m_EnvK[1][c] * n[1] + m_EnvK[2][c] * n[2];
            const float len = std::sqrt( e[0] * e[0] + e[1] * e[1] + e[2] * e[2] );
            if (!(len > 0.0f) || !std::isfinite( len )) { setBit( v[i].m_U0, false ); continue; }
            const float s = 0.5f / (len * std::sqrt( 1.0f + std::abs( e[2] ) / len ));
            v[i].m_U0 = 0.5f + e[0] * s; v[i].m_V0 = 0.5f + e[1] * s;
            setBit( v[i].m_U0, e[2] < 0.0f );
        }
    }

    void Driver::DumpTlBatch( const char * where )
    {
        // Diagnostic: the first dumped frame's eye batches, raw (tl_frame.bin next to the log: header, vertices, indices),
        // for offline geometry checks (tools/mirror_glass_find.py finds the cockpit mirror glass in it).
        if (std::strcmp( where, "eyes" ) == 0 && (m_TlRawFrame == 0 || m_TlRawFrame == m_FlipCount))
        {
            if (m_TlRawFrame == 0)
            {
                m_TlRawFrame = m_FlipCount;
                std::string path = m_LogPath; const std::size_t slash = path.find_last_of( "\\/" );
                path = (slash == std::string::npos ? std::string() : path.substr( 0, slash + 1 )) + "tl_frame.bin";
                if (FILE * f = std::fopen( path.c_str(), "wb" )) std::fclose( f );
                m_TlRawPath = path;
            }
            if (FILE * f = std::fopen( m_TlRawPath.c_str(), "ab" ))
            {
                const auto & rr = m_D3D.m_Render;
                const std::uint32_t head[8] = {0x31424C54u, std::uint32_t( m_BatchVertices.size() ), std::uint32_t( m_BatchIndices.size() ), std::uint32_t( m_BatchPrimitive ),
                    rr[rs::ZWRITEENABLE] | rr[rs::ZFUNC] << 4 | rr[rs::ALPHABLENDENABLE] << 8, std::uint32_t( reinterpret_cast<std::uintptr_t>( m_Bound[0] ) ), 0, 0};
                std::fwrite( head, 4, 8, f );
                std::fwrite( m_BatchVertices.data(), sizeof( TlVertex ), m_BatchVertices.size(), f );
                std::fwrite( m_BatchIndices.data(), 2, m_BatchIndices.size(), f );
                std::fclose( f );
            }
        }
        if (++m_TlDumpLines > 80000) return;
        const auto & r = m_D3D.m_Render;
        float xmin = 1e30f, xmax = -1e30f, ymin = 1e30f, ymax = -1e30f, zmin = 1e30f, zmax = -1e30f, wmin = 1e30f, wmax = -1e30f, dmin = 1e30f, dmax = -1e30f;
        float umin = 1e30f, umax = -1e30f, vmin = 1e30f, vmax = -1e30f;
        for (const auto & v : m_BatchVertices) { umin = std::min( umin, v.m_U0 ); umax = std::max( umax, v.m_U0 ); vmin = std::min( vmin, v.m_V0 ); vmax = std::max( vmax, v.m_V0 ); }
        for (const auto & v : m_BatchVertices)
        {
            xmin = std::min( xmin, v.m_X ); xmax = std::max( xmax, v.m_X ); ymin = std::min( ymin, v.m_Y ); ymax = std::max( ymax, v.m_Y );
            zmin = std::min( zmin, v.m_Z ); zmax = std::max( zmax, v.m_Z ); wmin = std::min( wmin, v.m_Rhw ); wmax = std::max( wmax, v.m_Rhw );
            if (m_FrameDepthValid) { const float d = v.m_Z - (m_FrameDepth[0] + m_FrameDepth[1] * v.m_Rhw); dmin = std::min( dmin, d ); dmax = std::max( dmax, d ); }
        }
        Log( "  %s #%u prim %d v %zu i %zu zen %u zw %u zf %u ab %u sb %u db %u st %u bias %g z %g..%g rhw %g..%g dz %g..%g xy %.0f..%.0f %.0f..%.0f fog %u diffuse %08X tex %p uv %.4f..%.4f %.4f..%.4f", where, m_TestEyeOrdinal, int(m_BatchPrimitive),
            m_BatchVertices.size(), m_BatchIndices.size(), r[rs::ZENABLE], r[rs::ZWRITEENABLE], r[rs::ZFUNC], r[rs::ALPHABLENDENABLE], r[rs::SRCBLEND], r[rs::DESTBLEND], r[rs::STENCILENABLE],
            m_DepthBias, zmin, zmax, wmin, wmax, dmin, dmax, xmin, xmax, ymin, ymax, r[rs::FOGENABLE], m_BatchVertices.empty() ? 0u : m_BatchVertices[0].m_Diffuse, static_cast<const void *>(m_Bound[0]), umin, umax, vmin, vmax );
        if (r[rs::FOGENABLE] || r[rs::ALPHATESTENABLE]) { unsigned amin = 255, amax = 0, dmin2 = 255, dmax2 = 0; for (const auto & v : m_BatchVertices) { const unsigned a = v.m_Specular >> 24, d = v.m_Diffuse >> 24; amin = std::min( amin, a ); amax = std::max( amax, a ); dmin2 = std::min( dmin2, d ); dmax2 = std::max( dmax2, d ); }
            // How the batch is fogged (the mode, its numbers, the per-vertex factors when a table gives them) and cut out (alpha test).
            Log( "    fog %u mode %u table %d density %g start %g end %g colour %06X specular alpha %u..%u; alpha test %u func %u ref %u, diffuse alpha %u..%u, mip filter %u", r[rs::FOGENABLE], r[rs::FOGTABLEMODE], m_FogTableActive ? 1 : 0, AsFloat( r[rs::FOGDENSITY] ), AsFloat( r[rs::FOGSTART] ), AsFloat( r[rs::FOGEND] ), r[rs::FOGCOLOR] & 0xFFFFFFu, amin, amax,
                r[rs::ALPHATESTENABLE], r[rs::ALPHAFUNC], r[rs::ALPHAREF] & 0xFFu, dmin2, dmax2, m_D3D.m_Stage[0][tss::MIPFILTER] ); }
        // Vertices carrying a car mirror glass coordinate (table key: model m, key k), for checking the glass tracking.
        unsigned shown = 0;
        for (const auto & v : m_BatchVertices)
            for (unsigned k = 0; k < m_GlassKeys.size(); ++k)
                if (std::abs( v.m_U0 - m_GlassKeys[k].u ) < 0.0008f && std::abs( v.m_V0 - m_GlassKeys[k].v ) < 0.0008f && shown++ < 48 && ++m_TlDumpLines < 4000)
                {
                    unsigned m = 0;
                    while (m + 1 < m_GlassModels.size() && k >= m_GlassModels[m + 1].first) ++m;
                    Log( "    glass m %u k %u (%s) v %.2f %.2f z %.6f rhw %.5f uv %.5f %.5f c %08X", m, k - m_GlassModels[m].first, m_GlassModels[m].cars, v.m_X, v.m_Y, v.m_Z, v.m_Rhw, v.m_U0, v.m_V0, v.m_Diffuse );
                }
    }


    // The finished frame as the desktop window gets it (before the window's scaling): width, height, then RGBA rows.
    void Driver::SaveScreen()
    {
        const std::uint32_t number = std::exchange( m_TestScreen, 0u );
        ComPtr<ID3D11Resource> resource; m_FrontView->GetResource( resource.Put() );
        ComPtr<ID3D11Texture2D> texture; if (!resource || FAILED( resource->QueryInterface( __uuidof( ID3D11Texture2D ), reinterpret_cast<void **>( texture.Put() ) ) )) return;
        D3D11_TEXTURE2D_DESC desc = {}; texture->GetDesc( &desc ); desc.Usage = D3D11_USAGE_STAGING; desc.BindFlags = 0; desc.MiscFlags = 0; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ; desc.MipLevels = 1; desc.ArraySize = 1;
        ComPtr<ID3D11Texture2D> staging; if (desc.SampleDesc.Count != 1 || FAILED( m_Device->CreateTexture2D( &desc, nullptr, staging.Put() ) )) return;
        m_Context->CopySubresourceRegion( staging.Get(), 0, 0, 0, 0, texture.Get(), 0, nullptr );
        D3D11_MAPPED_SUBRESOURCE mapped = {}; if (FAILED( m_Context->Map( staging.Get(), 0, D3D11_MAP_READ, 0, &mapped ) )) return;
        char path[MAX_PATH] = {}; ::GetModuleFileNameA( nullptr, path, MAX_PATH ); std::string file = path; file = file.substr( 0, file.find_last_of( '\\' ) + 1 ) + "VRLogs\\screen_" + std::to_string( number );
        if (std::FILE * f = std::fopen( (file + ".part").c_str(), "wb" ))
        {
            const std::uint32_t head[3] = {desc.Width, desc.Height, std::uint32_t( desc.Format )}; std::fwrite( head, 4, 3, f );
            for (UINT y = 0; y < desc.Height; ++y) std::fwrite( static_cast<const char *>( mapped.pData ) + std::size_t( y ) * mapped.RowPitch, 4, desc.Width, f );
            std::fclose( f ); ::MoveFileExA( (file + ".part").c_str(), (file + ".rgba").c_str(), MOVEFILE_REPLACE_EXISTING );
        }
        m_Context->Unmap( staging.Get(), 0 );
    }

    // The headset's frame loop (xrWaitFrame) paces the game: nothing the desktop does may hold a frame up then.
    bool Driver::HeadsetPaced()
    {
        LARGE_INTEGER now, frequency; ::QueryPerformanceCounter( &now );
        if (!m_PresentFrequency) { ::QueryPerformanceFrequency( &frequency ); m_PresentFrequency = frequency.QuadPart; }
        const unsigned long long waited = m_LiveNative.xrWaitedFrames();
        if (waited != m_XrWaitedSeen) { m_XrWaitedSeen = waited; m_XrWaitedQpc = now.QuadPart; }
        return m_XrWaitedQpc && now.QuadPart - m_XrWaitedQpc < m_PresentFrequency / 2;
    }

    void Driver::PresentFront()
    {
        if (!m_SwapChain || !m_FrontView || !m_BackBufferView || m_BackBufferWidth <= 0 || m_BackBufferHeight <= 0 || m_RenderWidth <= 0 || m_RenderHeight <= 0)
            return;

        if (m_TestScreen) SaveScreen();
        // In the headset the desktop picture is for nobody who plays: it is shown some 30 times a second (a frame queued
        // faster than the monitor takes it blocks until the next refresh of a 60 Hz monitor) and it never sleeps. The
        // sleeps below are for a flat game hidden behind another window; a headset frame that fell into one took 20 ms
        // (late by two periods at 120 Hz) whenever something lay over the game's window on the desktop.
        const bool headset = HeadsetPaced();
        if (::IsIconic( m_Window ))
        {
            Trace( "present skipped, minimized" );
            if (!headset && !m_DesktopView) ::Sleep( 16 );
            return;
        }
        if (headset)
        {
            LARGE_INTEGER now; ::QueryPerformanceCounter( &now );
            if (m_DesktopPresentQpc && now.QuadPart - m_DesktopPresentQpc < m_PresentFrequency / 30) { ++m_PresentsHeld; return; }
            m_DesktopPresentQpc = now.QuadPart;
        }

        // Fit the frame into the back buffer with its own aspect ratio, a frame rendered at
        // the fitted size is copied one to one.
        const desktop_aspect::Rect fitted = ContentRect();
        const float destination[4] = {fitted.x,fitted.y,fitted.width,fitted.height};
        const float source[4] = { 0, 0, 1, 1 };

        ID3D11RenderTargetView * target = m_BackBufferView.Get();

        const float black[4] = { 0, 0, 0, 1 };
        m_Context->ClearRenderTargetView( target, black );
        // F10 cycles the desktop window: game picture, left eye, right eye, both eyes side by side (the eyes only
        // during a race; outside one the headset's 2D screen).
        const bool f10 = ::GetForegroundWindow() == m_Window && (::GetAsyncKeyState( VK_F10 ) & 0x8000);
        if (f10 && !m_DesktopViewKey) m_DesktopView = (m_DesktopView + 1) % 4;
        m_DesktopViewKey = f10;
        UINT eyeWidth = 0, eyeHeight = 0, rightWidth = 0, rightHeight = 0;
        ID3D11ShaderResourceView * eye = m_DesktopView ? m_LiveNative.eyeView( m_DesktopView == 3 ? 0 : m_DesktopView - 1, eyeWidth, eyeHeight ) : nullptr;
        ID3D11ShaderResourceView * right = m_DesktopView == 3 && eye ? m_LiveNative.eyeView( 1, rightWidth, rightHeight ) : nullptr;
        if (right && eyeWidth && eyeHeight && rightWidth && rightHeight)
        {
            // Side by side, each eye's middle 80% fitted into its half (left eye left: parallel viewing).
            const float halfWidth = float( m_BackBufferWidth ) / 2;
            const float cw = 0.8f, ch = 0.8f;
            const float scale = std::min( halfWidth / (cw * float( eyeWidth )), float( m_BackBufferHeight ) / (ch * float( eyeHeight )) );
            const float w = cw * float( eyeWidth ) * scale, h = ch * float( eyeHeight ) * scale;
            const float crop[4] = {(1 - cw) / 2, (1 - ch) / 2, cw, ch};
            const float left[4] = {(halfWidth - w) / 2, (float( m_BackBufferHeight ) - h) / 2, w, h};
            const float rightRect[4] = {halfWidth + (halfWidth - w) / 2, (float( m_BackBufferHeight ) - h) / 2, w, h};
            Blit( eye, target, m_BackBufferWidth, m_BackBufferHeight, left, crop, m_Brightness, m_PresentSampler.Get() );
            Blit( right, target, m_BackBufferWidth, m_BackBufferHeight, rightRect, crop, m_Brightness, m_PresentSampler.Get() );
        }
        else if (eye && eyeWidth && eyeHeight)
        {
            // The middle of the eye image filling the window (the edges are the headset's periphery).
            const float full[4] = {0, 0, float( m_BackBufferWidth ), float( m_BackBufferHeight )};
            const float windowAspect = float( m_BackBufferWidth ) / float( m_BackBufferHeight );
            float cw = 0.7f, ch = cw * float( eyeWidth ) / (windowAspect * float( eyeHeight ));
            if (ch > 1.0f) { cw /= ch; ch = 1.0f; }
            const float crop[4] = {(1 - cw) / 2, (1 - ch) / 2, cw, ch};
            Blit( eye, target, m_BackBufferWidth, m_BackBufferHeight, full, crop, m_Brightness, m_PresentSampler.Get() );
        }
        else
        {
            // No eyes (menus, movies, loading): with a desktop view on, the 2D panel as the headset's screen gets it, fitted.
            UINT panelWidth = 0, panelHeight = 0;
            ID3D11ShaderResourceView * panel = m_DesktopView ? m_LiveNative.panelView( panelWidth, panelHeight ) : nullptr;
            if (panel && panelWidth && panelHeight)
            {
                const float scale = std::min( float( m_BackBufferWidth ) / float( panelWidth ), float( m_BackBufferHeight ) / float( panelHeight ) );
                const float w = float( panelWidth ) * scale, h = float( panelHeight ) * scale;
                const float fit[4] = {(float( m_BackBufferWidth ) - w) / 2, (float( m_BackBufferHeight ) - h) / 2, w, h};
                Blit( panel, target, m_BackBufferWidth, m_BackBufferHeight, fit, source, m_Brightness, m_PresentSampler.Get() );
            }
            else
                Blit( m_FrontView.Get(), target, m_BackBufferWidth, m_BackBufferHeight, destination, source, m_Brightness, m_PresentSampler.Get() );
        }

        BOOL fullscreen = FALSE;
        m_SwapChain->GetFullscreenState( &fullscreen, nullptr );
        const UINT flags = !m_ConfigVsync && m_AllowTearing && !fullscreen ? static_cast<UINT>(DXGI_PRESENT_ALLOW_TEARING) : 0u;
        LARGE_INTEGER before, after; ::QueryPerformanceCounter( &before );
        const HRESULT presented = m_SwapChain->Present( m_ConfigVsync && !headset ? 1 : 0, flags );
        ::QueryPerformanceCounter( &after );
        if (m_PresentFrequency) m_PresentBlockMs = std::max( m_PresentBlockMs, double( after.QuadPart - before.QuadPart ) * 1000.0 / double( m_PresentFrequency ) );
        ++m_PresentsShown;
        if (presented != m_LastPresentResult)
        {
            if (FAILED( presented ))
                Log( "Present failed %08lX device reason %08lX", static_cast<unsigned long>(presented), static_cast<unsigned long>(m_Device->GetDeviceRemovedReason()) );
            m_LastPresentResult = presented;
        }
        if (presented == DXGI_STATUS_OCCLUDED || m_Inactive)
        {
            ++m_PresentsOccluded;
            if (!headset && !m_DesktopView) ::Sleep( 16 );
        }
    }


    int Driver::Sync(
        int mode
    )
    {
        Flush();

        if (mode == 0 && m_Context)
        {
            m_Context->Flush();
        }

        return 0;
    }


    LockInfo * Driver::LockWindow()
    {
        ++m_HitchSyncs; ++m_FrameLocks;
        if (m_FrameReadLastFlip != m_FlipCount) { m_FrameReadLastFlip = m_FlipCount; ++m_FrameReadFlips; }
        if (m_FrameLocks <= 5) Log( "frame lock %llu at flip %llu (window %d)", (unsigned long long)m_FrameLocks, (unsigned long long)m_FlipCount, m_SelectedWindow );
        const double before = m_HitchSyncMs;
        struct Max { Driver & d; const double & ms; double before; ~Max() { d.m_FrameReadMax = std::max( d.m_FrameReadMax, ms - before ); } };
        Max max{ *this, m_HitchSyncMs, before }; // destroyed after the clock has added this call's time
        HitchClock clock( m_HitchSyncMs );
        if (!m_Frame || !m_Staging || m_SelectedWindow == 0 || m_SelectedWindow == 3 || m_SelectedWindow == 5)
        {
            Trace( "lockwindow refused, window %d", m_SelectedWindow );
            return nullptr;
        }

        Flush();

        if (m_Locked)
        {
            Trace( "lockwindow while locked" );
            return &m_Lock;
        }

        Trace( "lockwindow window %d bits %d", m_SelectedWindow, m_FrameBits );

        // dx7z preserves the surface selected at lock time independently of
        // subsequent THRASH_window calls (60001514, 60001839). It also tells
        // the host when CPU access begins and ends through callback slot 5.
        m_LockFront = IsFrontSelected();
        if (m_Callbacks[5] != 0)
            reinterpret_cast<void( __stdcall * )(int)>(m_Callbacks[5])( 1 );

        if (IsDirect())
        {
            m_Context->CopyResource( m_Staging.Get(), m_Frame.Get() );
        }
        else
        {
            DownsampleFrame( IsFrontSelected() );
            m_Context->CopyResource( m_Staging.Get(), m_GameFrame.Get() );
        }

        D3D11_MAPPED_SUBRESOURCE mapped = {};
        if (FAILED( m_Context->Map( m_Staging.Get(), 0, D3D11_MAP_READ_WRITE, 0, &mapped ) ))
        {
            if (m_Callbacks[5] != 0)
                reinterpret_cast<void( __stdcall * )(int)>(m_Callbacks[5])( 0 );
            return nullptr;
        }

        m_LockMapped = mapped.pData;
        m_LockMappedPitch = mapped.RowPitch;

        if (m_FrameBits == 16)
        {
            const std::uint32_t pitch = static_cast<std::uint32_t>(m_Width) * 2;
            m_LockPixels.resize( static_cast<std::size_t>(pitch) * static_cast<std::size_t>(m_Height) );
            ToRgb565( static_cast<const std::uint8_t *>(mapped.pData), mapped.RowPitch, m_LockPixels.data(), pitch, m_Width, m_Height );
            m_Lock.m_Bits = m_LockPixels.data();
            m_Lock.m_Pitch = static_cast<std::int32_t>(pitch);
            m_Lock.m_Format = formats::RGB565;
        }
        else
        {
            m_Lock.m_Bits = mapped.pData;
            m_Lock.m_Pitch = static_cast<std::int32_t>(mapped.RowPitch);
            m_Lock.m_Format = formats::ARGB8888;
        }

        m_Lock.m_Width = m_Width;
        m_Lock.m_Height = m_Height;
        m_Locked = true;

        // Kept to find out on unlock whether the game wrote anything.
        const auto * bits = static_cast<const std::uint8_t *>(m_Lock.m_Bits);
        m_LockSnapshot.assign( bits, bits + static_cast<std::size_t>(m_Lock.m_Pitch) * static_cast<std::size_t>(m_Height) );
        return &m_Lock;
    }


    int Driver::UnlockWindow(
        LockInfo *
    )
    {
        if (!m_Locked)
        {
            return 1;
        }

        m_Locked = false;

        const std::size_t size = static_cast<std::size_t>(m_Lock.m_Pitch) * static_cast<std::size_t>(m_Height);
        const bool written = m_LockSnapshot.size() != size || std::memcmp( m_LockSnapshot.data(), m_Lock.m_Bits, size ) != 0;
        Trace( "unlockwindow written %d", written ? 1 : 0 );

        if (written && m_FrameBits == 16)
        {
            FromRgb565( m_LockPixels.data(), static_cast<std::uint32_t>(m_Lock.m_Pitch), static_cast<std::uint8_t *>(m_LockMapped), m_LockMappedPitch,
                m_Width, m_Height );
        }

        m_Context->Unmap( m_Staging.Get(), 0 );
        m_LockMapped = nullptr;

        if (!written)
        {
            if (m_Callbacks[5] != 0)
                reinterpret_cast<void( __stdcall * )(int)>(m_Callbacks[5])( 0 );
            return 1;
        }

        if (m_RenderWidth == m_Width && m_RenderHeight == m_Height && m_Samples == 1 && !m_LockFront)
        {
            m_Context->CopyResource( m_Frame.Get(), m_Staging.Get() );
        }
        else
        {
            // Scale the game image back over the frame or the front buffer.
            m_Context->CopyResource( m_Upload.Get(), m_Staging.Get() );
            const float destination[4] = { 0, 0, static_cast<float>(m_RenderWidth), static_cast<float>(m_RenderHeight) };
            const float source[4] = { 0, 0, 1, 1 };
            const bool front = m_LockFront;
            // CPU framebuffer pixels are authoritative. Linear upsampling
            // mixes each pixel with its neighbours before ReadRect downsamples
            // it again, breaking even integer-scale write/read roundtrips.
            Blit( m_UploadView.Get(), front ? m_FrontTarget.Get() : m_FrameView.Get(), m_RenderWidth, m_RenderHeight, destination, source, 1.0f,
                m_PointSampler.Get() );

            if (front)
            {
                PresentFront();
            }
        }

        if (m_Callbacks[5] != 0)
            reinterpret_cast<void( __stdcall * )(int)>(m_Callbacks[5])( 0 );
        return 1;
    }


    int Driver::ReadRect(
        int x,
        int y,
        int width,
        int height,
        void * out,
        bool exact
    )
    {
        Trace( "readrect %d %d %d %d", x, y, width, height );
        ++m_HitchSyncs; ++m_FrameReads;
        if (m_FrameReadLastFlip != m_FlipCount) { m_FrameReadLastFlip = m_FlipCount; ++m_FrameReadFlips; }
        if (m_FrameReads <= 10) Log( "frame read %llu at flip %llu: %d,%d %dx%d", (unsigned long long)m_FrameReads, (unsigned long long)m_FlipCount, x, y, width, height );
        const double before = m_HitchSyncMs;
        struct Max { Driver & d; const double & ms; double before; ~Max() { d.m_FrameReadMax = std::max( d.m_FrameReadMax, ms - before ); } };
        Max max{ *this, m_HitchSyncMs, before }; // destroyed after the clock has added this call's time
        HitchClock clock( m_HitchSyncMs );

        if (!m_Frame || out == nullptr || width <= 0 || height <= 0)
        {
            return 0;
        }

        Flush();

        if (m_Locked)
        {
            UnlockWindow( nullptr );
        }

        const int x0 = std::clamp( x, 0, m_Width );
        const int y0 = std::clamp( y, 0, m_Height );
        const int x1 = std::clamp( x + width, 0, m_Width );
        const int y1 = std::clamp( y + height, 0, m_Height );

        const std::size_t pixel = m_FrameBits == 16 ? 2 : 4;
        std::memset( out, 0, static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * pixel );

        if (x1 <= x0 || y1 <= y0)
        {
            return 1;
        }

        ID3D11Texture2D * source_texture = m_Frame.Get();

        if (!IsDirect())
        {
            DownsampleFrame( IsFrontSelected() );
            source_texture = m_GameFrame.Get();
        }

        D3D11_BOX box = { static_cast<UINT>(x0), static_cast<UINT>(y0), 0, static_cast<UINT>(x1), static_cast<UINT>(y1), 1 };
        if (m_ConfigAsyncReads && !exact && x0 == x && y0 == y && x1 == x + width && y1 == y + height && width * height <= 32 * 32 &&
            ReadRectAsync( source_texture, box, width, height, static_cast<std::uint8_t *>(out), pixel ))
            return 1;
        m_Context->CopySubresourceRegion( m_Staging.Get(), 0, static_cast<UINT>(x0), static_cast<UINT>(y0), 0, source_texture, 0, &box );
        D3D11_MAPPED_SUBRESOURCE mapped = {};

        if (FAILED( m_Context->Map( m_Staging.Get(), 0, D3D11_MAP_READ, 0, &mapped ) ))
        {
            return 0;
        }

        auto * destination = static_cast<std::uint8_t *>(out);

        for (int row = y0; row < y1; ++row)
        {
            const auto * source = static_cast<const std::uint8_t *>( mapped.pData ) + static_cast<std::size_t>( row ) * mapped.RowPitch +
                static_cast<std::size_t>( x0 ) * 4;
            auto * line = destination + (static_cast<std::size_t>( row - y ) * static_cast<std::size_t>( width ) + static_cast<std::size_t>( x0 - x )) * pixel;

            if (pixel == 2)
            {
                ToRgb565( source, 0, line, 0, x1 - x0, 1 );
            }
            else
            {
                std::memcpy( line, source, static_cast<std::size_t>(x1 - x0) * 4 );
            }
        }

        m_Context->Unmap( m_Staging.Get(), 0 );
        return 1;
    }


    bool Driver::ReadRectAsync( ID3D11Texture2D * source, const D3D11_BOX & box, int width, int height, std::uint8_t * out, std::size_t pixel )
    {
        // The game reads a 4x4 block at the sun every frame (glare): mapping its copy at once waited for all queued
        // GPU work, the VR eyes included (up to 20-45 ms in the headset). This frame's block is queued and the newest
        // earlier copy that has finished is returned, a frame or two old: the glare follows the sun a little late.
        D3D11_TEXTURE2D_DESC sd = {};
        source->GetDesc( &sd );
        AsyncRead & slot = m_AsyncReads[(m_AsyncSerial + 1) % 4];
        if (!slot.texture || slot.format != sd.Format)
        {
            D3D11_TEXTURE2D_DESC desc = {};
            desc.Width = desc.Height = 32; desc.MipLevels = desc.ArraySize = 1; desc.Format = sd.Format; desc.SampleDesc.Count = 1;
            desc.Usage = D3D11_USAGE_STAGING; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            slot = {};
            if (FAILED( m_Device->CreateTexture2D( &desc, nullptr, slot.texture.Put() ) )) { ++m_AsyncFallbacks; return false; }
            slot.format = sd.Format;
        }
        m_Context->CopySubresourceRegion( slot.texture.Get(), 0, 0, 0, 0, source, 0, &box );
        slot.width = width; slot.height = height; slot.serial = ++m_AsyncSerial; slot.pending = true;
        for (std::uint64_t s = m_AsyncSerial - 1; s >= 1 && s + 4 > m_AsyncSerial; --s)
        {
            AsyncRead & r = m_AsyncReads[s % 4];
            if (!r.pending || r.serial != s) continue;
            D3D11_MAPPED_SUBRESOURCE mapped = {};
            const HRESULT hr = m_Context->Map( r.texture.Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped );
            if (hr == DXGI_ERROR_WAS_STILL_DRAWING) continue;
            if (FAILED( hr )) { r.pending = false; continue; }
            m_AsyncLast.resize( std::size_t( r.width ) * std::size_t( r.height ) * 4 );
            for (int row = 0; row < r.height; ++row)
                std::memcpy( m_AsyncLast.data() + std::size_t( row ) * std::size_t( r.width ) * 4, static_cast<const std::uint8_t *>( mapped.pData ) + std::size_t( row ) * mapped.RowPitch, std::size_t( r.width ) * 4 );
            m_Context->Unmap( r.texture.Get(), 0 );
            m_AsyncLastWidth = r.width; m_AsyncLastHeight = r.height;
            for (auto & o : m_AsyncReads) if (o.serial <= s) o.pending = false; // older copies are stale now
            break;
        }
        if (m_AsyncLastWidth != width || m_AsyncLastHeight != height) { ++m_AsyncFallbacks; return false; } // the first read of a size
        for (int row = 0; row < height; ++row)
        {
            const std::uint8_t * line = m_AsyncLast.data() + std::size_t( row ) * std::size_t( width ) * 4;
            std::uint8_t * to = out + std::size_t( row ) * std::size_t( width ) * pixel;
            if (pixel == 2) ToRgb565( line, 0, to, 0, width, 1 );
            else std::memcpy( to, line, std::size_t( width ) * 4 );
        }
        ++m_AsyncServed;
        return true;
    }

    int Driver::WriteRect(
        int x,
        int y,
        int width,
        int height,
        const void * in
    )
    {
        Trace( "writerect %d %d %d %d", x, y, width, height );

        if (!m_Frame || in == nullptr || width <= 0 || height <= 0)
        {
            return 0;
        }

        Flush();

        if (m_Locked)
        {
            UnlockWindow( nullptr );
        }

        if (x < 0 || y < 0 || x + width > m_Width || y + height > m_Height)
        {
            return 0;
        }

        std::vector<std::uint8_t> converted;

        if (m_FrameBits == 16)
        {
            converted.resize( static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4 );
            FromRgb565( static_cast<const std::uint8_t *>(in), static_cast<std::uint32_t>(width) * 2, converted.data(), static_cast<std::uint32_t>(width) * 4,
                width, height );
            in = converted.data();
        }

        D3D11_BOX box = { static_cast<UINT>(x), static_cast<UINT>(y), 0, static_cast<UINT>(x + width), static_cast<UINT>(y + height), 1 };

        if (IsDirect())
        {
            m_Context->UpdateSubresource( m_Frame.Get(), 0, &box, in, static_cast<UINT>(width) * 4, 0 );
            return 1;
        }

        m_Context->UpdateSubresource( m_Upload.Get(), 0, &box, in, static_cast<UINT>(width) * 4, 0 );

        const float destination[4] = { static_cast<float>(x) * m_ScaleX, static_cast<float>(y) * m_ScaleY, static_cast<float>(width) * m_ScaleX,
            static_cast<float>(height) * m_ScaleY };
        const float source[4] = { static_cast<float>(x) / static_cast<float>(m_Width), static_cast<float>(y) / static_cast<float>(m_Height),
            static_cast<float>(width) / static_cast<float>(m_Width), static_cast<float>(height) / static_cast<float>(m_Height) };

        const bool front = IsFrontSelected();
        Blit( m_UploadView.Get(), front ? m_FrontTarget.Get() : m_FrameView.Get(), m_RenderWidth, m_RenderHeight, destination, source, 1.0f,
            m_PointSampler.Get() );

        if (front)
        {
            PresentFront();
        }

        return 1;
    }

    // Textures.

    Texture * Driver::TextureAlloc(
        int width,
        int height,
        int format,
        int,
        int mips
    )
    {
        ++m_HitchTexAllocs;
        if (!m_Device || width <= 0 || height <= 0)
            return nullptr;

        auto texture = std::make_unique<Texture>();
        texture->m_CaptureIdentity = nfmcollector::nextTextureIdentity();
        texture->m_Width = width;
        texture->m_Height = height;
        texture->m_Format = format & 0xFF;
        texture->m_Stage = mips > 0 && (static_cast<std::uint32_t>(mips) & 0xFFFF0000u) == 0x10000u ? 1 : 0;
        texture->m_Levels = mips > 0 ? static_cast<int>(static_cast<std::uint32_t>(mips) & 0xFFFFu) + 1 : 1;

        // Never more levels than the size allows.
        int max_levels = 1;
        for (int size = std::max( width, height ); size > 1; size >>= 1)
        {
            ++max_levels;
        }

        texture->m_Levels = std::clamp( texture->m_Levels, 1, max_levels );

        D3D11_TEXTURE2D_DESC desc = {};
        desc.Width = static_cast<UINT>(width);
        desc.Height = static_cast<UINT>(height);
        desc.MipLevels = static_cast<UINT>(texture->m_Levels);
        desc.ArraySize = 1;
        desc.Format = formats::ToDxgi( texture->m_Format );
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        if (FAILED( m_Device->CreateTexture2D( &desc, nullptr, texture->m_Texture.Put() ) ))
        {
            Log( "talloc %dx%d format %d failed", width, height, format );
            return nullptr;
        }

        if (m_ConfigForceMips && formats::IsBlockCompressed( texture->m_Format ) && texture->m_Levels > 1)
        {
            // Compressed chains are not rebuilt (ForceMipFilter): sample their top level only, as the game asked.
            D3D11_SHADER_RESOURCE_VIEW_DESC view = {};
            view.Format = desc.Format; view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; view.Texture2D.MostDetailedMip = 0; view.Texture2D.MipLevels = 1;
            m_Device->CreateShaderResourceView( texture->m_Texture.Get(), &view, texture->m_View.Put() );
        }
        else
            m_Device->CreateShaderResourceView( texture->m_Texture.Get(), nullptr, texture->m_View.Put() );

        Texture * raw = texture.get();
        m_Textures.push_back( std::move( texture ) );
        return raw;
    }


    int Driver::TextureUpdate(
        Texture * texture,
        const void * pixels,
        const std::uint32_t * palette
    )
    {
        if (!ValidHandle(reinterpret_cast<std::uintptr_t>(texture)))
            return 0;
        struct UploadTime { Driver & d; LARGE_INTEGER t0; UploadTime( Driver & d ) : d( d ) { ::QueryPerformanceCounter( &t0 ); }
            ~UploadTime() { LARGE_INTEGER t1, f; ::QueryPerformanceCounter( &t1 ); ::QueryPerformanceFrequency( &f ); d.m_HitchTexMs += double( t1.QuadPart - t0.QuadPart ) * 1000.0 / double( f.QuadPart ); } } uploadTime{ *this };
        ++m_HitchTexUploads; m_HitchTexBytes += std::uint64_t( std::max( texture->m_Width, 0 ) ) * std::uint64_t( std::max( texture->m_Height, 0 ) ) * 4;
        ReplayDeferred(); // records may sample this texture
        if (pixels == nullptr || !texture->m_Texture)
        {
            return texture != nullptr;
        }

        if (m_Bound[0] == texture || m_Bound[1] == texture)
        {
            Flush();
        }

        // Compressed images carry an 8 byte header ahead of the blocks, dx7z skips it too.
        const auto * source = static_cast<const std::uint8_t *>(pixels);

        if (formats::IsBlockCompressed( texture->m_Format ))
        {
            source += 8;
        }

        ++texture->m_CaptureRevision;
        std::vector<std::uint8_t> converted;
        int width = texture->m_Width;
        int height = texture->m_Height;

        // ForceMipFilter samples the mip chain the game itself never sampled (mip filter none): its lower levels
        // can hold placeholder data until later uploads (scrambled cars and dash before the start). So the chain
        // is rebuilt here from the top level, alpha weighted so cut-out textures keep their colours at the edges.
        if (m_ConfigForceMips && texture->m_Levels > 1 && !formats::IsBlockCompressed( texture->m_Format ))
        {
            const std::size_t pitch = formats::UploadPitch( texture->m_Format, width );
            converted.resize( pitch * static_cast<std::size_t>( std::max( height, 1 ) ) );
            formats::ConvertLevel( texture->m_Format, width, height, source, palette, converted.data() );
            DetectEnvMap( texture, converted.data(), pitch );
            m_Context->UpdateSubresource( texture->m_Texture.Get(), 0, nullptr, converted.data(), static_cast<UINT>( pitch ), 0 );
            std::vector<std::uint8_t> next;
            for (int level = 1; level < texture->m_Levels; ++level)
            {
                const int w = std::max( width / 2, 1 ), h = std::max( height / 2, 1 );
                next.assign( static_cast<std::size_t>( w ) * h * 4, 0 );
                const std::size_t inPitch = level == 1 ? pitch : static_cast<std::size_t>( width ) * 4;
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x)
                    {
                        double sum[4] = {}, weight = 0;
                        for (int dy = 0; dy < 2; ++dy)
                            for (int dx = 0; dx < 2; ++dx)
                            {
                                const std::uint8_t * s = converted.data() + static_cast<std::size_t>( std::min( y * 2 + dy, height - 1 ) ) * inPitch + static_cast<std::size_t>( std::min( x * 2 + dx, width - 1 ) ) * 4;
                                const double a = s[3] / 255.0;
                                for (int c = 0; c < 3; ++c) sum[c] += s[c] * a;
                                sum[3] += s[3]; weight += a;
                            }
                        std::uint8_t * o = next.data() + (static_cast<std::size_t>( y ) * w + x) * 4;
                        for (int c = 0; c < 3; ++c) o[c] = static_cast<std::uint8_t>( weight > 0 ? std::lround( sum[c] / weight ) : 0 );
                        o[3] = static_cast<std::uint8_t>( std::lround( sum[3] / 4 ) );
                    }
                m_Context->UpdateSubresource( texture->m_Texture.Get(), static_cast<UINT>( level ), nullptr, next.data(), static_cast<UINT>( w ) * 4, 0 );
                converted.swap( next );
                width = w; height = h;
            }
            return 1;
        }
        for (int level = 0; level < texture->m_Levels; ++level)
        {
            const std::size_t pitch = formats::UploadPitch( texture->m_Format, width );
            const std::size_t rows = formats::IsBlockCompressed( texture->m_Format ) ? static_cast<std::size_t>( (std::max( height, 1 ) + 3) / 4 )
                : static_cast<std::size_t>( std::max( height, 1 ) );
            converted.resize( pitch * rows );
            formats::ConvertLevel( texture->m_Format, width, height, source, palette, converted.data() );
            if (level == 0) DetectEnvMap( texture, converted.data(), pitch );
            m_Context->UpdateSubresource( texture->m_Texture.Get(), static_cast<UINT>( level ), nullptr, converted.data(), static_cast<UINT>( pitch ), 0 );

            source += formats::LevelSize( texture->m_Format, width, height );
            width = std::max( width / 2, 1 );
            height = std::max( height / 2, 1 );
        }
        return 1;
    }


    int Driver::TextureFree(
        Texture * texture
    )
    {
        ReplayDeferred();
        const auto it = std::find_if( m_Textures.begin(), m_Textures.end(), [texture] ( const auto & entry )
        {
            return entry.get() == texture;
        } );

        if (it == m_Textures.end())
            return 0;

        Flush();

        for (auto & bound : m_Bound)
        {
            if (bound == texture)
            {
                bound = nullptr;
            }
        }

        (*it)->m_Magic = 0;
        m_Textures.erase( it );
        return 1;
    }


    int Driver::TextureReset()
    {
        ReplayDeferred();
        Flush();
        m_Bound.fill( nullptr );

        for (auto & texture : m_Textures)
        {
            texture->m_Magic = 0;
        }

        m_Textures.clear();

        // dx7z counts resets in state 37 and unbinds stage 0.
        StoreState( 0x37, static_cast<std::uint32_t>(GetState( 0x37 ) + 1) );
        SetTexture( 0 );
        return 1;
    }


    bool Driver::ValidHandle(std::uintptr_t handle) const
    {
        const auto * texture = reinterpret_cast<const Texture *>(handle);
        const auto found = std::find_if(m_Textures.begin(),m_Textures.end(),[texture](const auto & owned){return owned.get()==texture;});
        return found != m_Textures.end() && (*found)->m_Magic == 0x58544433;
    }

    bool Driver::ObserveTexture(std::uint32_t handle,nfw_backend::Texture & out) const
    {
        out = {}; out.handle=handle;
        if (!m_ObservationThread || ::GetCurrentThreadId()!=m_ObservationThread)
        { out.status=nfw_backend::WrongThread; return false; }
        if (!ValidHandle(handle)) { out.status=nfw_backend::InvalidHandle; return false; }
        // ValidHandle checks the owning registry before dereferencing this value.
        const auto * t=reinterpret_cast<const Texture *>(static_cast<std::uintptr_t>(handle));
        out.identity=t->m_CaptureIdentity;out.revision=t->m_CaptureRevision;
        out.width=t->m_Width;out.height=t->m_Height;out.format=t->m_Format;
        out.levels=t->m_Levels;out.stage=t->m_Stage;
        out.hasResource=bool(t->m_Texture);out.hasView=bool(t->m_View);
        static_assert(sizeof(D3D11_TEXTURE2D_DESC)==sizeof(out.resourceDesc));
        static_assert(sizeof(D3D11_SHADER_RESOURCE_VIEW_DESC)==sizeof(out.viewDesc));
        if(t->m_Texture){D3D11_TEXTURE2D_DESC d{};t->m_Texture->GetDesc(&d);std::memcpy(out.resourceDesc,&d,sizeof(d));}
        if(t->m_View){D3D11_SHADER_RESOURCE_VIEW_DESC d{};t->m_View->GetDesc(&d);std::memcpy(out.viewDesc,&d,sizeof(d));}
        out.status=nfw_backend::Ok;return true;
    }

    bool Driver::RetainTexture(std::uint32_t handle,std::uint64_t identity,std::uint64_t revision,nfw_backend::Texture & out)
    {
        if(!ObserveTexture(handle,out))return false;
        if(out.identity!=identity||out.revision!=revision){out.status=nfw_backend::GenerationMismatch;return false;}
        const auto * t=reinterpret_cast<const Texture *>(static_cast<std::uintptr_t>(handle));
        if(!out.hasResource||!out.hasView||!m_NativeCapture.retainTexture(t->m_Texture.Get(),{identity,revision}))
        {out.status=nfw_backend::NotCapturing;return false;}
        return true;
    }

    bool Driver::ObserveCPU(nfw_backend::Snapshot & out) const
    {
        out={};out.thread=::GetCurrentThreadId();out.ownerThread=m_ObservationThread;
        if (!m_ObservationThread || out.thread!=m_ObservationThread)
        {out.status=nfw_backend::WrongThread;return false;}
        if (!m_Device || !m_Context) {out.status=nfw_backend::NoDevice;return false;}
        out.flip=m_FlipCount;out.totalGroups=static_cast<std::uint32_t>(m_StateStore.size());
        if (out.totalGroups>nfw_backend::MaxGroups) {out.status=nfw_backend::Overflow;return false;}
        for (const auto & [id,values]:m_StateStore) {
            auto & g=out.groups[out.groupCount++];g.id=id;
            std::copy(values.begin(),values.end(),g.values);
        }
        std::sort(out.groups,out.groups+out.groupCount,[](const auto&a,const auto&b){return a.id<b.id;});
        std::copy(m_D3D.m_Render.begin(),m_D3D.m_Render.end(),out.render);
        for (unsigned s=0;s<2;++s) {
            std::copy(m_D3D.m_Stage[s].begin(),m_D3D.m_Stage[s].end(),out.stages[s]);
            if(m_Bound[s])ObserveTexture(static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(m_Bound[s])),out.bound[s]);
        }
        out.width=m_Width;out.height=m_Height;out.renderWidth=m_RenderWidth;out.renderHeight=m_RenderHeight;
        out.selectedWindow=m_SelectedWindow;out.samples=m_Samples;
        out.batchVertices=static_cast<std::uint32_t>(m_BatchVertices.size());
        out.batchIndices=static_cast<std::uint32_t>(m_BatchIndices.size());out.primitive=static_cast<std::uint32_t>(m_BatchPrimitive);
        out.depthBias=m_DepthBias;out.scaleX=m_ScaleX;out.scaleY=m_ScaleY;
        out.whiteDiffuse=m_WhiteDiffuse;out.twoUV=m_TwoUvSets;out.fogTableActive=m_FogTableActive;out.anisotropy=m_ConfigAnisotropy;
        out.clip[0]=m_Clip.left;out.clip[1]=m_Clip.top;out.clip[2]=m_Clip.right;out.clip[3]=m_Clip.bottom;
        const auto scaled=ScaledClip();out.scaledClip[0]=scaled.left;out.scaledClip[1]=scaled.top;out.scaledClip[2]=scaled.right;out.scaledClip[3]=scaled.bottom;
        std::copy(m_FogTable.begin(),m_FogTable.end(),out.fog);
        out.status=nfw_backend::Ok;return true;
    }

    std::uint32_t Driver::NativeConfigure(const nfs5_live::Config& c){return m_LiveNative.configure(c);}
    std::uint32_t Driver::NativeLocate(nfs5_live::Owner&o){nfw_backend::Snapshot s;if(!ObserveCPU(s))return nfs5_live::WrongThread;return m_LiveNative.locate(o,m_Device.Get(),m_Context.Get(),s);}
    std::uint32_t Driver::NativeRecenter(){m_MirrorPlaneLocked=false;return m_LiveNative.recenter();}
    std::uint32_t Driver::NativeStopXR(){m_HudCorner=0;return m_LiveNative.stopXR();}
    std::uint32_t Driver::NativeSnapshot(){if(m_ConfigTlEyes&&!m_TlDump)m_TlDump=1;m_SnapshotLeft=m_SnapshotFrames>1?m_SnapshotFrames-1:0;return m_LiveNative.requestSnapshot();}
    std::uint32_t Driver::NativePresentation(std::uint32_t domain,std::uint64_t serial){m_HudCorner=0;m_PresentationHud=domain==1;return m_LiveNative.presentationDomain(domain,serial);}
    std::uint32_t Driver::NativeBegin(const nfs5_live::Owner&o){nfw_backend::Snapshot s;if(!ObserveCPU(s))return nfs5_live::WrongThread;const std::uint32_t r=m_LiveNative.begin(o,m_Device.Get(),m_Context.Get(),s);
        static unsigned logged=0;if(r!=nfs5_live::Ok&&r!=nfs5_live::Disabled&&logged<8){++logged;Log("Owner begin rejected: status %u",r);}return r;}
    std::uint32_t Driver::NativeBind(const nfs5_live::Owner&o){return m_LiveNative.bind(o);}
    std::uint32_t Driver::NativeAppend(const nfs5_live::Command&c){nfw_backend::Snapshot s;if(!ObserveCPU(s))return nfs5_live::WrongThread;ID3D11Texture2D*t[2]{};for(unsigned i=0;i<2;++i)if(m_Bound[i])t[i]=m_Bound[i]->m_Texture.Get();return m_LiveNative.append(c,s,t);}
    std::uint32_t Driver::NativeEnd(const nfs5_live::Owner&o){return m_LiveNative.end(o);}
    std::uint32_t Driver::NativeAbort(std::uint64_t session,std::uint64_t owner){return m_LiveNative.abort(session,owner);}
    nfs5_live::Counters Driver::NativeCounters()const{return m_LiveNative.counters();}
    bool Driver::ReadGameCamera( GameCamera & out )
    {
        out = {};
        std::uint32_t context = 0, eagl = 0;
        if (!fast_read::copy( &context, 0x69e0d4, 4 ) || !context) { ++m_TlNoContext; return false; }
        if (!fast_read::copy( &eagl, context, 4 ) || !eagl) { ++m_TlNoEagl; return false; }
        if (
            !fast_read::copy( out.projection, eagl + 0x148, sizeof( out.projection ) ) ||
            !fast_read::copy( out.viewport, eagl + 0x1d8, sizeof( out.viewport ) ))
            return false;
        out.eagl = eagl;
        out.valid = true;
        return true;
    }

    // Same admission and pinhole as source_camera.hpp (validated against captured TL):
    // diagonal perspective with p10=-1, viewport (w, h, x, y), executable TL bias +0.01.
    // Orthographic (HUD/2D) and inset viewports (rear-view mirror) stay desktop-only.
    bool Driver::TlPinhole( const GameCamera & camera, float pinhole[4] )
    {
        const float * p = camera.projection;
        const float * v = camera.viewport;
        for (unsigned i : {1u, 2u, 3u, 4u, 6u, 7u, 11u, 12u, 13u})
            if (p[i] != 0) { ++m_TlOrtho; LogOrthoCamera( camera ); return false; }
        if (p[15] != 1 || p[0] <= 0 || p[5] >= 0 || p[10] != -1 || p[14] != 0) { ++m_TlOrtho; LogOrthoCamera( camera ); return false; }
        if (!(v[0] >= 0.9f * float(m_Width)) || !(v[1] >= 0.9f * float(m_Height))) { ++m_TlInset; return false; }
        const double pin[4] = {v[0] * .5 * p[0], -v[1] * .5 * p[5], v[2] + v[0] * .5 * (1 - p[8]) + .01, v[3] + v[1] * .5 * (1 - p[9]) + .01};
        for (unsigned i = 0; i < 4; ++i)
        {
            if (!std::isfinite( pin[i] ) || std::abs( pin[i] ) > 1e8 || (i < 2 && pin[i] < 1e-4)) { ++m_TlOrtho; return false; }
            pinhole[i] = static_cast<float>(pin[i]);
        }
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            Log( "TL camera: game %dx%d viewport %.2f %.2f %.2f %.2f pinhole %.3f %.3f %.3f %.3f", m_Width, m_Height,
                v[0], v[1], v[2], v[3], pinhole[0], pinhole[1], pinhole[2], pinhole[3] );
        }
        return true;
    }

    void Driver::NoteFlashBatch( UINT index_count, unsigned kind )
    {
        // Keyed by the flip the consumer will report: the counter advances in Flip before the consumer's flip.
        const std::uint64_t flip = m_FlipCount + 1;
        auto & f = m_FlashFlips[flip % FlashFlips];
        if (f.flip != flip) { f = FlashFlip{}; f.flip = flip; }
        ++f.blended;
        const std::size_t vertices = m_BatchVertices.size();
        if (!vertices || index_count < 3 || index_count > m_BatchIndices.size() || m_Width <= 0 || m_Height <= 0) return;
        FlashBatch b;
        double area = 0;
        for (UINT t = 0; t + 2 < index_count; t += 3)
        {
            const std::uint16_t * ix = &m_BatchIndices[t];
            if (ix[0] >= vertices || ix[1] >= vertices || ix[2] >= vertices) continue;
            const auto & a = m_BatchVertices[ix[0]], & c = m_BatchVertices[ix[1]], & d = m_BatchVertices[ix[2]];
            area += 0.5 * std::abs( double( c.m_X - a.m_X ) * ( d.m_Y - a.m_Y ) - double( d.m_X - a.m_X ) * ( c.m_Y - a.m_Y ) );
            ++b.tris;
        }
        b.cover = float( area / ( double( m_Width ) * m_Height ) );
        if (f.count == FlashKeep && b.cover <= f.batches[FlashKeep - 1].cover) return;
        b.rhwMin = b.zMin = 1e30f; b.rhwMax = b.zMax = -1e30f;
        double sum[4] = {}, spec[4] = {};
        for (const auto & v : m_BatchVertices)
        {
            b.rhwMin = std::min( b.rhwMin, v.m_Rhw ); b.rhwMax = std::max( b.rhwMax, v.m_Rhw ); b.zMin = std::min( b.zMin, v.m_Z ); b.zMax = std::max( b.zMax, v.m_Z );
            for (int k = 0; k < 4; ++k) { sum[k] += ( v.m_Diffuse >> ( 8 * k ) ) & 0xff; spec[k] += ( v.m_Specular >> ( 8 * k ) ) & 0xff; }
        }
        for (int k = 0; k < 4; ++k) { b.diffuse |= std::uint32_t( sum[k] / vertices + 0.5 ) << ( 8 * k ); b.specular |= std::uint32_t( spec[k] / vertices + 0.5 ) << ( 8 * k ); }
        b.verts = std::uint32_t( vertices );
        if (m_Bound[0]) { b.texW = m_Bound[0]->m_Width; b.texH = m_Bound[0]->m_Height; b.tex = std::uint32_t( reinterpret_cast<std::uintptr_t>( m_Bound[0] ) ); }
        const auto & render = m_D3D.m_Render;
        b.src = render[rs::SRCBLEND]; b.dst = render[rs::DESTBLEND]; b.zfunc = render[rs::ZENABLE] ? render[rs::ZFUNC] : 0; b.zwrite = render[rs::ZWRITEENABLE]; b.kind = kind;
        unsigned at = f.count < FlashKeep ? f.count++ : FlashKeep - 1;
        while (at > 0 && f.batches[at - 1].cover < b.cover) { f.batches[at] = f.batches[at - 1]; --at; }
        f.batches[at] = b;
    }

    void Driver::LogFlash( std::uint64_t flip )
    {
        // The flip that flashed and its neighbours: the blended eye batches that covered most of the screen.
        Log( "red flash at flip %llu (flips %llu..%llu below; cover = screen areas of the batch's triangles over the screen; kind 1 background 2 decal 4 overlay 8 beam 16 reflection 32 nudged)",
            (unsigned long long)flip, (unsigned long long)( flip - 3 ), (unsigned long long)( flip + 1 ) );
        for (std::uint64_t f = flip - 3; f <= flip + 1; ++f)
        {
            const auto & r = m_FlashFlips[f % FlashFlips];
            if (r.flip != f) { Log( "  flip %llu: not recorded", (unsigned long long)f ); continue; }
            Log( "  flip %llu%s: %u blended batches", (unsigned long long)f, f == flip ? " (flash)" : "", r.blended );
            for (unsigned k = 0; k < r.count; ++k)
            {
                const auto & b = r.batches[k];
                Log( "    cover %.3f tris %u verts %u tex %08X %ux%u blend %u/%u zfunc %u zwrite %u kind %u diffuse %08X specular %08X rhw %.4f..%.4f z %.5f..%.5f",
                    b.cover, b.tris, b.verts, b.tex, b.texW, b.texH, b.src, b.dst, b.zfunc, b.zwrite, b.kind, b.diffuse, b.specular, b.rhwMin, b.rhwMax, b.zMin, b.zMax );
            }
        }
    }

    bool Driver::DrawTlEyes( UINT index_count )
    {
        ProfScope prof( m_Prof[1], m_ConfigProfile );
        HitchClock clock( m_HitchEyeMs );
        if (m_LiveNative.hudActive()) { ++m_TlHud; return false; }
        // World TL is submitted after its program returned, so the context camera read at
        // BeginBatch is unrelated to the transform that produced these vertices. During an
        // owned Main the main-camera pinhole is authoritative (the mirror pass clears it).
        if (m_TlCameraTable == 1) RecordTlCamera( index_count );
        if (!m_FramePinholeValid) { ++m_TlNoCamera; return false; }
        float pinhole[4];
        std::memcpy( pinhole, m_FramePinhole, sizeof( pinhole ) );
        if (!m_BatchCamera.valid) ++m_TlFrameFallback;
        else if (!TlPinhole( m_BatchCamera, pinhole )) std::memcpy( pinhole, m_FramePinhole, sizeof( pinhole ) );
        // Decal nudge: a batch whose every vertex sits the same dz off the main depth mapping
        // (z = dc + e0*rhw + bias) was pulled toward the camera on purpose (car shadow grid,
        // skid marks); batches from another mapping (car body near plane) vary and get none.
        const float nudge = m_FrameDepthValid ? BatchNudge( m_FrameDepth[0], m_FrameDepth[1] ) : 0.0f;
        if (m_ConfigCarMirrorCheck) TrackMirrorGlass();
        if (m_ConfigDashGauges) TrackDashGauges();
        if (m_ConfigDashGauges || m_ConfigHideHands) index_count = HideDashNeedles( index_count ); // eye draws only; RestoreDashIndices below
        const auto & render = m_D3D.m_Render;
        // The sun sprite sits at rhw 1 (one unit away) and dome vertices behind the camera have
        // negative rhw: reprojected by depth they would float just in front of the eyes.
        const bool background = m_ConfigSkyInfinity && !m_MainDepthWritten && render[rs::ZFUNC] == 8 && render[rs::ZWRITEENABLE] == 0;
        // Offset-less blended overlays tested LESSEQUAL without writing depth (decals): see the shader's g_EyeMode.w.
        const bool decalLike = nudge == 0.0f && !background && render[rs::ALPHABLENDENABLE] && !render[rs::ZWRITEENABLE] && render[rs::ZENABLE] && render[rs::ZFUNC] == 4 && m_TestDecal != 1;
        // Two-pass scenery (trees, tree walls, fences): the game draws the same triangles twice, first blended without
        // writing depth (the soft edge), then again writing depth. The first pass has a decal's states but is none:
        // pulled towards the eye (18 m at 300 m) it covered what stands that close in front of it (houses before a
        // wood showed with a part missing until one came near). The batch before this one loses its pull when this
        // one draws its triangles again, vertex for vertex, with depth write. ([Test] `set decal 2`: all pulled.)
        if (m_DecalTwin.valid)
        {
            m_DecalTwin.valid = false;
            if (render[rs::ZWRITEENABLE] && render[rs::ZENABLE] && m_TestDecal != 2 && m_DecalTwin.queued == m_EyeQueue.size() && m_DecalTwin.indices == index_count
                && m_DecalTwin.texture == static_cast<const void *>( m_Bound[0] ) && m_DecalTwin.points.size() == m_BatchVertices.size() * 3)
            {
                bool same = true;
                const float * p = m_DecalTwin.points.data();
                for (const auto & v : m_BatchVertices) { if (p[0] != v.m_X || p[1] != v.m_Y || p[2] != v.m_Rhw) { same = false; break; } p += 3; }
                if (same)
                {
                    for (unsigned index = 0; index < 2; ++index)
                        if ((std::size_t( m_DecalTwin.slot[index] ) + 1) * 256 <= m_EyeBlocks.size())
                            reinterpret_cast<vr_dx11::EyeConstants *>( m_EyeBlocks.data() + std::size_t( m_DecalTwin.slot[index] ) * 256 )->mode[3] = 0;
                    ++m_DecalTwins;
                }
            }
        }
        const bool reversed = m_LiveNative.reversedDepth() && m_DepthApplied;
        ID3D11DepthStencilState * const reversedState = reversed ? ReversedDepthState() : nullptr;
        // The headlight beam (453CA0): the lit facade or road drawn again over itself, pulled one step of the game's z
        // nearer in the eyes (SceneVS). It tests depth as before but writes none: written, that pulled depth (metres at
        // 50 m) hid the game's lit windows drawn later on the same facade at its own depth (Monte Carlo 1, ~50 m ahead:
        // windows dark with the headlights on, lit with them off). The facade under it wrote the depth already.
        const bool beam = m_FrameDepthValid && BeamBatch( m_FrameDepth[0], m_FrameDepth[1] );
        ID3D11DepthStencilState * const eyeDepth = beam ? NoDepthWrite( reversed ? reversedState : m_DepthApplied ) : reversed ? reversedState : m_DepthApplied;
        if (reversedState || beam) m_Context->OMSetDepthStencilState( eyeDepth, m_StencilRefApplied );
        const bool overlay = nudge == 0.0f && !background && render[rs::ALPHABLENDENABLE] && render[rs::ZWRITEENABLE] && render[rs::ZENABLE] && render[rs::ZFUNC] == 4;
        ID3D11RasterizerState * const eyeRaster = overlay ? OverlayRaster( reversed ) : m_RasterApplied;
        const bool capture = m_ConfigDynReflect && m_CubeGs && m_EnvCaptureValid && EnsureEnvCubes();
        const bool envUse = capture && !background && m_Bound[0] && m_Bound[0]->m_EnvMap && BeginEnvFrame();
        if (render[rs::ALPHABLENDENABLE]) NoteFlashBatch( index_count, (background ? 1u : 0u) | (decalLike ? 2u : 0u) | (overlay ? 4u : 0u) | (beam ? 8u : 0u) | (envUse ? 16u : 0u) | (nudge != 0.0f ? 32u : 0u) );
        if (m_ConfigDeferEyes && !m_DashIndicesBound && DeferInit())
        {
            // Record: both eyes' constants now (the eyes' poses are this frame's), the draws at the replay.
            DeferredDraw d = {};
            d.count = index_count; d.start = m_BatchStartIndex; d.base = INT( m_BatchBaseVertex );
            d.blend = m_BlendApplied; d.raster = eyeRaster; d.stencilRef = m_StencilRefApplied;
            d.depth = eyeDepth;
            ID3D11ShaderResourceView * views[2] = {}; ID3D11SamplerState * samplers[2] = {};
            for (int stage = 0; stage < 2; ++stage) { if (m_Bound[stage]) views[stage] = m_Bound[stage]->m_View.Get(); samplers[stage] = GetSampler( stage ); }
            std::memcpy( d.views, views, sizeof( views ) ); std::memcpy( d.samplers, samplers, sizeof( samplers ) );
            d.env = envUse;
            // Both eyes first: without them nothing is recorded (blocks pushed for a draw that is never queued were
            // never cleared, as no replay follows while nothing is queued, and grew until the allocation failed: the
            // LAN lobby crash), and new targets replay the queue before this draw's blocks go in.
            nfs5_live::Consumer::TlEye eyes[2];
            bool ok = true;
            for (unsigned index = 0; index < 2 && ok; ++index)
            {
                if (!m_LiveNative.tlEye( index, eyes[index] )) { ok = false; break; }
                const float * c = eyes[index].eye->clipFromEye;
                if (c[1] || c[3] || c[4] || c[7] || c[8] || c[9] || c[12] || c[13] || c[14] != 1 || c[15]) ok = false;
            }
            if (!ok)
            {
                ++m_TlNoEye;
                if (reversed || beam) m_Context->OMSetDepthStencilState( m_DepthApplied, m_StencilRefApplied );
                return false;
            }
            for (unsigned index = 0; index < 2; ++index)
                if (m_DeferEyesValid && (m_DeferEyes[index].rtv != eyes[index].rtv || m_DeferEyes[index].dsv != eyes[index].dsv)) { ReplayDeferred(); break; } // new targets
            d.drawSlot = PushBlock( m_DrawBlocks, &m_CapturedConstants, sizeof( DrawConstants ) );
            const float shadowPull = background ? 0.0f : ShadowLift( pinhole, m_ShadowLiftM );
            for (unsigned index = 0; index < 2; ++index)
            {
                const auto & eye = eyes[index];
                const float * c = eye.eye->clipFromEye;
                m_DeferEyes[index] = eye;
                vr_dx11::EyeConstants constants{};
                std::memcpy( constants.source, pinhole, sizeof( constants.source ) );
                for (unsigned row = 0; row < 3; ++row)
                    for (unsigned column = 0; column < 4; ++column)
                        constants.eyeFromSource[row][column] = eye.eye->eyeFromSource[row * 4 + column];
                constants.projection[0] = c[0]; constants.projection[1] = c[5];
                constants.projection[2] = c[2]; constants.projection[3] = c[6];
                constants.depth[0] = reversed ? 1 - c[10] : c[10]; constants.depth[1] = reversed ? -c[11] : c[11];
                constants.depth[2] = eye.eye->nearZ; constants.depth[3] = eye.eye->farZ;
                constants.mode[0] = 1; constants.mode[2] = background ? 1 : 0; constants.mode[3] = decalLike ? 1 : 0;
                if (shadowPull > 1.0f && !(m_ShadowSplit && index == 0)) std::memcpy( &constants.mode[3], &shadowPull, 4 );
                if (m_FrameDepthValid) { constants.mode[1] = 1; constants.sourceDepth[0] = m_FrameDepth[0]; constants.sourceDepth[1] = m_FrameDepth[1]; constants.sourceDepth[2] = m_DepthBias; constants.sourceDepth[3] = nudge * m_TestNudge; }
                d.eyeSlot[index] = PushBlock( m_EyeBlocks, &constants, sizeof( constants ) );
            }
            if (m_ShadowTrace && !background && render[rs::ALPHABLENDENABLE] && !render[rs::ZWRITEENABLE] && render[rs::ZFUNC] == 4 && (d.trace = ShadowTraceBatch( index_count, nudge )) >= 0)
                for (unsigned index = 0; index < 2; ++index)
                    for (unsigned n = 0; n < 2; ++n)
                    {
                        m_ShadowRows[std::size_t( d.trace )].pull = ShadowLift( pinhole, 0.05f );
                        vr_dx11::EyeConstants pulled; std::memcpy( &pulled, m_EyeBlocks.data() + std::size_t( d.eyeSlot[index] ) * 256, sizeof( pulled ) );
                        const float k = ShadowLift( pinhole, n ? 0.10f : 0.05f ); if (k > 1.0f) std::memcpy( &pulled.mode[3], &k, 4 );
                        d.traceSlot[index][n] = PushBlock( m_EyeBlocks, &pulled, sizeof( pulled ) );
                    }
            if (reversed) m_Context->OMSetDepthStencilState( m_DepthApplied, m_StencilRefApplied );
            m_DeferEyesValid = true;
            if (m_TestSamples && m_TlDump == 2) d.ordinal = m_TestEyeOrdinal + 1;
            if (const std::uint32_t ordinal = ++m_TestEyeOrdinal; !(ordinal >= m_TestSkip[0] && ordinal < m_TestSkip[1])) // the test switch: which batch covers what
            m_EyeQueue.push_back( d );
            if (decalLike && !m_EyeQueue.empty() && m_EyeQueue.back().eyeSlot[1] == d.eyeSlot[1])
            {
                ++m_DecalPulled;
                m_DecalTwin.valid = true; m_DecalTwin.queued = m_EyeQueue.size(); m_DecalTwin.indices = index_count; m_DecalTwin.texture = static_cast<const void *>( m_Bound[0] );
                m_DecalTwin.slot[0] = d.eyeSlot[0]; m_DecalTwin.slot[1] = d.eyeSlot[1];
                m_DecalTwin.points.resize( m_BatchVertices.size() * 3 );
                float * p = m_DecalTwin.points.data();
                for (const auto & v : m_BatchVertices) { p[0] = v.m_X; p[1] = v.m_Y; p[2] = v.m_Rhw; p += 3; }
            }
            if (envUse) ++m_EnvUsed;
            std::memcpy( m_MainFogColor, reinterpret_cast<const DrawConstants *>( &m_CapturedConstants )->m_FogColor, sizeof( m_MainFogColor ) ); m_MainFogValid = true;
            if (capture)
            {
                const float depth[2] = {m_FrameDepth[0], m_FrameDepth[1]};
                CaptureEnv( index_count, m_BatchStartIndex, pinhole, m_FrameDepthValid, depth, m_EnvCapture, background, decalLike, nudge, false );
            }
            ++m_TlDrawn;
            if (background) ++m_TlBackground;
            if (nudge < 0 && render[rs::ALPHABLENDENABLE] && !render[rs::ZWRITEENABLE]) ++m_DecalsFrame;
            if (m_Bound[0])
            {
                const auto & s = m_D3D.m_Stage[0];
                ++m_TlTexStats[0]; m_TlTexStats[1] += m_Bound[0]->m_Levels <= 1; m_TlTexStats[2] += s[tss::MIPFILTER] <= 1; m_TlTexStats[3] += s[tss::MINFILTER] <= 1;
            }
            if (render[rs::ZENABLE] && render[rs::ZWRITEENABLE]) m_MainDepthWritten = true;
            return true;
        }
        if (m_DashIndicesBound && (!m_EyeQueue.empty() || !m_CubeQueue.empty() || !m_SideQueue.empty()))
        {
            // Needles hidden by this batch's own index buffer: the queue goes first, then this batch as before.
            ReplayDeferred();
            ApplyPipeline();
            m_Context->IASetIndexBuffer( m_DashIndexBuffer.Get(), DXGI_FORMAT_R16_UINT, 0 );
            m_Context->IASetPrimitiveTopology( D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );
            if (reversed || beam) m_Context->OMSetDepthStencilState( eyeDepth, m_StencilRefApplied );
        }
        const int busy = BusyMark();
        if (envUse)
        {
            ID3D11Buffer * reflect = m_ReflectOn.Get();
            m_Context->VSSetConstantBuffers( 3, 1, &reflect ); m_Context->PSSetConstantBuffers( 3, 1, &reflect );
            m_Context->PSSetShader( m_ReflectPs.Get(), nullptr, 0 );
            ID3D11ShaderResourceView * cubes[7]; EnvViews( cubes );
            ID3D11SamplerState * samplers[2] = {m_EnvSampler.Get(), m_EnvPointSampler.Get()};
            m_Context->PSSetShaderResources( 2, 7, cubes ); m_Context->PSSetSamplers( 2, 2, samplers );
            ++m_EnvUsed;
        }
        bool drew = false;
        if (eyeRaster != m_RasterApplied) m_Context->RSSetState( eyeRaster );
        for (unsigned index = 0; index < 2; ++index)
        {
            nfs5_live::Consumer::TlEye eye;
            if (!m_LiveNative.tlEye( index, eye )) { ++m_TlNoEye; break; }
            const float * c = eye.eye->clipFromEye;
            if (c[1] || c[3] || c[4] || c[7] || c[8] || c[9] || c[12] || c[13] || c[14] != 1 || c[15]) { ++m_TlNoEye; break; }
            vr_dx11::EyeConstants constants{};
            std::memcpy( constants.source, pinhole, sizeof( constants.source ) );
            for (unsigned row = 0; row < 3; ++row)
                for (unsigned column = 0; column < 4; ++column)
                    constants.eyeFromSource[row][column] = eye.eye->eyeFromSource[row * 4 + column];
            constants.projection[0] = c[0]; constants.projection[1] = c[5];
            constants.projection[2] = c[2]; constants.projection[3] = c[6];
            constants.depth[0] = c[10]; constants.depth[1] = c[11];
            if (reversed) { constants.depth[0] = 1 - c[10]; constants.depth[1] = -c[11]; } // z' = 1 - z (Consumer::reversedDepth)
            constants.depth[2] = eye.eye->nearZ; constants.depth[3] = eye.eye->farZ;
            constants.mode[0] = 1;
            constants.mode[2] = background ? 1 : 0;
            constants.mode[3] = decalLike ? 1 : 0;
            if (m_FrameDepthValid)
            {
                constants.mode[1] = 1;
                constants.sourceDepth[0] = m_FrameDepth[0]; constants.sourceDepth[1] = m_FrameDepth[1]; constants.sourceDepth[2] = m_DepthBias; constants.sourceDepth[3] = nudge;
            }
            if (!m_EyeCachedValid[index] || std::memcmp( &m_EyeCached[index], &constants, sizeof( constants ) ))
            {
                m_Context->UpdateSubresource( m_EyeBuffers[index].Get(), 0, nullptr, &constants, 0, 0 );
                m_EyeCached[index] = constants; m_EyeCachedValid[index] = true;
            }
            ID3D11Buffer * eyeBuffer = m_EyeBuffers[index].Get();
            m_Context->VSSetConstantBuffers( 1, 1, &eyeBuffer );
            ID3D11RenderTargetView * target = eye.rtv;
            m_Context->OMSetRenderTargets( 1, &target, eye.dsv );
            const D3D11_VIEWPORT viewport = {0, 0, float( eye.width ), float( eye.height ), 0, 1};
            const D3D11_RECT scissor = {0, 0, LONG( eye.width ), LONG( eye.height )};
            m_Context->RSSetViewports( 1, &viewport );
            m_Context->RSSetScissorRects( 1, &scissor );
            m_Context->DrawIndexed( index_count, m_DashIndicesBound ? 0 : m_BatchStartIndex, INT( m_BatchBaseVertex ) );
            if (m_DashIndicesBound && !m_ArmGroups.empty()) DrawArms( envUse, eyeBuffer, eye.eye->eyeFromSource, eye.width, eye.height, eyeRaster );
            drew = true;
        }
        if (eyeRaster != m_RasterApplied) m_Context->RSSetState( m_RasterApplied );
        BusyDone( busy, 0 );
        if (envUse)
        {
            ID3D11Buffer * reflect = m_ReflectOff.Get();
            m_Context->VSSetConstantBuffers( 3, 1, &reflect ); m_Context->PSSetConstantBuffers( 3, 1, &reflect );
            m_Context->PSSetShader( m_ScenePs.Get(), nullptr, 0 );
            ID3D11ShaderResourceView * none[7] = {};
            m_Context->PSSetShaderResources( 2, 7, none );
        }
        if (drew) { std::memcpy( m_MainFogColor, reinterpret_cast<const DrawConstants *>( &m_CapturedConstants )->m_FogColor, sizeof( m_MainFogColor ) ); m_MainFogValid = true; }
        if (drew && capture)
        {
            const float depth[2] = {m_FrameDepth[0], m_FrameDepth[1]};
            CaptureEnv( index_count, m_DashIndicesBound ? 0 : m_BatchStartIndex, pinhole, m_FrameDepthValid, depth, m_EnvCapture, background, decalLike, nudge, false );
        }
        RestoreDashIndices();
        if (reversed || beam) m_Context->OMSetDepthStencilState( m_DepthApplied, m_StencilRefApplied );
        if (!drew)
            return false;
        ++m_TlDrawn;
        if (background) ++m_TlBackground;
        if (nudge < 0 && render[rs::ALPHABLENDENABLE] && !render[rs::ZWRITEENABLE]) ++m_DecalsFrame;
        if (m_Bound[0])
        {
            const auto & s = m_D3D.m_Stage[0];
            ++m_TlTexStats[0]; m_TlTexStats[1] += m_Bound[0]->m_Levels <= 1; m_TlTexStats[2] += s[tss::MIPFILTER] <= 1; m_TlTexStats[3] += s[tss::MINFILTER] <= 1;
        }
        if (render[rs::ZENABLE] && render[rs::ZWRITEENABLE]) m_MainDepthWritten = true;
        ID3D11Buffer * desktopBuffer = m_EyeConstants.Get(); // stays all zero
        m_Context->VSSetConstantBuffers( 1, 1, &desktopBuffer );
        ID3D11RenderTargetView * target = m_FrameView.Get();
        m_Context->OMSetRenderTargets( 1, &target, m_DepthView.Get() );
        const D3D11_VIEWPORT viewport = {0, 0, static_cast<float>(m_RenderWidth), static_cast<float>(m_RenderHeight), 0, 1};
        m_Context->RSSetViewports( 1, &viewport );
        const D3D11_RECT scissor = ScaledClip();
        m_Context->RSSetScissorRects( 1, &scissor );
        return true;
    }

    void Driver::RecordTlCamera( UINT index_count )
    {
        for (auto & row : m_TlCameraRows)
            if (row.eagl == m_BatchCamera.eagl && !std::memcmp( row.projection, m_BatchCamera.projection, sizeof( row.projection ) ) &&
                !std::memcmp( row.viewport, m_BatchCamera.viewport, sizeof( row.viewport ) )) { ++row.batches; row.indices += index_count; return; }
        if (m_TlCameraRows.size() >= 64) return;
        TlCameraRow row; row.eagl = m_BatchCamera.valid ? m_BatchCamera.eagl : 0;
        std::memcpy( row.projection, m_BatchCamera.projection, sizeof( row.projection ) ); std::memcpy( row.viewport, m_BatchCamera.viewport, sizeof( row.viewport ) );
        row.batches = 1; row.indices = index_count; m_TlCameraRows.push_back( row );
    }

    void Driver::LogOrthoCamera( const GameCamera & camera )
    {
        if (m_TlOrthoLogged >= 4) return;
        ++m_TlOrthoLogged;
        const float * p = camera.projection;
        Log( "TL non-perspective eagl %08X p %g %g %g %g | %g %g %g %g | %g %g %g %g | %g %g %g %g vp %g %g %g %g", camera.eagl,
            p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7], p[8], p[9], p[10], p[11], p[12], p[13], p[14], p[15],
            camera.viewport[0], camera.viewport[1], camera.viewport[2], camera.viewport[3] );
    }

    std::uint32_t Driver::NativeCameraHead( float * out, std::uint32_t count )
    {
        if (!out || count != 7) return nfs5_live::BadAbi;
        return m_LiveNative.cameraHead( out ) ? nfs5_live::Ok : nfs5_live::NotReady;
    }

    std::uint32_t Driver::NativeSetMirrorQuad( const float * corners, std::uint32_t valid )
    {
        m_LiveNative.setMirrorQuad( corners, valid != 0 );
        return nfs5_live::Ok;
    }

    std::uint32_t Driver::NativeSetMirrorHold( const float * corners, std::uint32_t valid )
    {
        // The car mirror glass of this frame, before it is drawn: placed by the observer from the static per-car
        // table (never from what the game draws), for the consumer's quad and the stereo mirror.
        m_GlassHoldValid = valid != 0 && corners && m_ConfigCarMirror;
        if (!m_GlassHoldValid) { m_GlassShapeValid = false; return nfs5_live::Ok; }
        std::memcpy( m_GlassHold, corners, sizeof( m_GlassHold ) ); // the model glass, for VrCarMirrorCheck
        // The mirror goes on the opaque part of the glass texture (NL_SetMirrorShape) when the observer gave it.
        const float * shown = m_GlassShapeValid ? m_GlassShape : corners;
        for (int k = 0; k < 12; ++k) m_Glass[k] = shown[k] * 0.995f; // pulled 0.5% toward the camera: the image wins the depth test on the glass
        m_GlassFound = 16; ++m_GlassHoldFrames;
        m_LiveNative.setMirrorQuad( m_Glass, true );
        m_LiveNative.setMirrorShape( m_GlassShapeValid ? m_GlassShape + 12 : nullptr, m_GlassShapeValid ? m_GlassShapeCount : 0 );
        if (!m_GlassShapeValid) m_GlassMeshCount = 0;
        for (std::uint32_t k = 0; k < m_GlassMeshCount * 9; ++k) m_GlassMesh[k] *= 0.995f; // as the corners
        m_LiveNative.setMirrorMesh( m_GlassMesh, m_GlassMeshCount, m_GlassMasked );
        m_GlassShapeValid = false;
        return nfs5_live::Ok;
    }

    std::uint32_t Driver::NativeSetSideMirror( std::uint32_t side, const float * data, std::uint32_t count )
    {
        // A side mirror's glass this frame (observer, from the static per-car table side_mirrors.hpp): 4 corners in Main
        // source space, its outline (8 s/t pairs, count used) for the consumer's quad, then the normal of the plane it
        // reflects in (the mirror as a driver sets it, not the modelled glass, source space). count: outline points, and
        // from bit 8 the glass triangles after them (up to 16: 9 coordinates each, then their vertices' s, t), drawn instead;
        // bit 16: the image only on the black glass of its mask (NL_SetSideMask, this frame).
        const std::uint32_t outline = count & 0xFF, mesh = (count >> 8) & 0xFF; const bool masked = (count >> 16) & 1;
        if (side > 1 || !data || outline > 8 || mesh > 16) return nfs5_live::BadAbi;
        for (int k = 0; k < 12; ++k) m_SideGlass[side][k] = data[k] * 0.995f; // the image wins the depth test on the glass
        for (int k = 0; k < 3; ++k) m_SideNormal[side][k] = data[28 + k]; // the plane it reflects in: aimed by the observer
        m_SideGlassValid[side] = m_ConfigCarMirror;
        float meshData[16 * 15];
        for (std::uint32_t k = 0; k < mesh * 15; ++k) meshData[k] = data[31 + k] * (k < mesh * 9 ? 0.995f : 1.0f); // as the corners: over a coarse copy of the glass (993)
        m_LiveNative.setSideMirror( side, m_SideGlass[side], data + 12, outline, m_SideGlassValid[side], mesh ? meshData : nullptr, mesh, masked );
        return nfs5_live::Ok;
    }

    std::uint32_t Driver::NativeSetSideMask( std::uint32_t side, const unsigned char * mask, std::uint32_t bytes )
    {
        // Where the image goes on a mirror's glass (side_mirrors.hpp, mirror_points_table.hpp kMasks, rows down t): the glass
        // the game paints, its frame stays the game's. side 2: the car mirror.
        if (side > 2 || !mask || bytes != nfs5_live::Consumer::SideMaskBytes) return nfs5_live::BadAbi;
        m_LiveNative.setSideMask( side, mask );
        return nfs5_live::Ok;
    }

    std::uint32_t Driver::NativeSetMirrorShape( const float * shape, std::uint32_t count )
    {
        const std::uint32_t triangles = (count >> 8) & 0xFF;
        m_GlassShapeValid = shape && (count & 0xFF) <= 8 && triangles <= nfs5_live::Consumer::MirrorMeshMax;
        m_GlassMeshCount = m_GlassShapeValid ? triangles : 0; m_GlassMasked = (count >> 16) & 1; // NL_SetSideMask( 2 ), this frame
        if (m_GlassShapeValid) { std::memcpy( m_GlassShape, shape, sizeof( m_GlassShape ) ); m_GlassShapeCount = count & 0xFF; }
        if (m_GlassMeshCount) std::memcpy( m_GlassMesh, shape + 28, m_GlassMeshCount * 15 * sizeof( float ) );
        return nfs5_live::Ok;
    }

    void Driver::CheckGlass( unsigned model )
    {
        // VrCarMirrorCheck: the glass matched in the game's TL against the static one of the same frame (largest
        // corner distance, corners paired by screen order), for testing the table car by car; nothing is moved.
        if (!m_GlassHoldValid) return;
        double worst = 0;
        for (int k = 0; k < 4; ++k)
        {
            double d = 0;
            for (int j = 0; j < 3; ++j) { const double e = double( m_GlassMatch[k * 3 + j] ) / 0.995 - double( m_GlassHold[k * 3 + j] ); d += e * e; } // Corners pulled its quad 0.5%
            worst = std::max( worst, std::sqrt( d ) );
        }
        ++m_GlassChecks; m_GlassCheckSum += worst; m_GlassCheckMax = std::max( m_GlassCheckMax, worst );
        if (worst > 0.01) ++m_GlassCheckFar;
        if (m_GlassChecks <= 3 || (worst > 0.01 && m_GlassCheckFar <= 3))
            Log( "car mirror check: %s, static vs matched glass %.1f mm (corners TL %.3f %.3f %.3f / %.3f %.3f %.3f)", m_GlassModels[model].cars, worst * 1000,
                m_GlassHold[0], m_GlassHold[1], m_GlassHold[2], m_GlassMatch[0], m_GlassMatch[1], m_GlassMatch[2] );
    }

    std::uint32_t Driver::NativeSetMirrorCamera( const float * camera, std::uint32_t valid )
    {
        m_MirrorCamValid = valid && camera;
        m_MirrorCaptureOnly = m_MirrorCamValid && (valid & 2);
        if (valid & 4) m_EnvSideActive = true; // a reflection side pass begins: its clears and draws stay out of the frame
        if (valid & 8) m_EnvSideActive = false;
        // A side mirror's pass (bit 0x100 left, 0x200 right): drawn into that mirror's eye images only, no cube.
        m_MirrorSide = m_MirrorCamValid ? ((valid & 0x100) ? 1u : (valid & 0x200) ? 2u : 0u) : 0u;
        if (m_MirrorSide) { m_MirrorCaptureOnly = false; m_MirrorCapture = false; m_MirrorKind = 0; ++m_SideMirrorPasses; }
        // A face pass (VrReflectionFaces: bit 0x400, the face in bits 12..14): its face alone.
        m_MirrorFace = m_ConfigFaces && m_MirrorCamValid && !m_MirrorSide && (valid & 0x400) && ((valid >> 12) & 7) < 6 ? 1 + ((valid >> 12) & 7) : 0;
        if (m_MirrorFace) { m_MirrorKind = 0; m_MirrorCapture = true; BeginFace( m_MirrorFace - 1 ); }
        // A cube of the mirror-type passes is complete once a side pass comes round again: each pass (and the real
        // mirror, which runs with each) goes in once, so nothing is drawn over itself and every cube has the same set.
        else if (m_MirrorCamValid && !m_MirrorSide && m_FacesOn) { m_MirrorKind = 0; m_MirrorCapture = false; } // the face passes build the cubes
        else if (m_MirrorCamValid && !m_MirrorSide)
        {
            m_MirrorKind = m_MirrorCaptureOnly ? ((valid >> 4) & 15) << 1 : 1;
            if (m_MirrorKind > 1 && (m_SideKinds & m_MirrorKind)) EndSideCycle();
            m_MirrorCapture = m_MirrorKind > 1 || !(m_SideKinds & 1);
            m_SideKinds |= m_MirrorKind;
        }
        if (m_MirrorCamValid) { std::memcpy( m_MirrorCam, camera, sizeof( m_MirrorCam ) ); ++m_MirrorFrames; }
        m_MirrorDepthWritten = m_EnvMirrorDepthWritten = false;
        return nfs5_live::Ok;
    }

    // The cubes the env passes read: live (last flip's), side and sky when complete, the side cube's depth with it and
    // the live cube's depth.
    void Driver::EnvViews( ID3D11ShaderResourceView * views[7] ) const
    {
        views[0] = m_EnvCubes[m_EnvCurrent ^ 1].srv.Get();
        views[1] = m_SideReady ? m_SideCubes[m_SideCurrent ^ 1].srv.Get() : nullptr;
        views[2] = m_SkyReady ? m_SkyCubes[m_SkyCurrent ^ 1].srv.Get() : nullptr;
        views[3] = m_SideReady ? m_SideCubes[m_SideCurrent ^ 1].depthSrv.Get() : nullptr;
        views[4] = m_EnvCubes[m_EnvCurrent ^ 1].depthSrv.Get();
        const bool free = m_ReflectOnData.carInfo[1] > 0.5f;
        views[5] = free ? m_SideFreeCubes[m_SideCurrent ^ 1].srv.Get() : nullptr;
        views[6] = free ? m_SideFreeCubes[m_SideCurrent ^ 1].depthSrv.Get() : nullptr;
    }

    // The headlight beam (453CA0) multiplies every vertex's RHW by q >= 10 for its projective texture: far above the RHW
    // its TL z gives (the shader's test). Only batches that write depth matter here.
    bool Driver::BeamBatch( float dc, float e0 ) const
    {
        if (m_BatchVertices.empty() || !m_D3D.m_Render[rs::ZWRITEENABLE] || e0 == 0.0f) return false;
        for (const auto & v : m_BatchVertices)
        {
            const float rhwZ = (v.m_Z - dc - m_DepthBias) / e0;
            if (!(rhwZ > 1e-20f && v.m_Rhw > 5.0f * rhwZ)) return false;
        }
        return true;
    }

    ID3D11DepthStencilState * Driver::NoDepthWrite( ID3D11DepthStencilState * state )
    {
        if (!state) return state;
        auto & copy = m_NoDepthWrite[state];
        if (!copy)
        {
            D3D11_DEPTH_STENCIL_DESC desc;
            state->GetDesc( &desc );
            desc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
            m_Device->CreateDepthStencilState( &desc, copy.Put() );
        }
        return copy ? copy.Get() : state;
    }

    ID3D11DepthStencilState * Driver::ReversedDepthState()
    {
        if (!m_DepthApplied) return nullptr;
        if (!m_LastReversed || m_LastReversedKey != m_DepthKey) { m_LastReversed = &m_DepthStatesReversed[m_DepthKey]; m_LastReversedKey = m_DepthKey; }
        auto & state = *m_LastReversed;
        if (!state)
        {
            D3D11_DEPTH_STENCIL_DESC desc;
            m_DepthApplied->GetDesc( &desc );
            const auto mirror = []( D3D11_COMPARISON_FUNC f ) { switch (f) { case D3D11_COMPARISON_LESS: return D3D11_COMPARISON_GREATER; case D3D11_COMPARISON_LESS_EQUAL: return D3D11_COMPARISON_GREATER_EQUAL;
                case D3D11_COMPARISON_GREATER: return D3D11_COMPARISON_LESS; case D3D11_COMPARISON_GREATER_EQUAL: return D3D11_COMPARISON_LESS_EQUAL; default: return f; } };
            desc.DepthFunc = mirror( desc.DepthFunc );
            m_Device->CreateDepthStencilState( &desc, state.Put() );
        }
        return state.Get();
    }

    // How wide the game must draw its mirror view for both eyes to see the car's mirror full: the largest |x/z| and |y/z|
    // in the mirror camera of what the eyes see through the glass corners. The observer reads it (NL_MirrorNeed) and opens
    // the next pass's view that far; with the game's own narrow view an eye away from the seat saw bare sky at one side.
    volatile float g_MirrorNeed[2] = {};
    volatile long g_MirrorNeedSerial = 0;

    // Stereo car mirror. A mirror-pass vertex rebuilt with the mirror pinhole is a point p behind the car in
    // mirror camera space; A*p + b (observer) puts it in Main source space, the reflection across the glass
    // plane makes it the virtual point behind the glass, eyeFromSource takes it into one eye, and G turns that
    // eye's frame so +z is the glass normal. Projected through the glass rectangle (u, v across the glass),
    // NDC depth is t = d/z (1 on the glass, smaller behind it, > 1 in front: clipped), so the texture holds
    // exactly what that eye sees in the mirror and is mapped onto the glass quad unchanged.
    // The plane is fixed to the car (head movement looks around in the mirror as in a real one) and VrMirrorZoom
    // makes it convex: the reflected point X at depth z behind the plane goes to c + f(X - c)/(f + z), a projective
    // map (homogeneous W = f + z, mode 2 / b4) whose image lies within f behind the glass, so both eyes see one
    // consistent, wider picture; f = head distance / (zoom - 1) widens the view by the zoom.
    void Driver::DrawMirrorEyes( UINT index_count )
    {
        // Side mirrors (m_MirrorSide 1/2) reflect across their own (aimed) glass plane: the observer's camera for their pass
        // looks along the reflected line of sight, so no locked plane or refusal as for the car's mirror; convex by
        // VrSideMirrorZoom, with their head distance held per car as the car's mirror's is with its plane.
        const unsigned side = m_MirrorSide;
        if (!m_ConfigStereoMirror || (side ? !m_SideGlassValid[side - 1] : m_GlassFound != 16)) return;
        if (!side && m_FlipCount > m_MirrorSeenFlip + 90) m_MirrorPlaneLocked = false; // another car, or back from a menu
        if (!side) m_MirrorSeenFlip = m_FlipCount;
        const auto & render = m_D3D.m_Render;
        const float * g = side ? m_SideGlass[side - 1] : m_Glass; // TL, TR, BL, BR in Main source space
        double ex[3], ey[3], n[3];
        for (int k = 0; k < 3; ++k) { ex[k] = g[3 + k] - g[k]; ey[k] = g[6 + k] - g[k]; }
        n[0] = ex[1] * ey[2] - ex[2] * ey[1]; n[1] = ex[2] * ey[0] - ex[0] * ey[2]; n[2] = ex[0] * ey[1] - ex[1] * ey[0];
        const double ln = std::sqrt( n[0] * n[0] + n[1] * n[1] + n[2] * n[2] ), lx = std::sqrt( ex[0] * ex[0] + ex[1] * ex[1] + ex[2] * ex[2] ), ly = std::sqrt( ey[0] * ey[0] + ey[1] * ey[1] + ey[2] * ey[2] );
        if (!(ln > 1e-9) || !(lx > 1e-4) || !(ly > 1e-4)) return;
        // Car models' mirror glass faces straight back (not angled at the driver), so a reflection across it would
        // look behind the passenger, outside the game's mirror view. The mirror plane goes through the glass centre
        // with the normal that reflects the head->glass ray onto the mirror camera's axis o: n = (o - i)/|o - i|.
        const float * a0 = m_MirrorCam + 6;
        double c[3], i[3], o[3] = {a0[2], a0[6], a0[10]};
        for (int k = 0; k < 3; ++k) c[k] = 0.25 * (g[k] + g[3 + k] + g[6 + k] + g[9 + k]);
        const double lc = std::sqrt( c[0] * c[0] + c[1] * c[1] + c[2] * c[2] ), lo = std::sqrt( o[0] * o[0] + o[1] * o[1] + o[2] * o[2] );
        if (!(lc > 1e-3) || !(lo > 1e-6)) return;
        // The car mirror is aimed from the seat, not from wherever the head happens to be: locked while the driver leaned
        // forward and right (a race start, head 26 cm forward, 20 cm right, turned 11 degrees) the plane was aimed for that
        // posture for the whole race, and the look-back test below refused the pass for most of it (an empty mirror).
        // Seat: the recentred head place in this frame's source space (the camera follows the head); without camera
        // follow (desktop) the camera is the seat.
        double seat[3] = {};
        if (!side && !m_LiveNative.seatInSource( seat )) seat[0] = seat[1] = seat[2] = 0.0;
        const double cs[3] = {c[0] - seat[0], c[1] - seat[1], c[2] - seat[2]}, lcs = std::sqrt( cs[0] * cs[0] + cs[1] * cs[1] + cs[2] * cs[2] );
        if (!side && !(lcs > 1e-3)) return;
        // Only a mirror camera that looks back toward the driver: in the first frames of a race the mirror view still
        // holds the Main camera (axis along the head->glass ray); locked then, the plane came out level for the whole race.
        if (!side && (o[0] * cs[0] + o[1] * cs[1] + o[2] * cs[2]) / (lo * lcs) > -0.3) { ++m_MirrorLockRefused; return; }
        // Glass frame (moves with the car): u1 along the glass x, u3 its normal, u2 = u3 x u1.
        double u1[3], u2[3], u3[3];
        for (int k = 0; k < 3; ++k) { u1[k] = ex[k] / lx; u3[k] = n[k] / ln; }
        u2[0] = u3[1] * u1[2] - u3[2] * u1[1]; u2[1] = u3[2] * u1[0] - u3[0] * u1[2]; u2[2] = u3[0] * u1[1] - u3[1] * u1[0];
        if (!side && !m_MirrorPlaneLocked)
        {
            for (int k = 0; k < 3; ++k) { i[k] = cs[k] / lcs; o[k] /= lo; n[k] = o[k] - i[k]; }
            const double lnn = std::sqrt( n[0] * n[0] + n[1] * n[1] + n[2] * n[2] );
            if (!(lnn > 1e-3)) return;
            for (double & v : n) v /= lnn;
            m_MirrorPlane[0] = n[0] * u1[0] + n[1] * u1[1] + n[2] * u1[2];
            m_MirrorPlane[1] = n[0] * u2[0] + n[1] * u2[1] + n[2] * u2[2];
            m_MirrorPlane[2] = n[0] * u3[0] + n[1] * u3[1] + n[2] * u3[2];
            m_MirrorHeadDistance = std::clamp( lcs, 0.2, 2.0 );
            m_MirrorPlaneLocked = true;
            if (m_MirrorLockLogs < 8)
            {
                ++m_MirrorLockLogs;
                Log( "stereo mirror plane locked at flip %llu: glass centre %.3f %.3f %.3f (from the seat %.3f %.3f %.3f), mirror axis %.3f %.3f %.3f, normal %.3f %.3f %.3f, glass normal %.3f %.3f %.3f",
                    (unsigned long long)m_FlipCount, c[0], c[1], c[2], cs[0], cs[1], cs[2], o[0], o[1], o[2], n[0], n[1], n[2], u3[0], u3[1], u3[2] );
            }
        }
        for (int k = 0; k < 3; ++k) n[k] = side ? double( m_SideNormal[side - 1][k] ) : m_MirrorPlane[0] * u1[k] + m_MirrorPlane[1] * u2[k] + m_MirrorPlane[2] * u3[k];
        if (side && n[0] * c[0] + n[1] * c[1] + n[2] * c[2] > 0) for (double & v : n) v = -v; // facing the driver (the convex map's side)
        if (side && (m_SideHeadDistance[side - 1] == 0 || m_FlipCount > m_SideSeenFlip[side - 1] + 90)) m_SideHeadDistance[side - 1] = std::clamp( lc, 0.2, 2.0 );
        if (side) m_SideSeenFlip[side - 1] = m_FlipCount;
        const float zoom = side ? m_SideMirrorZoom : m_MirrorZoom;
        const double headDistance = side ? m_SideHeadDistance[side - 1] : m_MirrorHeadDistance;
        float a[12];
        std::memcpy( a, a0, sizeof( a ) );
        // S = reflection * A: L = I - 2nn^T, translation 2(c.n)n
        const double g0n = c[0] * n[0] + c[1] * n[1] + c[2] * n[2], c_[3] = {c[0], c[1], c[2]};
        double S[3][4];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 4; ++c)
            {
                double v = 0;
                for (int k = 0; k < 3; ++k) v += ((r == k ? 1.0 : 0.0) - 2 * n[r] * n[k]) * a[k * 4 + c];
                S[r][c] = v + (c == 3 ? 2 * g0n * n[r] : 0.0);
            }
        // Convex (zoom > 1): X' = c + f(X - c)/W, W = f + z, z = -n.(X - c) the depth behind the plane (n faces the
        // driver). Homogeneous: top = (f I - c n^T) X + c (n.c), W = -n.X + f + n.c, both composed with S.
        double X[3][4], Wr[4] = {0, 0, 0, 1};
        const bool convex = zoom > 1.01f;
        if (convex)
        {
            const double f = headDistance / (double( zoom ) - 1.0);
            for (int c = 0; c < 4; ++c)
            {
                double ns = 0;
                for (int k = 0; k < 3; ++k) ns += n[k] * S[k][c];
                for (int r = 0; r < 3; ++r) X[r][c] = f * S[r][c] - c_[r] * ns + (c == 3 ? c_[r] * g0n : 0.0);
                Wr[c] = -ns + (c == 3 ? f + g0n : 0.0);
            }
        }
        else std::memcpy( X, S, sizeof( X ) );
        if (convex)
        {
            if (!m_MirrorW)
            {
                D3D11_BUFFER_DESC bd = {}; bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER; bd.ByteWidth = 32;
                m_Device->CreateBuffer( &bd, nullptr, m_MirrorW.Put() );
            }
            if (!m_MirrorW) return;
            const float w[8] = {float( Wr[0] ), float( Wr[1] ), float( Wr[2] ), float( Wr[3] ), float( headDistance / (double( zoom ) - 1.0) ), 0, 0, 0}; // W row, f (PulledDepth)
            m_Context->UpdateSubresource( m_MirrorW.Get(), 0, nullptr, w, 0, 0 );
            ID3D11Buffer * buffer = m_MirrorW.Get();
            m_Context->VSSetConstantBuffers( 4, 1, &buffer );
        }
        // The mirror pass's own depth mapping for decal offsets (see DrawTlEyes).
        const float nudge = BatchNudge( m_MirrorCam[4], m_MirrorCam[5] );
        const bool background = !m_MirrorDepthWritten && render[rs::ZFUNC] == 8 && render[rs::ZWRITEENABLE] == 0;
        const bool decalLike = nudge == 0.0f && !background && render[rs::ALPHABLENDENABLE] && !render[rs::ZWRITEENABLE] && render[rs::ZENABLE] && render[rs::ZFUNC] == 4;
        const UINT width = 512, height = UINT( std::clamp( 512.0 * ly / lx, 16.0, 2048.0 ) );
        if (!m_MirrorRaster)
        {
            D3D11_RASTERIZER_DESC rd = {}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE; rd.ScissorEnable = TRUE;
            m_Device->CreateRasterizerState( &rd, m_MirrorRaster.Put() );
        }
        m_Context->RSSetState( m_MirrorRaster.Get() ); // the reflection flips winding: cull nothing
        if (m_SkyColor[3] > 0) m_LiveNative.setMirrorClear( m_SkyColor ); // the glass starts as sky, not black
        // The game fogs its mirror view to the mirror's own (dark) background colour: the Main view's instead.
        const bool mainFog = m_MainFogValid && m_EnvDrawConstants;
        if (mainFog)
        {
            DrawConstants constants;
            std::memcpy( &constants, &m_CapturedConstants, sizeof( constants ) );
            std::memcpy( constants.m_FogColor, m_MainFogColor, sizeof( constants.m_FogColor ) );
            m_Context->UpdateSubresource( m_EnvDrawConstants.Get(), 0, nullptr, &constants, 0, 0 );
            ID3D11Buffer * buffer = m_EnvDrawConstants.Get();
            m_Context->PSSetConstantBuffers( 0, 1, &buffer );
        }
        if (auto * depth = ReversedDepthState()) m_Context->OMSetDepthStencilState( depth, m_StencilRefApplied );
        bool drew = false;
        const int mark = BusyMark();
        for (unsigned index = 0; index < 2; ++index)
        {
            nfs5_live::Consumer::TlEye eye;
            if (!(side ? m_LiveNative.sideMirrorEye( side - 1, index, width, height, eye ) : m_LiveNative.mirrorEye( index, width, height, eye ))) break;
            // 3x4 rows; a door mirror's eyes moved toward their middle by VrSideMirrorStereo s: p' = m + s (p - m), p = -R^T t,
            // t' = t + (1 - s) R (p - m) = t + (1 - s) R (p - q) / 2 with q the other eye (lastEyes is an array of two).
            float E[12];
            std::memcpy( E, eye.eye->eyeFromSource, sizeof( E ) );
            if (const float s = m_SideMirrorStereo; side && s < 0.999f)
            {
                const float * Q = (eye.eye + (index ? -1 : 1))->eyeFromSource;
                double dp[3];
                for (int k = 0; k < 3; ++k) dp[k] = -(E[k] * E[3] + E[4 + k] * E[7] + E[8 + k] * E[11]) + (Q[k] * Q[3] + Q[4 + k] * Q[7] + Q[8 + k] * Q[11]);
                for (int r = 0; r < 3; ++r) E[r * 4 + 3] += float( 0.5 * (1.0 - s) * (E[r * 4] * dp[0] + E[r * 4 + 1] * dp[1] + E[r * 4 + 2] * dp[2]) );
            }
            if (!side && m_MirrorNeedFlip[index] != m_FlipCount)
            {
                m_MirrorNeedFlip[index] = m_FlipCount;
                if (!index) m_MirrorNeed[0] = m_MirrorNeed[1] = 0;
                const double f = convex ? headDistance / (double( zoom ) - 1.0) : 0;
                double ep[3], en = 0;
                for (int k = 0; k < 3; ++k) { ep[k] = -(E[k] * E[3] + E[4 + k] * E[7] + E[8 + k] * E[11]); en += (ep[k] - c[k]) * n[k]; }
                for (int q = 0; q < 4 && en > 1e-3; ++q)
                {
                    double ray[3], rn = 0;
                    for (int k = 0; k < 3; ++k) { ray[k] = g[q * 3 + k] - ep[k]; rn -= ray[k] * n[k]; }
                    if (!(rn > 1e-4)) continue;
                    for (const double z : {4.0, 30.0, 3000.0}) // metres behind the plane
                    {
                        const double s = (en + (convex ? f * z / (f + z) : z)) / rn, widen = convex ? (f + z) / f : 1.0;
                        double p[3], pn = 0, cam[3] = {};
                        for (int k = 0; k < 3; ++k) { p[k] = (ep[k] + ray[k] * s - c[k]) * widen; pn += p[k] * n[k]; }
                        for (int k = 0; k < 3; ++k) p[k] += c[k] - 2 * pn * n[k] - a0[k * 4 + 3];
                        for (int r = 0; r < 3; ++r) for (int k = 0; k < 3; ++k) cam[r] += a0[k * 4 + r] * p[k];
                        for (int r = 0; r < 2; ++r) m_MirrorNeed[r] = std::max( m_MirrorNeed[r], cam[2] > 0.1 ? std::fabs( cam[r] / cam[2] ) : 10.0 );
                    }
                }
                if (index) { g_MirrorNeed[0] = float( m_MirrorNeed[0] ); g_MirrorNeed[1] = float( m_MirrorNeed[1] ); ::InterlockedIncrement( &g_MirrorNeedSerial ); }
            }
            double ge[4][3];
            for (int k = 0; k < 4; ++k) for (int r = 0; r < 3; ++r) ge[k][r] = E[r * 4] * g[k * 3] + E[r * 4 + 1] * g[k * 3 + 1] + E[r * 4 + 2] * g[k * 3 + 2] + E[r * 4 + 3];
            double gx[3], gy[3], gn[3];
            for (int r = 0; r < 3; ++r) { gx[r] = ge[1][r] - ge[0][r]; gy[r] = ge[2][r] - ge[0][r]; }
            const double W = std::sqrt( gx[0] * gx[0] + gx[1] * gx[1] + gx[2] * gx[2] );
            if (!(W > 1e-4)) break;
            for (double & v : gx) v /= W;
            const double gyx = gy[0] * gx[0] + gy[1] * gx[1] + gy[2] * gx[2];
            for (int r = 0; r < 3; ++r) gy[r] -= gyx * gx[r];
            const double H = std::sqrt( gy[0] * gy[0] + gy[1] * gy[1] + gy[2] * gy[2] );
            if (!(H > 1e-4)) break;
            for (double & v : gy) v /= H;
            gn[0] = gx[1] * gy[2] - gx[2] * gy[1]; gn[1] = gx[2] * gy[0] - gx[0] * gy[2]; gn[2] = gx[0] * gy[1] - gx[1] * gy[0];
            double d = gn[0] * ge[0][0] + gn[1] * ge[0][1] + gn[2] * ge[0][2];
            if (d < 0) { for (double & v : gn) v = -v; d = -d; }
            if (!(d > 1e-3)) break;
            const double x0 = gx[0] * ge[0][0] + gx[1] * ge[0][1] + gx[2] * ge[0][2], y0 = gy[0] * ge[0][0] + gy[1] * ge[0][1] + gy[2] * ge[0][2];
            const double * rows[3] = {gx, gy, gn};
            vr_dx11::EyeConstants constants{};
            std::memcpy( constants.source, m_MirrorCam, 4 * sizeof( float ) );
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 4; ++c)
                {
                    double v = 0; // (G * E * [X; W])[r][c]: homogeneous when convex
                    for (int k = 0; k < 3; ++k)
                    {
                        double es = E[k * 4 + 3] * Wr[c];
                        for (int j = 0; j < 3; ++j) es += E[k * 4 + j] * X[j][c];
                        v += rows[r][k] * es;
                    }
                    constants.eyeFromSource[r][c] = float( v );
                }
            static unsigned long long dumpLogged[2] = {};
            if (m_MirrorDumpLog && side && dumpLogged[index] != m_SideMirrorPasses)
            {
                dumpLogged[index] = m_SideMirrorPasses;
                double ep[3];   // the eye in source space: -R^T t
                for (int k = 0; k < 3; ++k) ep[k] = -(E[k] * E[3] + E[4 + k] * E[7] + E[8 + k] * E[11]);
                Log( "mirror dump geometry: side %u eye %u pass %llu eye %.4f %.4f %.4f glass %.4f %.4f %.4f | %.4f %.4f %.4f | %.4f %.4f %.4f | %.4f %.4f %.4f normal %.4f %.4f %.4f W %.4f H %.4f d %.4f x0 %.4f y0 %.4f",
                    side, index, (unsigned long long)m_SideMirrorPasses, ep[0], ep[1], ep[2], g[0], g[1], g[2], g[3], g[4], g[5], g[6], g[7], g[8], g[9], g[10], g[11], n[0], n[1], n[2], W, H, d, x0, y0 );
            }
            constants.projection[0] = float( 2 * d / W ); constants.projection[1] = float( -2 * d / H );
            constants.projection[2] = float( -2 * x0 / W - 1 ); constants.projection[3] = float( 1 + 2 * y0 / H );
            constants.depth[0] = 0; constants.depth[1] = float( d ); constants.depth[2] = eye.eye->nearZ; constants.depth[3] = eye.eye->farZ;
            constants.mode[0] = convex ? 2 : 1; constants.mode[1] = 1; constants.mode[2] = background ? 1 : 0; constants.mode[3] = decalLike ? 1 : 0;
            constants.sourceDepth[0] = m_MirrorCam[4]; constants.sourceDepth[1] = m_MirrorCam[5]; constants.sourceDepth[2] = m_DepthBias; constants.sourceDepth[3] = nudge;
            m_Context->UpdateSubresource( m_MirrorBuffers[index].Get(), 0, nullptr, &constants, 0, 0 );
            ID3D11Buffer * buffer = m_MirrorBuffers[index].Get();
            m_Context->VSSetConstantBuffers( 1, 1, &buffer );
            ID3D11RenderTargetView * target = eye.rtv;
            m_Context->OMSetRenderTargets( 1, &target, eye.dsv );
            const D3D11_VIEWPORT viewport = {0, 0, float( eye.width ), float( eye.height ), 0, 1};
            const D3D11_RECT scissor = {0, 0, LONG( eye.width ), LONG( eye.height )};
            m_Context->RSSetViewports( 1, &viewport );
            m_Context->RSSetScissorRects( 1, &scissor );
            m_Context->DrawIndexed( index_count, m_BatchStartIndex, INT( m_BatchBaseVertex ) );
            drew = true;
        }
        BusyDone( mark, 2 );
        if (mainFog) { ID3D11Buffer * buffer = m_DrawConstants.Get(); m_Context->PSSetConstantBuffers( 0, 1, &buffer ); }
        if (drew) { ++(side ? m_SideMirrorBatches : m_MirrorBatches); if (render[rs::ZENABLE] && render[rs::ZWRITEENABLE]) m_MirrorDepthWritten = true; }
        // Back to the desktop draw state.
        if (m_RasterApplied) m_Context->RSSetState( m_RasterApplied );
        if (m_DepthApplied) m_Context->OMSetDepthStencilState( m_DepthApplied, m_StencilRefApplied );
        ID3D11Buffer * desktopBuffer = m_EyeConstants.Get();
        m_Context->VSSetConstantBuffers( 1, 1, &desktopBuffer );
        ID3D11RenderTargetView * target = m_FrameView.Get();
        m_Context->OMSetRenderTargets( 1, &target, m_DepthView.Get() );
        const D3D11_VIEWPORT viewport = {0, 0, static_cast<float>(m_RenderWidth), static_cast<float>(m_RenderHeight), 0, 1};
        m_Context->RSSetViewports( 1, &viewport );
        const D3D11_RECT scissor = ScaledClip();
        m_Context->RSSetScissorRects( 1, &scissor );
    }

    // The flat game with dynamic reflections ([Preview] Mode=3: the observer leaves the game's camera alone and only
    // supplies the Main pinhole, the capture and the side passes). A Main batch is drawn to the screen as always and
    // into the cube; the car's env pass keeps its own screen position and depth and takes its colour from the cube
    // (ReflectPS), the view ray through the game's pinhole (the desktop branch of the vertex shader). HUD programs and
    // depth-less overlays stay out of the cube; without a Main this flip (menus) nothing is captured.
    bool Driver::DrawFlatReflect( UINT index_count )
    {
        const auto & render = m_D3D.m_Render;
        if (!m_FramePinholeValid || m_PresentationHud || !render[rs::ZENABLE]) return false;
        if (!m_ConfigDynReflect || !m_CubeGs || !m_ReflectPs || !m_EnvCaptureValid || !EnsureEnvCubes()) return false;
        float pinhole[4];
        std::memcpy( pinhole, m_FramePinhole, sizeof( pinhole ) );
        const float nudge = m_FrameDepthValid ? BatchNudge( m_FrameDepth[0], m_FrameDepth[1] ) : 0.0f; // the decal offset as DrawTlEyes measures it, for the capture
        const bool background = m_ConfigSkyInfinity && !m_MainDepthWritten && render[rs::ZFUNC] == 8 && render[rs::ZWRITEENABLE] == 0;
        const bool decalLike = nudge == 0.0f && !background && render[rs::ALPHABLENDENABLE] && !render[rs::ZWRITEENABLE] && render[rs::ZFUNC] == 4;
        const bool envUse = !background && m_Bound[0] && m_Bound[0]->m_EnvMap && BeginEnvFrame();
        if (envUse && !m_FlatEyeBuffer)
        {
            D3D11_BUFFER_DESC bd = {}; bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER; bd.ByteWidth = sizeof( vr_dx11::EyeConstants );
            m_Device->CreateBuffer( &bd, nullptr, m_FlatEyeBuffer.Put() );
        }
        const bool shade = envUse && m_FlatEyeBuffer;
        if (shade)
        {
            vr_dx11::EyeConstants c{}; // mode 0: the desktop path, with the pinhole for the view ray
            std::memcpy( c.source, pinhole, sizeof( c.source ) );
            m_Context->UpdateSubresource( m_FlatEyeBuffer.Get(), 0, nullptr, &c, 0, 0 );
            ID3D11Buffer * eyeBuffer = m_FlatEyeBuffer.Get(), * reflect = m_ReflectOn.Get();
            m_Context->VSSetConstantBuffers( 1, 1, &eyeBuffer );
            m_Context->VSSetConstantBuffers( 3, 1, &reflect ); m_Context->PSSetConstantBuffers( 3, 1, &reflect );
            m_Context->PSSetShader( m_ReflectPs.Get(), nullptr, 0 );
            ID3D11ShaderResourceView * cubes[7]; EnvViews( cubes );
            ID3D11SamplerState * samplers[2] = {m_EnvSampler.Get(), m_EnvPointSampler.Get()};
            m_Context->PSSetShaderResources( 2, 7, cubes ); m_Context->PSSetSamplers( 2, 2, samplers );
            ++m_EnvUsed; ++m_FlatEnvDraws;
        }
        m_Context->DrawIndexed( index_count, m_BatchStartIndex, INT( m_BatchBaseVertex ) );
        if (shade)
        {
            ID3D11Buffer * desktopBuffer = m_EyeConstants.Get(), * reflect = m_ReflectOff.Get();
            m_Context->VSSetConstantBuffers( 1, 1, &desktopBuffer );
            m_Context->VSSetConstantBuffers( 3, 1, &reflect ); m_Context->PSSetConstantBuffers( 3, 1, &reflect );
            m_Context->PSSetShader( m_ScenePs.Get(), nullptr, 0 );
            ID3D11ShaderResourceView * none[7] = {};
            m_Context->PSSetShaderResources( 2, 7, none );
        }
        std::memcpy( m_MainFogColor, reinterpret_cast<const DrawConstants *>( &m_CapturedConstants )->m_FogColor, sizeof( m_MainFogColor ) ); m_MainFogValid = true;
        const float depth[2] = {m_FrameDepth[0], m_FrameDepth[1]};
        CaptureEnv( index_count, m_BatchStartIndex, pinhole, m_FrameDepthValid, depth, m_EnvCapture, background, decalLike, nudge, false );
        ++m_FlatCaptures;
        ID3D11RenderTargetView * target = m_FrameView.Get();
        m_Context->OMSetRenderTargets( 1, &target, m_DepthView.Get() );
        const D3D11_VIEWPORT viewport = {0, 0, static_cast<float>(m_RenderWidth), static_cast<float>(m_RenderHeight), 0, 1};
        m_Context->RSSetViewports( 1, &viewport );
        const D3D11_RECT scissor = ScaledClip();
        m_Context->RSSetScissorRects( 1, &scissor );
        if (render[rs::ZWRITEENABLE]) m_MainDepthWritten = true;
        return true;
    }

    // The game's car reflection map: SPC2/SPC3 of carcmn.fsh are 256x256 with every alpha in 41..102, uploaded as
    // 4-bit alpha (34..102); the showroom's FE/FESH stay below 86 and other 256x256 textures reach 0 or 255.
    void Driver::DetectEnvMap( Texture * texture, const std::uint8_t * level0, std::size_t pitch )
    {
        if (texture->m_Width != 256 || texture->m_Height != 256 || pitch != 256 * 4) return;
        std::uint8_t lo = 255, hi = 0;
        for (int y = 0; y < 256; ++y)
            for (int x = 0; x < 256; ++x) { const std::uint8_t a = level0[std::size_t( y ) * pitch + std::size_t( x ) * 4 + 3]; lo = std::min( lo, a ); hi = std::max( hi, a ); }
        const bool env = lo >= 30 && lo <= 45 && hi >= 95 && hi <= 110;
        if (env && !texture->m_EnvMap) { ++m_EnvMaps; Log( "Env map texture %p alpha %u..%u", static_cast<void *>( texture ), unsigned( lo ), unsigned( hi ) ); }
        texture->m_EnvMap = env;
    }

    // data: Main view matrix (row vectors, world -> view, translation in row 3), the env normal correction K
    // (live view normal = K * env pass normal, column form), the player car's world position and, with valid & 2,
    // its rotation rows and half extents: CubeGS leaves triangles inside that box (the car itself) out of the cube,
    // so walls and cars right beside it are captured (a 2.5 m near distance used to stand in for the box).
    std::uint32_t Driver::NativeSetEnvCapture( const float * data, std::uint32_t valid )
    {
        m_FlatReflect = (valid & 4) != 0; // valid & 4: the flat game ([Preview] Mode=3), see DrawFlatReflect
        m_EnvSigned = false;
        m_EnvCaptureValid = false;
        if (!(valid & 1) || !data) return nfs5_live::Ok;
        const bool box = (valid & 2) != 0;
        for (int i = 0; i < (box ? 40 : 28); ++i) if (!std::isfinite( data[i] )) return nfs5_live::Invalid;
        // view = M3^T w + t (columns); world from view W = (M3^T)^-1.
        double a[3][3], w[3][3];
        for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) a[i][j] = data[j * 4 + i];
        const double det = a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) + a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
        if (!(std::abs( det ) > 1e-9)) return nfs5_live::Invalid;
        for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) { const int r1 = (c + 1) % 3, r2 = (c + 2) % 3, c1 = (r + 1) % 3, c2 = (r + 2) % 3; w[r][c] = (a[r1][c1] * a[r2][c2] - a[r1][c2] * a[r2][c1]) / det; }
        // Main source = D * view (D = diag(1,1,-1)): capture q = W*(D*s - t) - car.
        const double t[3] = {data[12], data[13], data[14]}, d[3] = {1, 1, -1};
        for (int r = 0; r < 3; ++r)
        {
            double tr = -data[25 + r];
            for (int c = 0; c < 3; ++c) { m_EnvCapture[r][c] = float( w[r][c] * d[c] ); tr -= w[r][c] * t[c]; }
            m_EnvCapture[r][3] = float( tr );
        }
        ReflectConstants on{};
        for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) { on.k[r][c] = data[16 + r * 3 + c]; on.world[r][c] = float( w[r][c] ); }
        for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) m_EnvK[r][c] = data[16 + r * 3 + c];
        m_EnvSigned = true; // EnvGeometryNormals
        on.reflect[0] = 2.0f; on.reflect[1] = m_EnvMix; on.reflect[2] = box ? m_EnvNear : 2.5f; on.reflect[3] = m_EnvFar;
        for (int r = 0; r < 3; ++r)
        {
            double len = 0;
            for (int c = 0; c < 3; ++c) len += double( data[28 + r * 3 + c] ) * data[28 + r * 3 + c];
            const float half = std::abs( data[37 + r] );
            const bool ok = box && len > 0.9 && len < 1.1 && half > 0.05f && half < 10.0f;
            for (int c = 0; c < 3; ++c) on.car[r][c] = ok ? data[28 + r * 3 + c] : 0.0f;
            on.car[r][3] = ok ? half * 1.15f + 0.1f : -1.0f; // margin for mirrors, wheels and spoilers
        }
        if (box && !m_EnvBoxLogged) { m_EnvBoxLogged = true; Log( "Reflection car box: half extents %.2f %.2f %.2f, rows %.2f %.2f %.2f / %.2f %.2f %.2f / %.2f %.2f %.2f",
            data[37], data[38], data[39], data[28], data[29], data[30], data[31], data[32], data[33], data[34], data[35], data[36] ); }
        std::memcpy( on.sky, m_SkyColor, sizeof( on.sky ) );
        on.params[0] = m_EnvBlur; on.params[1] = float( m_EnvSources ); on.params[3] = float( m_EnvShiftMode );
        for (int c = 0; c < 3; ++c) on.eye[c] = m_EnvCapture[c][3]; // the game camera from the car (ReflectPS: the surface point)
        on.eye[3] = m_EnvOrigin ? 1.0f : 0.0f;
        for (int c = 0; c < 3; ++c) m_EnvCarPos[c] = data[25 + c];
        // valid & 8: the opponents follow (data[40] how many, then 15 each: position, rotation rows, half extents), as
        // boxes from the car (CubeFreeGS, ReflectPS); one that does not read right keeps its place with an empty box.
        m_EnvCarCount = 0;
        if ((valid & 8) && std::isfinite( data[40] ))
        {
            m_EnvCarCount = std::clamp( int( data[40] ), 0, MaxEnvCars );
            for (int i = 0; i < m_EnvCarCount; ++i)
            {
                const float * q = data + 41 + 15 * i;
                bool ok = true;
                for (int k = 0; k < 15; ++k) ok = ok && std::isfinite( q[k] );
                for (int r = 0; r < 3 && ok; ++r)
                {
                    const double len = double( q[3 + r * 3] ) * q[3 + r * 3] + double( q[4 + r * 3] ) * q[4 + r * 3] + double( q[5 + r * 3] ) * q[5 + r * 3];
                    const float half = std::abs( q[12 + r] );
                    ok = len > 0.9 && len < 1.1 && half > 0.05f && half < 10.0f;
                }
                for (int r = 0; r < 3; ++r)
                {
                    for (int c = 0; c < 3; ++c) on.cars[i * 4 + r][c] = ok ? q[3 + r * 3 + c] : 0.0f;
                    on.cars[i * 4 + r][3] = ok ? std::abs( q[12 + r] ) * 1.15f + 0.1f : -1.0f;
                }
                for (int c = 0; c < 3; ++c) { m_EnvCarAbs[i][c] = ok ? q[c] : 1e6f; on.cars[i * 4 + 3][c] = ok ? q[c] - data[25 + c] : 1e6f; }
            }
        }
        on.carInfo[0] = float( m_EnvCarCount );
        m_EnvGroundHeight = on.car[1][3] > 0.0f ? std::abs( data[38] ) : 0.0f; // the car's place is its centre, half its height up
        m_ReflectOnData = on;
        SideShift();
        on = m_ReflectOnData;
        ReflectConstants off = on; off.reflect[0] = 0;
        if (!m_ConfigDynReflect || !EnsureEnvCubes()) return nfs5_live::Ok;
        m_Context->UpdateSubresource( m_ReflectOn.Get(), 0, nullptr, &on, 0, 0 );
        m_Context->UpdateSubresource( m_ReflectOff.Get(), 0, nullptr, &off, 0, 0 );
        m_EnvCaptureValid = true;
        return nfs5_live::Ok;
    }

    bool Driver::EnsureEnvCubes()
    {
        if (m_SideCubes[1].srv && m_ReflectOn) return true;
        if (m_EnvFailed || !m_Device || !m_CubeGs) return false;
        m_EnvFailed = true;
        for (auto * cubes : {m_EnvCubes, m_SideCubes, m_SideFreeCubes})
        for (unsigned which = 0; which < 2; ++which)
        {
            auto & cube = cubes[which];
            D3D11_TEXTURE2D_DESC desc = {};
            desc.Width = desc.Height = m_EnvSize; desc.MipLevels = 0; desc.ArraySize = 6; desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; desc.SampleDesc.Count = 1;
            desc.Usage = D3D11_USAGE_DEFAULT; desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE; desc.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE | D3D11_RESOURCE_MISC_GENERATE_MIPS;
            if (FAILED( m_Device->CreateTexture2D( &desc, nullptr, cube.color.Put() ) )) return false;
            D3D11_RENDER_TARGET_VIEW_DESC rtv = {}; rtv.Format = desc.Format; rtv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY; rtv.Texture2DArray.ArraySize = 6;
            D3D11_SHADER_RESOURCE_VIEW_DESC srv = {}; srv.Format = desc.Format; srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE; srv.TextureCube.MipLevels = UINT( -1 );
            if (FAILED( m_Device->CreateRenderTargetView( cube.color.Get(), &rtv, cube.rtv.Put() ) ) || FAILED( m_Device->CreateShaderResourceView( cube.color.Get(), &srv, cube.srv.Put() ) )) return false;
            // Depth readable too: the side cube's distances move what it saw with the car (ReflectPS, SideDistance).
            desc.MipLevels = 1; desc.Format = DXGI_FORMAT_R32_TYPELESS; desc.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE; desc.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE;
            if (FAILED( m_Device->CreateTexture2D( &desc, nullptr, cube.depth.Put() ) )) return false;
            D3D11_DEPTH_STENCIL_VIEW_DESC dsv = {}; dsv.Format = DXGI_FORMAT_D32_FLOAT; dsv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DARRAY; dsv.Texture2DArray.ArraySize = 6;
            if (FAILED( m_Device->CreateDepthStencilView( cube.depth.Get(), &dsv, cube.dsv.Put() ) )) return false;
            D3D11_SHADER_RESOURCE_VIEW_DESC depthView = {}; depthView.Format = DXGI_FORMAT_R32_FLOAT; depthView.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE; depthView.TextureCube.MipLevels = 1;
            if (FAILED( m_Device->CreateShaderResourceView( cube.depth.Get(), &depthView, cube.depthSrv.Put() ) )) return false;
            for (UINT face = 0; face < 6; ++face)
            {
                D3D11_RENDER_TARGET_VIEW_DESC one = rtv; one.Texture2DArray.FirstArraySlice = face; one.Texture2DArray.ArraySize = 1;
                D3D11_DEPTH_STENCIL_VIEW_DESC oneDepth = dsv; oneDepth.Texture2DArray.FirstArraySlice = face; oneDepth.Texture2DArray.ArraySize = 1;
                if (FAILED( m_Device->CreateRenderTargetView( cube.color.Get(), &one, cube.faceRtv[face].Put() ) ) ||
                    FAILED( m_Device->CreateDepthStencilView( cube.depth.Get(), &oneDepth, cube.faceDsv[face].Put() ) )) return false;
            }
        }
        for (auto & cube : m_SkyCubes)
        {
            D3D11_TEXTURE2D_DESC desc = {};
            desc.Width = desc.Height = m_SkySize; desc.MipLevels = 0; desc.ArraySize = 6; desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; desc.SampleDesc.Count = 1;
            desc.Usage = D3D11_USAGE_DEFAULT; desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE; desc.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE | D3D11_RESOURCE_MISC_GENERATE_MIPS;
            D3D11_RENDER_TARGET_VIEW_DESC rtv = {}; rtv.Format = desc.Format; rtv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY; rtv.Texture2DArray.ArraySize = 6;
            D3D11_SHADER_RESOURCE_VIEW_DESC srv = {}; srv.Format = desc.Format; srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE; srv.TextureCube.MipLevels = UINT( -1 );
            if (FAILED( m_Device->CreateTexture2D( &desc, nullptr, cube.color.Put() ) ) || FAILED( m_Device->CreateRenderTargetView( cube.color.Get(), &rtv, cube.rtv.Put() ) ) ||
                FAILED( m_Device->CreateShaderResourceView( cube.color.Get(), &srv, cube.srv.Put() ) )) return false;
            for (UINT face = 0; face < 6; ++face)
            {
                D3D11_RENDER_TARGET_VIEW_DESC one = rtv; one.Texture2DArray.FirstArraySlice = face; one.Texture2DArray.ArraySize = 1;
                if (FAILED( m_Device->CreateRenderTargetView( cube.color.Get(), &one, cube.faceRtv[face].Put() ) )) return false;
            }
        }
        for (UINT face = 0; face < 7; ++face)
        {
            const UINT value[4] = {face, 0, 0, 0};
            D3D11_SUBRESOURCE_DATA init = {}; init.pSysMem = value;
            D3D11_BUFFER_DESC fd = {}; fd.Usage = D3D11_USAGE_IMMUTABLE; fd.BindFlags = D3D11_BIND_CONSTANT_BUFFER; fd.ByteWidth = sizeof( value );
            if (FAILED( m_Device->CreateBuffer( &fd, &init, m_CubeFaceBuffers[face].Put() ) )) return false;
        }
        D3D11_BUFFER_DESC bd = {}; bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bd.ByteWidth = sizeof( ReflectConstants );
        if (FAILED( m_Device->CreateBuffer( &bd, nullptr, m_ReflectOn.Put() ) ) || FAILED( m_Device->CreateBuffer( &bd, nullptr, m_ReflectOff.Put() ) )) return false;
        bd.ByteWidth = sizeof( vr_dx11::EyeConstants );
        if (FAILED( m_Device->CreateBuffer( &bd, nullptr, m_CubeBuffer.Put() ) )) return false;
        bd.ByteWidth = sizeof( DrawConstants );
        if (FAILED( m_Device->CreateBuffer( &bd, nullptr, m_EnvDrawConstants.Put() ) )) return false;
        D3D11_SAMPLER_DESC sd = {}; sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED( m_Device->CreateSamplerState( &sd, m_EnvSampler.Put() ) )) return false;
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        if (FAILED( m_Device->CreateSamplerState( &sd, m_EnvPointSampler.Put() ) )) return false;
        if (!m_MirrorRaster)
        {
            D3D11_RASTERIZER_DESC rd = {}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE; rd.ScissorEnable = TRUE;
            m_Device->CreateRasterizerState( &rd, m_MirrorRaster.Put() );
        }
        m_EnvFailed = false;
        Log( "Dynamic reflections: cube %u per face, near %g, mix %g", m_EnvSize, m_EnvNear, m_EnvMix );
        return true;
    }

    // First use in a flip: last flip's cube becomes the one read (mip chain built) if it was captured on the
    // flip just before; the other is written from this flip on. Returns whether a cube can be read.
    bool Driver::BeginEnvFrame()
    {
        if (m_EnvFlip == m_FlipCount) return m_EnvReady;
        const bool consecutive = m_EnvCaptured && m_EnvFlip + 1 == m_FlipCount;
        m_EnvFlip = m_FlipCount;
        m_EnvCaptured = false; m_EnvCleared = false;
        m_EnvReady = consecutive;
        if (consecutive) { m_EnvCurrent ^= 1; const int mark = BusyMark(); m_Context->GenerateMips( m_EnvCubes[m_EnvCurrent ^ 1].srv.Get() ); BusyDone( mark, 3 ); }
        return m_EnvReady;
    }

    void Driver::CaptureEnv( UINT index_count, UINT start, const float source[4], bool depthValid, const float depth[2], const float fromSource[3][4], bool background, bool decalLike, float nudge, bool side )
    {
        BeginEnvFrame();
        if (background && !side && m_FacesOn) return; // the face passes draw the whole sky cube
        const bool beam = !side && depthValid && BeamBatch( depth[0], depth[1] ); // the headlight beam: tested, not written (DrawTlEyes)
        auto & cube = side ? m_SideCubes[m_SideCurrent] : m_EnvCubes[m_EnvCurrent];
        bool & captured = side ? m_SideCaptured : m_EnvCaptured, & cleared = side ? m_SideCleared : m_EnvCleared;
        auto & queue = side ? m_SideQueue : m_CubeQueue;
        auto & captureBlend = m_CaptureBlends[m_BlendKey];
        if (!captureBlend && m_BlendApplied)
        {
            D3D11_BLEND_DESC desc;
            m_BlendApplied->GetDesc( &desc );
            auto & rt = desc.RenderTarget[0];
            if (!rt.BlendEnable) { rt.BlendEnable = TRUE; rt.SrcBlend = D3D11_BLEND_ONE; rt.DestBlend = D3D11_BLEND_ZERO; rt.BlendOp = D3D11_BLEND_OP_ADD; }
            rt.SrcBlendAlpha = D3D11_BLEND_ONE; rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA; rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
            m_Device->CreateBlendState( &desc, captureBlend.Put() );
        }
        if (m_ConfigDeferEyes && !m_DashIndicesBound && start == m_BatchStartIndex && DeferInit())
        {
            if (!captured) { captured = true; cleared = false; if (!side) ++m_EnvFrames; }
            vr_dx11::EyeConstants c{};
            std::memcpy( c.source, source, sizeof( c.source ) );
            std::memcpy( c.eyeFromSource, fromSource, sizeof( c.eyeFromSource ) );
            c.projection[0] = 1; c.projection[1] = 1;
            c.depth[0] = 1; c.depth[1] = 0; c.depth[2] = m_EnvNear; c.depth[3] = m_EnvFar;
            c.mode[0] = 1; c.mode[1] = depthValid ? 1 : 0; c.mode[2] = background ? 1 : 0; c.mode[3] = decalLike ? 1 : 0;
            if (depthValid) { c.sourceDepth[0] = depth[0]; c.sourceDepth[1] = depth[1]; c.sourceDepth[2] = m_DepthBias; c.sourceDepth[3] = nudge; }
            DeferredDraw d = {};
            d.count = index_count; d.start = start; d.base = INT( m_BatchBaseVertex );
            d.blend = captureBlend.Get(); d.depth = beam ? NoDepthWrite( m_DepthApplied ) : m_DepthApplied; d.raster = m_MirrorRaster.Get(); d.stencilRef = m_StencilRefApplied;
            for (int stage = 0; stage < 2; ++stage) { d.views[stage] = m_Bound[stage] ? m_Bound[stage]->m_View.Get() : nullptr; d.samplers[stage] = GetSampler( stage ); }
            DrawConstants draw;
            std::memcpy( &draw, &m_CapturedConstants, sizeof( draw ) );
            if (m_MirrorCamValid && m_MainFogValid) std::memcpy( draw.m_FogColor, m_MainFogColor, sizeof( draw.m_FogColor ) ); // see CaptureMirrorEnv
            d.drawSlot = PushBlock( m_DrawBlocks, &draw, sizeof( draw ) );
            d.eyeSlot[0] = PushBlock( m_EyeBlocks, &c, sizeof( c ) );
            d.face = side ? std::uint8_t( m_MirrorFace ) : 0;
            (background ? m_SkyQueue : queue).push_back( d );
            ++m_EnvDraws;
            return;
        }
        if (!cleared && !queue.empty()) ReplayDeferred();
        if (!captured || !cleared)
        {
            const float clear[4] = {0, 0, 0, 0};
            m_Context->ClearRenderTargetView( cube.rtv.Get(), clear );
            m_Context->ClearDepthStencilView( cube.dsv.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0 );
            if (!captured && !side) ++m_EnvFrames;
            captured = true; cleared = true;
        }
        vr_dx11::EyeConstants c{};
        std::memcpy( c.source, source, sizeof( c.source ) );
        std::memcpy( c.eyeFromSource, fromSource, sizeof( c.eyeFromSource ) );
        c.projection[0] = 1; c.projection[1] = 1; // the VS hands CubeGS the capture point (x, y, z, z)
        c.depth[0] = 1; c.depth[1] = 0; c.depth[2] = m_EnvNear; c.depth[3] = m_EnvFar;
        c.mode[0] = 1; c.mode[1] = depthValid ? 1 : 0; c.mode[2] = background ? 1 : 0; c.mode[3] = decalLike ? 1 : 0;
        if (depthValid) { c.sourceDepth[0] = depth[0]; c.sourceDepth[1] = depth[1]; c.sourceDepth[2] = m_DepthBias; c.sourceDepth[3] = nudge; }
        m_Context->UpdateSubresource( m_CubeBuffer.Get(), 0, nullptr, &c, 0, 0 );
        ID3D11Buffer * cubeBuffer = m_CubeBuffer.Get(), * reflect = m_ReflectOff.Get();
        m_Context->VSSetConstantBuffers( 1, 1, &cubeBuffer ); m_Context->GSSetConstantBuffers( 1, 1, &cubeBuffer );
        m_Context->VSSetConstantBuffers( 3, 1, &reflect ); m_Context->GSSetConstantBuffers( 3, 1, &reflect );
        // Coverage: the cube holds premultiplied colour over nothing (cleared 0), so alpha composites "over"
        // (a + dst*(1-a)); a sky layer blended at low alpha then stays faint instead of covering black.
        auto & blend = captureBlend;
        const float factor[4] = {};
        if (blend) m_Context->OMSetBlendState( blend.Get(), factor, 0xFFFFFFFF );
        m_Context->RSSetState( m_MirrorRaster.Get() );
        if (m_DepthApplied) m_Context->OMSetDepthStencilState( beam ? NoDepthWrite( m_DepthApplied ) : m_DepthApplied, m_StencilRefApplied );
        ID3D11RenderTargetView * target = cube.rtv.Get();
        m_Context->OMSetRenderTargets( 1, &target, cube.dsv.Get() );
        const D3D11_VIEWPORT viewport = {0, 0, float( m_EnvSize ), float( m_EnvSize ), 0, 1};
        const D3D11_RECT scissor = {0, 0, LONG( m_EnvSize ), LONG( m_EnvSize )};
        m_Context->RSSetViewports( 1, &viewport );
        m_Context->RSSetScissorRects( 1, &scissor );
        m_Context->GSSetShader( m_CubeGs.Get(), nullptr, 0 );
        ID3D11Buffer * faceBuffer = m_CubeFaceBuffers[side ? m_MirrorFace : 0].Get();
        m_Context->GSSetConstantBuffers( 6, 1, &faceBuffer );
        const int mark = BusyMark();
        m_Context->DrawIndexed( index_count, start, INT( m_BatchBaseVertex ) );
        BusyDone( mark, 1 );
        m_Context->GSSetShader( nullptr, nullptr, 0 );
        ++m_EnvDraws;
        if (beam) m_Context->OMSetDepthStencilState( m_DepthApplied, m_StencilRefApplied );
        if (m_BlendApplied) m_Context->OMSetBlendState( m_BlendApplied, factor, 0xFFFFFFFF );
        if (m_RasterApplied) m_Context->RSSetState( m_RasterApplied );
        // Callers restore targets, viewport and scissor.
        ID3D11Buffer * desktopBuffer = m_EyeConstants.Get();
        m_Context->VSSetConstantBuffers( 1, 1, &desktopBuffer );
    }

    // Mirror pass batches into the cube: mirror source -> Main source (m_MirrorCam A|b) -> capture.
    void Driver::CaptureMirrorEnv( UINT index_count )
    {
        if (!m_ConfigDynReflect || !m_CubeGs || !m_EnvCaptureValid || !m_MirrorCapture || !EnsureEnvCubes()) return;
        const auto & render = m_D3D.m_Render;
        const float nudge = BatchNudge( m_MirrorCam[4], m_MirrorCam[5] );
        const bool background = !m_EnvMirrorDepthWritten && render[rs::ZFUNC] == 8 && render[rs::ZWRITEENABLE] == 0;
        const bool decalLike = nudge == 0.0f && !background && render[rs::ALPHABLENDENABLE] && !render[rs::ZWRITEENABLE] && render[rs::ZENABLE] && render[rs::ZFUNC] == 4;
        const float * ab = m_MirrorCam + 6;
        if (!m_MirrorFace && !m_SideAnchored) { std::memcpy( m_SideAnchor[m_SideCurrent], m_EnvCarPos, sizeof( m_EnvCarPos ) ); m_SideAnchored = true; }
        float m[3][4];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 4; ++c)
            {
                // capture = world - car; in the side cube: world - anchor
                double v = c == 3 ? double( m_EnvCapture[r][3] ) + (m_MirrorFace ? 0.0 : double( m_EnvCarPos[r] ) - m_SideAnchor[m_SideCurrent][r]) : 0.0;
                for (int k = 0; k < 3; ++k) v += double( m_EnvCapture[r][k] ) * ab[k * 4 + c];
                m[r][c] = float( v );
            }
        if (m_MirrorFace)
        {
            // A face is taken about its pass camera (the mirror source's origin, m's translation): that place in the world.
            const unsigned f = m_MirrorFace - 1;
            for (int r = 0; r < 3; ++r) { m_FaceAnchorNew[f][r] = m_EnvCarPos[r] + m[r][3]; m[r][3] = 0.0f; }
            ++m_FaceBatches[f];
        }
        const float depth[2] = {m_MirrorCam[4], m_MirrorCam[5]};
        // The game fogs its mirror views to the mirror's own background colour (dark on some tracks): the cube
        // takes the Main view's fog colour so distant scenery and sky match the world around the car.
        const bool fog = m_MainFogValid && m_EnvDrawConstants;
        if (fog)
        {
            DrawConstants constants;
            std::memcpy( &constants, &m_CapturedConstants, sizeof( constants ) );
            std::memcpy( constants.m_FogColor, m_MainFogColor, sizeof( constants.m_FogColor ) );
            m_Context->UpdateSubresource( m_EnvDrawConstants.Get(), 0, nullptr, &constants, 0, 0 );
            ID3D11Buffer * buffer = m_EnvDrawConstants.Get();
            m_Context->PSSetConstantBuffers( 0, 1, &buffer );
        }
        CaptureEnv( index_count, m_BatchStartIndex, m_MirrorCam, true, depth, m, background, decalLike, nudge, true );
        if (fog) { ID3D11Buffer * buffer = m_DrawConstants.Get(); m_Context->PSSetConstantBuffers( 0, 1, &buffer ); }
        if (render[rs::ZENABLE] && render[rs::ZWRITEENABLE]) m_EnvMirrorDepthWritten = true;
        ID3D11RenderTargetView * target = m_FrameView.Get();
        m_Context->OMSetRenderTargets( 1, &target, m_DepthView.Get() );
        const D3D11_VIEWPORT viewport = {0, 0, static_cast<float>(m_RenderWidth), static_cast<float>(m_RenderHeight), 0, 1};
        m_Context->RSSetViewports( 1, &viewport );
        const D3D11_RECT scissor = ScaledClip();
        m_Context->RSSetScissorRects( 1, &scissor );
    }

    // The side cube built over the last round of passes (its mips made) becomes the one read; the other is built
    // next, cleared at its first capture.
    void Driver::EndSkyCycle()
    {
        ReplayDeferred();
        if (m_SkyCleared && m_SkyCubes[m_SkyCurrent].srv)
        {
            const int mark = BusyMark();
            m_Context->GenerateMips( m_SkyCubes[m_SkyCurrent].srv.Get() );
            BusyDone( mark, 3 );
            m_SkyCurrent ^= 1; m_SkyReady = true;
        }
        m_SkyCleared = false; m_SkyDoneFlip = m_FlipCount;
    }

    void Driver::EndSideCycle()
    {
        EndSkyCycle();
        ReplayDeferred(); // its records go into the cube being finished
        m_SideKinds = 0;
        if (m_SideCaptured && m_SideCleared && m_SideCubes[m_SideCurrent].srv)
        {
            const int mark = BusyMark();
            m_Context->GenerateMips( m_SideCubes[m_SideCurrent].srv.Get() );
            BusyDone( mark, 3 );
            m_SideCurrent ^= 1; m_SideReady = true; m_SideDoneFlip = m_FlipCount;
            // Draws from here on read the other cube: its anchor goes with it.
            if (m_EnvCaptureValid && m_ReflectOn) { SideShift(); m_Context->UpdateSubresource( m_ReflectOn.Get(), 0, nullptr, &m_ReflectOnData, 0, 0 ); }
        }
        m_SideCaptured = m_SideCleared = false; m_SideAnchored = false;
    }

    // The side cube being read holds the scene about its anchor; the car is now elsewhere. The shaders take a reflected
    // ray down to the ground (the car's centre is m_EnvGroundHeight above it along the car's up axis) and look that
    // point up from the anchor, so nearby road slides with the car instead of jumping at each new cube.
    void Driver::SideShift()
    {
        const float * a = m_SideAnchor[m_SideCurrent ^ 1];
        for (int c = 0; c < 3; ++c) m_ReflectOnData.side[c] = m_EnvCarPos[c] - a[c];
        m_ReflectOnData.side[3] = m_EnvGroundHeight;
        m_ReflectOnData.params[2] = m_SideReady && m_SideCubes[m_SideCurrent ^ 1].depthSrv ? 1.0f : 0.0f; // SideDistance readable
        m_ReflectOnData.carInfo[1] = m_FacesOn && m_SideReady && m_CubeFreeGs && m_SideFreeCubes[m_SideCurrent ^ 1].depthSrv ? 1.0f : 0.0f;
        for (int f = 0; f < 6; ++f)
            for (int i = 0; i < MaxEnvCars; ++i)
            {
                for (int c = 0; c < 3; ++c) m_ReflectOnData.faceCars[f * 16 + i][c] = i < m_FaceCarCount[f] ? m_FaceCars[f][i][c] - m_FaceAnchor[f][c] : 1e6f;
                m_ReflectOnData.faceCars[f * 16 + i][3] = 0.0f;
            }
        for (int f = 0; f < 6; ++f)
        {
            const float * o = m_FacesOn ? m_FaceAnchor[f] : a; // face by face, or the whole cube's anchor
            for (int c = 0; c < 3; ++c) m_ReflectOnData.faces[f][c] = m_EnvCarPos[c] - o[c];
            m_ReflectOnData.faces[f][3] = 0.0f;
        }
    }

    // A face pass begins (VrReflectionFaces): its face of the side and sky cubes being built is cleared now, before
    // its records replay; whole-cube clears and the other passes' rounds stay off while the face passes run.
    void Driver::BeginFace( unsigned face )
    {
        if (!m_FacesOn)
        {
            if (!m_SideQueue.empty() || !m_SkyQueue.empty()) ReplayDeferred(); // what other passes queued goes in first
            m_FacesOn = true; m_FacesDrawn = m_FacesRead = 0; m_SideReady = m_SkyReady = false; m_SideKinds = 0;
        }
        m_FaceFlip = m_FlipCount; ++m_FacePasses;
        for (int c = 0; c < 3; ++c) m_FaceAnchorNew[face][c] = m_EnvCarPos[c]; // until its first batch
        if (!m_ConfigDynReflect || !m_CubeGs || !EnsureEnvCubes()) return;
        auto & side = m_SideCubes[m_SideCurrent];
        auto & sky = m_SkyCubes[m_SkyCurrent];
        const float clear[4] = {0, 0, 0, 0};
        if (side.faceRtv[face]) m_Context->ClearRenderTargetView( side.faceRtv[face].Get(), clear );
        if (side.faceDsv[face]) m_Context->ClearDepthStencilView( side.faceDsv[face].Get(), D3D11_CLEAR_DEPTH, 1.0f, 0 );
        if (sky.faceRtv[face]) m_Context->ClearRenderTargetView( sky.faceRtv[face].Get(), clear );
        auto & free = m_SideFreeCubes[m_SideCurrent];
        if (free.faceRtv[face]) m_Context->ClearRenderTargetView( free.faceRtv[face].Get(), clear );
        if (free.faceDsv[face]) m_Context->ClearDepthStencilView( free.faceDsv[face].Get(), D3D11_CLEAR_DEPTH, 1.0f, 0 );
        std::memcpy( m_FaceCarsNew[face], m_EnvCarAbs, sizeof( m_EnvCarAbs ) ); m_FaceCarCountNew[face] = m_EnvCarCount; // where the opponents are as it is taken
        m_SideCaptured = m_SideCleared = m_SkyCleared = true;
        m_FacesDrawn |= 1u << face;
    }

    // At the flip: the faces drawn this flip go over to the cubes being read (level 0, the rest rebuilt) with the
    // places they were taken from. The cubes count as read once all six have been drawn.
    void Driver::CommitFaces()
    {
        const unsigned drawn = m_FacesDrawn;
        m_FacesDrawn = 0;
        auto & sideW = m_SideCubes[m_SideCurrent], & sideR = m_SideCubes[m_SideCurrent ^ 1];
        auto & freeW = m_SideFreeCubes[m_SideCurrent], & freeR = m_SideFreeCubes[m_SideCurrent ^ 1];
        auto & skyW = m_SkyCubes[m_SkyCurrent], & skyR = m_SkyCubes[m_SkyCurrent ^ 1];
        if (!m_FacesOn || !sideW.color || !sideR.color || !skyW.color || !skyR.color) return;
        const int mark = BusyMark();
        D3D11_TEXTURE2D_DESC sd, kd;
        sideW.color->GetDesc( &sd ); skyW.color->GetDesc( &kd );
        for (UINT f = 0; f < 6; ++f)
        {
            if (!(drawn & (1u << f))) continue;
            m_Context->CopySubresourceRegion( sideR.color.Get(), D3D11CalcSubresource( 0, f, sd.MipLevels ), 0, 0, 0, sideW.color.Get(), D3D11CalcSubresource( 0, f, sd.MipLevels ), nullptr );
            m_Context->CopySubresourceRegion( skyR.color.Get(), D3D11CalcSubresource( 0, f, kd.MipLevels ), 0, 0, 0, skyW.color.Get(), D3D11CalcSubresource( 0, f, kd.MipLevels ), nullptr );
            if (sideW.depth && sideR.depth) m_Context->CopySubresourceRegion( sideR.depth.Get(), D3D11CalcSubresource( 0, f, 1 ), 0, 0, 0, sideW.depth.Get(), D3D11CalcSubresource( 0, f, 1 ), nullptr );
            if (freeW.color && freeR.color)
            {
                m_Context->CopySubresourceRegion( freeR.color.Get(), D3D11CalcSubresource( 0, f, sd.MipLevels ), 0, 0, 0, freeW.color.Get(), D3D11CalcSubresource( 0, f, sd.MipLevels ), nullptr );
                m_Context->CopySubresourceRegion( freeR.depth.Get(), D3D11CalcSubresource( 0, f, 1 ), 0, 0, 0, freeW.depth.Get(), D3D11CalcSubresource( 0, f, 1 ), nullptr );
            }
            std::memcpy( m_FaceAnchor[f], m_FaceAnchorNew[f], sizeof( m_FaceAnchor[f] ) );
            std::memcpy( m_FaceCars[f], m_FaceCarsNew[f], sizeof( m_FaceCars[f] ) ); m_FaceCarCount[f] = m_FaceCarCountNew[f];
        }
        m_Context->GenerateMips( sideR.srv.Get() );
        if (freeR.srv) m_Context->GenerateMips( freeR.srv.Get() );
        m_Context->GenerateMips( skyR.srv.Get() );
        BusyDone( mark, 3 );
        m_FacesRead |= drawn;
        m_SideReady = m_SkyReady = m_FacesRead == 63u;
        m_SideDoneFlip = m_SkyDoneFlip = m_FlipCount;
        if (m_EnvCaptureValid && m_ReflectOn) { SideShift(); m_Context->UpdateSubresource( m_ReflectOn.Get(), 0, nullptr, &m_ReflectOnData, 0, 0 ); }
    }

    // VrDumpCubes: this flip's cubes after its replay, every mip, faces +X -X +Y -Y +Z -Z (raw RGBA, mip after mip
    // per face) next to the log: env_live<flip> (built this flip, read by the next flip's eyes), env_side (being
    // read), env_sky (being read).
    void Driver::DumpEnvCube()
    {
        Log( "Env cube dump flip %llu: live %u captured %d ready %d frames %llu, side %u ready %d done %llu shift %.3f %.3f %.3f %.3f, sky %u ready %d", (unsigned long long)m_FlipCount, m_EnvCurrent, m_EnvCaptured ? 1 : 0, m_EnvReady ? 1 : 0, (unsigned long long)m_EnvFrames, m_SideCurrent, m_SideReady ? 1 : 0, (unsigned long long)m_SideDoneFlip, m_ReflectOnData.side[0], m_ReflectOnData.side[1], m_ReflectOnData.side[2], m_ReflectOnData.side[3], m_SkyCurrent, m_SkyReady ? 1 : 0 );
        if (m_FacesOn)
        {
            const auto & s = m_ReflectOnData.faces;
            Log( "  faces read %02x, shift from each: %.3f %.3f %.3f / %.3f %.3f %.3f / %.3f %.3f %.3f / %.3f %.3f %.3f / %.3f %.3f %.3f / %.3f %.3f %.3f", m_FacesRead,
                s[0][0], s[0][1], s[0][2], s[1][0], s[1][1], s[1][2], s[2][0], s[2][1], s[2][2], s[3][0], s[3][1], s[3][2], s[4][0], s[4][1], s[4][2], s[5][0], s[5][1], s[5][2] );
        }
        Log( "  car %.3f %.3f %.3f, cube near %g far %g", m_EnvCarPos[0], m_EnvCarPos[1], m_EnvCarPos[2], m_EnvNear, m_EnvFar );
        Log( "  opponents %d, cars-free side cube %s", m_EnvCarCount, m_ReflectOnData.carInfo[1] > 0.5f ? "read" : "not read" );
        for (int i = 0; i < m_EnvCarCount; ++i)
            Log( "  opponent %d at %.3f %.3f %.3f from the car, half %.2f %.2f %.2f; when each face was taken (from its place): %.2f %.2f %.2f / %.2f %.2f %.2f / %.2f %.2f %.2f / %.2f %.2f %.2f / %.2f %.2f %.2f / %.2f %.2f %.2f", i,
                m_ReflectOnData.cars[i * 4 + 3][0], m_ReflectOnData.cars[i * 4 + 3][1], m_ReflectOnData.cars[i * 4 + 3][2], m_ReflectOnData.cars[i * 4][3], m_ReflectOnData.cars[i * 4 + 1][3], m_ReflectOnData.cars[i * 4 + 2][3],
                m_ReflectOnData.faceCars[i][0], m_ReflectOnData.faceCars[i][1], m_ReflectOnData.faceCars[i][2], m_ReflectOnData.faceCars[16 + i][0], m_ReflectOnData.faceCars[16 + i][1], m_ReflectOnData.faceCars[16 + i][2],
                m_ReflectOnData.faceCars[32 + i][0], m_ReflectOnData.faceCars[32 + i][1], m_ReflectOnData.faceCars[32 + i][2], m_ReflectOnData.faceCars[48 + i][0], m_ReflectOnData.faceCars[48 + i][1], m_ReflectOnData.faceCars[48 + i][2],
                m_ReflectOnData.faceCars[64 + i][0], m_ReflectOnData.faceCars[64 + i][1], m_ReflectOnData.faceCars[64 + i][2], m_ReflectOnData.faceCars[80 + i][0], m_ReflectOnData.faceCars[80 + i][1], m_ReflectOnData.faceCars[80 + i][2] );
        for (int which = 0; which < 6; ++which) // live, side, sky colour; the side cube's depth (floats, one level); the cars-free side cube, its depth
        {
            const auto & cube = which == 0 ? m_EnvCubes[m_EnvCurrent] : which == 2 ? m_SkyCubes[m_SkyCurrent ^ 1] : which >= 4 ? m_SideFreeCubes[m_SideCurrent ^ 1] : m_SideCubes[m_SideCurrent ^ 1];
            ID3D11Texture2D * texture = which == 3 || which == 5 ? cube.depth.Get() : cube.color.Get();
            if (!texture) continue;
            D3D11_TEXTURE2D_DESC desc; texture->GetDesc( &desc );
            desc.Usage = D3D11_USAGE_STAGING; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ; desc.BindFlags = 0; desc.MiscFlags = 0;
            ComPtr<ID3D11Texture2D> staging;
            if (FAILED( m_Device->CreateTexture2D( &desc, nullptr, staging.Put() ) )) continue;
            m_Context->CopyResource( staging.Get(), texture );
            std::string path = m_LogPath;
            const std::size_t slash = path.find_last_of( "\\/" );
            path = (slash == std::string::npos ? std::string() : path.substr( 0, slash + 1 )) + (which == 0 ? "env_live" : which == 1 ? "env_side" : which == 2 ? "env_sky" : which == 3 ? "env_sidedepth" : which == 4 ? "env_sidefree" : "env_sidefreedepth") + std::to_string( m_FlipCount ) + ".rgba";
            FILE * file = std::fopen( path.c_str(), "wb" );
            if (!file) continue;
            for (UINT face = 0; face < 6; ++face)
                for (UINT mip = 0; mip < desc.MipLevels; ++mip)
                {
                    D3D11_MAPPED_SUBRESOURCE mapped = {};
                    const UINT sub = face * desc.MipLevels + mip, size = std::max( 1u, desc.Width >> mip );
                    if (FAILED( m_Context->Map( staging.Get(), sub, D3D11_MAP_READ, 0, &mapped ) )) continue;
                    for (UINT y = 0; y < size; ++y) std::fwrite( static_cast<const char *>( mapped.pData ) + std::size_t( y ) * mapped.RowPitch, 4, size, file );
                    m_Context->Unmap( staging.Get(), sub );
                }
            std::fclose( file );
            Log( "  %s %u mips %u", path.c_str(), desc.Width, desc.MipLevels );
        }
    }

    // Decal offset of the batch: every vertex its triangles use sits the same dz off the view's depth mapping
    // (z = dc + e0*rhw + bias) when the game pulled the batch toward the camera on purpose (car shadows, skid marks,
    // road marks, light glows: whole 1/32768 steps of its z, ten at most); batches from another mapping (the car body's
    // near plane) vary and get none. Only the vertices in use count: a polygon the game cut at its near plane or the
    // screen edge leaves the cut-off corners in the batch, with numbers that mean nothing (the player's own car shadow
    // is such a batch in every frame: read with those corners it had no offset, and one tenth of the game's pull left
    // it fighting the road for depth, flickering all the time in the eyes). Distant decals carry one or two steps
    // whose float spread across a big quad reaches ~1e-6: the window is relative.
    // The car shadows. Up to some 20 m away the game lays a car's shadow on the road as four quads (2 x 2, each corner at the
    // road's height), further away as one flat quad of 2.1 x 4.3 m. Over a road that is not flat a part of that one quad lies
    // some centimetres under the drawn road, another part with every metre the car drives: in the eyes the shadow was cut
    // off bit by bit and came back whole, a dozen times a second, like z fighting. No pull by a fixed distance settles
    // that: what a height of a few centimetres is worth in distance along the line of sight grows with the distance and as
    // the eye sinks towards the plane of the road there. So the quad is depth-tested as if it lay `lift` metres higher: along
    // every line of sight the raised plane is at the share 1 - lift / height of the distance (height: the eye over the plane
    // of the quad), one number for the whole quad. Nearly edge-on that share would run away: it ends at a fifth and fades out
    // once the eye is below the plane, so that a crest that really covers the shadow goes on covering it. The car itself is
    // drawn right after its shadow and covers it as before.
    float Driver::ShadowLift( const float pinhole[4], float lift ) const
    {
        const auto & render = m_D3D.m_Render;
        if (!(lift > 0) || m_BatchIndices.size() != 6 || m_BatchVertices.size() != 4 || !(pinhole[0] > 0) || !(pinhole[1] > 0)) return 0.0f;
        if (!render[rs::ALPHABLENDENABLE] || render[rs::ZWRITEENABLE] || !render[rs::ZENABLE] || render[rs::ZFUNC] != 4 || render[rs::SRCBLEND] != 5 || render[rs::DESTBLEND] != 6) return 0.0f;
        double p[4][3], c[3] = {};
        for (unsigned i = 0; i < 4; ++i)
        {
            const auto & v = m_BatchVertices[i];
            if ((v.m_Diffuse & 0xFFFFFF) != 0xFFFFFF || !(v.m_Rhw > 1e-5f) || v.m_Rhw > 5.0f) return 0.0f;
            p[i][2] = 1.0 / v.m_Rhw; p[i][0] = (v.m_X - pinhole[2]) / pinhole[0] * p[i][2]; p[i][1] = (pinhole[3] - v.m_Y) / pinhole[1] * p[i][2];
            for (unsigned k = 0; k < 3; ++k) c[k] += p[i][k] / 4;
        }
        double n[3] = {}; // the normal, upwards: both triangles' cross products by area
        for (unsigned t = 0; t < 6; t += 3)
        {
            const unsigned i = m_BatchIndices[t], j = m_BatchIndices[t + 1], l = m_BatchIndices[t + 2];
            if (i > 3 || j > 3 || l > 3) return 0.0f;
            const double u[3] = {p[j][0] - p[i][0], p[j][1] - p[i][1], p[j][2] - p[i][2]}, v[3] = {p[l][0] - p[i][0], p[l][1] - p[i][1], p[l][2] - p[i][2]};
            if (u[0] * u[0] + u[1] * u[1] + u[2] * u[2] > 64 || v[0] * v[0] + v[1] * v[1] + v[2] * v[2] > 64) return 0.0f; // larger than a car
            const double m[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]}, sign = m[1] < 0 ? -1.0 : 1.0;
            for (unsigned k = 0; k < 3; ++k) n[k] += sign * m[k];
        }
        const double length = std::sqrt( n[0] * n[0] + n[1] * n[1] + n[2] * n[2] );
        if (!(length > 1e-9) || n[1] < 0.5 * length) return 0.0f; // not lying on the ground
        const double height = -(n[0] * c[0] + n[1] * c[1] + n[2] * c[2]) / length, most = 0.2, low = lift / most;
        const double share = height >= low ? lift / height : most * std::clamp( (height + low) / (2 * low), 0.0, 1.0 );
        return std::max( float( 1.0 / (1.0 - share) ), 1.000001f );
    }

    void Driver::ShadowTraceWrapped() { if (m_ShadowTrace) for (auto & row : m_ShadowRows) if (row.flip == m_FlipCount) { row.lost = true; row.blocks[0].clear(); row.blocks[1].clear(); } } // the triangles of this frame's shadows so far are gone: no later count

    int Driver::ShadowTraceBatch( UINT index_count, float nudge )
    {
        const std::size_t count = m_BatchVertices.size();
        if (m_BatchIndices.size() != 6 || count != 4) return -1; // the car shadows: single quads, white, their texture darkens
        ShadowRow row{}; row.box[0] = row.box[1] = 1e9f; row.box[2] = row.box[3] = -1e9f;
        float lo = 1e30f, hi = -1e30f; unsigned alpha = 0, thin = 255, sum = 0, used = 0;
        for (const std::uint16_t i : m_BatchIndices)
        {
            if (i >= count) continue;
            const auto & v = m_BatchVertices[i];
            if ((v.m_Diffuse & 0xFFFFFF) != 0xFFFFFF) return -1;
            alpha = std::max( alpha, unsigned( v.m_Diffuse >> 24 ) ); thin = std::min( thin, unsigned( v.m_Diffuse >> 24 ) ); sum += v.m_Diffuse >> 24; ++used;
            lo = std::min( lo, v.m_Rhw ); hi = std::max( hi, v.m_Rhw );
            row.box[0] = std::min( row.box[0], v.m_X ); row.box[1] = std::min( row.box[1], v.m_Y ); row.box[2] = std::max( row.box[2], v.m_X ); row.box[3] = std::max( row.box[3], v.m_Y );
        }
        if (!(lo > 0) || !alpha) return -1;
        if (!m_ShadowNoColour)
        {
            D3D11_BLEND_DESC b = {}; m_Device->CreateBlendState( &b, m_ShadowNoColour.Put() ); // write mask 0
            D3D11_DEPTH_STENCIL_DESC z = {}; m_Device->CreateDepthStencilState( &z, m_ShadowNoDepth.Put() );
        }
        if (m_ShadowFlip != m_FlipCount) { m_ShadowFlip = m_FlipCount; m_ShadowOrder = 0; ShadowTraceWrite( false ); }
        row.queued = m_EyeQueue.size(); row.flip = m_FlipCount; row.order = m_ShadowOrder++; row.vertices = unsigned( count ); row.nearM = 1.0f / hi; row.farM = 1.0f / lo; row.steps = nudge * 32768.0f; row.alpha[0] = sum / std::max( used, 1u ); row.alpha[1] = alpha; (void)thin;
        for (auto & eye : row.query)
            for (auto & q : eye)
            {
                if (!m_ShadowFree.empty()) { q = m_ShadowFree.back(); m_ShadowFree.pop_back(); continue; }
                const D3D11_QUERY_DESC desc = {D3D11_QUERY_OCCLUSION, 0};
                if (FAILED( m_Device->CreateQuery( &desc, q.Put() ) )) return -1;
            }
        m_ShadowRows.push_back( row );
        (void)index_count;
        return int( m_ShadowRows.size() ) - 1;
    }

    // One shadow against the finished depth of this eye (after its whole queue, cars and all): what of it ends up seen.
    void Driver::ShadowTraceDraw( const DeferredDraw & d, unsigned eye )
    {
        if (std::size_t( d.trace ) >= m_ShadowRows.size()) return;
        auto & row = m_ShadowRows[std::size_t( d.trace )]; auto & q = row.query[eye];
        ID3D11Buffer * drawBuffer = m_DrawBlockBuffer.Get(), * eyeBuffer = m_EyeBlockBuffer.Get(), * reflect = m_ReflectOff.Get();
        const UINT sixteen = 16, drawFirst = d.drawSlot * 16; const float factor[4] = {};
        m_Context->PSSetShader( m_ScenePs.Get(), nullptr, 0 ); m_Context->VSSetConstantBuffers( 3, 1, &reflect ); m_Context->PSSetConstantBuffers( 3, 1, &reflect );
        m_Context->PSSetShaderResources( 0, 2, d.views ); m_Context->PSSetSamplers( 0, 2, d.samplers ); m_Context->RSSetState( d.raster );
        m_Context1->VSSetConstantBuffers1( 0, 1, &drawBuffer, &drawFirst, &sixteen ); m_Context1->PSSetConstantBuffers1( 0, 1, &drawBuffer, &drawFirst, &sixteen );
        const auto counted = [&]( ID3D11Query * query, UINT slot )
        {
            const UINT first = slot * 16; m_Context1->VSSetConstantBuffers1( 1, 1, &eyeBuffer, &first, &sixteen );
            m_Context->Begin( query ); m_Context->DrawIndexed( d.count, d.start, d.base ); m_Context->End( query );
        };
        m_Context->OMSetBlendState( m_ShadowNoColour.Get(), factor, 0xFFFFFFFF ); m_Context->OMSetDepthStencilState( d.depth, d.stencilRef );
        counted( q[0].Get(), d.eyeSlot[eye] ); counted( q[2].Get(), d.traceSlot[eye][0] ); counted( q[3].Get(), d.traceSlot[eye][1] );
        m_Context->OMSetDepthStencilState( m_ShadowNoDepth.Get(), 0 ); counted( q[1].Get(), d.eyeSlot[eye] );
        if (m_ShadowPaint)
        {
            if (!m_ShadowTint)
            {
                D3D11_BLEND_DESC b = {}; auto & t = b.RenderTarget[0]; t.BlendEnable = TRUE; t.SrcBlend = D3D11_BLEND_ZERO; t.DestBlend = D3D11_BLEND_BLEND_FACTOR; t.BlendOp = D3D11_BLEND_OP_ADD;
                t.SrcBlendAlpha = D3D11_BLEND_ZERO; t.DestBlendAlpha = D3D11_BLEND_ONE; t.BlendOpAlpha = D3D11_BLEND_OP_ADD; t.RenderTargetWriteMask = 15;
                m_Device->CreateBlendState( &b, m_ShadowTint.Put() );
            }
            const float tint[2][4] = {{1, 0, 0, 1}, {0, 0, 1, 1}};
            m_Context->OMSetBlendState( m_ShadowTint.Get(), tint[row.pull > 0 ? 0 : 1], 0xFFFFFFFF );
            m_Context->DrawIndexed( d.count, d.start, d.base );
        }
    }

    void Driver::ShadowTraceWrite( bool all )
    {
        if (!m_ShadowFile)
        {
            if (m_ShadowRows.empty()) return;
            char path[MAX_PATH] = {}; ::GetModuleFileNameA( nullptr, path, MAX_PATH ); std::string file = path; file = file.substr( 0, file.find_last_of( '\\' ) + 1 ) + "VRLogs\\shadow_trace.csv";
            m_ShadowFile = std::fopen( file.c_str(), "w" ); if (!m_ShadowFile) { m_ShadowTrace = false; m_ShadowRows.clear(); return; }
            std::fprintf( m_ShadowFile, "flip,split,order,batch,vertices,near,far,steps,flat5cm,alphamean,alphamax,x0,y0,x1,y1,drawn0,covers0,pull10_0,pull40_0,drawn1,covers1,pull10_1,pull40_1\n" );
        }
        // Rows are only referred to within their own frame; those three flips old have their counts (a wait at worst).
        if (!all && (m_ShadowRows.empty() || m_ShadowRows.front().flip + 3 > m_FlipCount)) return;
        std::vector<ShadowRow> keep;
        for (auto & row : m_ShadowRows)
        {
            if (!all && row.flip + 3 > m_FlipCount) { keep.push_back( row ); continue; }
            unsigned long long n[2][4] = {};
            for (unsigned e = 0; e < 2; ++e) for (unsigned k = 0; k < 4; ++k)
            {
                UINT64 value = 0; HRESULT r = S_FALSE;
                for (int tries = 0; tries < 20000 && (r = m_Context->GetData( row.query[e][k].Get(), &value, sizeof( value ), 0 )) == S_FALSE; ++tries) YieldProcessor();
                n[e][k] = r == S_OK ? value : ~0ull; m_ShadowFree.push_back( row.query[e][k] );
            }
            std::fprintf( m_ShadowFile, "%llu,%d,%u,%zu,%u,%.2f,%.2f,%.2f,%.4f,%u,%u,%.2f,%.2f,%.2f,%.2f,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld\n", (unsigned long long)row.flip, row.lost ? 2 : row.split ? 1 : 0, row.order, row.queued, row.vertices, row.nearM, row.farM, row.steps, row.pull, row.alpha[0], row.alpha[1],
                row.box[0], row.box[1], row.box[2], row.box[3], n[0][0], n[0][1], n[0][2], n[0][3], n[1][0], n[1][1], n[1][2], n[1][3] );
        }
        m_ShadowRows.swap( keep ); std::fflush( m_ShadowFile );
    }

    float Driver::BatchNudge( float dc, float e0 ) const
    {
        const std::size_t count = m_BatchVertices.size();
        float lo = 1e30f, hi = -1e30f;
        const auto take = [&]( const TlVertex & v ) { const float dz = v.m_Z - (dc + e0 * v.m_Rhw + m_DepthBias); lo = std::min( lo, dz ); hi = std::max( hi, dz ); };
        if (m_BatchIndices.empty() || m_TestNudgeAll) for (const auto & v : m_BatchVertices) take( v );
        else for (const std::uint16_t i : m_BatchIndices) if (i < count) take( m_BatchVertices[i] );
        if (!(lo <= hi)) return 0.0f;
        return hi - lo < std::max( 2e-6f, 0.2f * std::abs( lo ) ) && std::abs( lo ) > 1e-5f && std::abs( lo ) < 0.1f && (hi < 0.0f) == (lo < 0.0f) ? 0.5f * (lo + hi) : 0.0f;
    }

    UINT Driver::PushBlock( std::vector<std::uint8_t> & blocks, const void * data, std::size_t bytes )
    {
        const UINT slot = UINT( blocks.size() / 256 );
        blocks.resize( blocks.size() + 256 );
        std::memcpy( blocks.data() + std::size_t( slot ) * 256, data, std::min<std::size_t>( bytes, 256 ) );
        return slot;
    }

    // Constant buffer offsets (D3D11.1) let one upload hold every record's constants; without them the immediate
    // path stays.
    bool Driver::DeferInit()
    {
        if (m_DeferReady) return true;
        if (!m_ConfigDeferEyes || !m_Device || !m_Context) return false;
        D3D11_FEATURE_DATA_D3D11_OPTIONS options = {};
        if (FAILED( m_Device->CheckFeatureSupport( D3D11_FEATURE_D3D11_OPTIONS, &options, sizeof( options ) ) ) || !options.ConstantBufferOffsetting ||
            FAILED( m_Context->QueryInterface( __uuidof( ID3D11DeviceContext1 ), reinterpret_cast<void **>( m_Context1.Put() ) ) ))
        { m_ConfigDeferEyes = false; Log( "Deferred eye draws unavailable (no constant buffer offsets)" ); return false; }
        m_DeferReady = true;
        Log( "Deferred eye draws: batches replayed per target at the flip" );
        return true;
    }

    void Driver::ReplayDeferred()
    {
        if (m_EyeQueue.empty() && m_CubeQueue.empty() && m_SideQueue.empty() && m_SkyQueue.empty()) { m_DrawBlocks.clear(); m_EyeBlocks.clear(); return; } // no record refers to a block
        ++m_HitchReplays;
        struct TraceClock { std::int64_t * sum; LARGE_INTEGER t0{}; TraceClock( std::int64_t * s ) : sum( s ) { if (sum) ::QueryPerformanceCounter( &t0 ); } ~TraceClock() { if (!sum) return; LARGE_INTEGER t1; ::QueryPerformanceCounter( &t1 ); *sum += t1.QuadPart - t0.QuadPart; } } traceClock{ m_TraceFile ? &m_TraceReplayTicks : nullptr };
        ++m_TraceReplays;
        if (!m_DeferReady) { m_EyeQueue.clear(); m_CubeQueue.clear(); m_SideQueue.clear(); m_SkyQueue.clear(); m_DrawBlocks.clear(); m_EyeBlocks.clear(); return; }
        auto upload = [this]( ComPtr<ID3D11Buffer> & buffer, UINT & capacity, const std::vector<std::uint8_t> & blocks ) -> bool
        {
            const UINT bytes = UINT( blocks.size() );
            if (!bytes) return true;
            // Constant buffers take no partial UpdateSubresource: a dynamic one, mapped with discard, written once.
            if (!buffer || capacity < bytes)
            {
                D3D11_BUFFER_DESC desc = {}; desc.Usage = D3D11_USAGE_DYNAMIC; desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER; desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
                desc.ByteWidth = std::max<UINT>( bytes * 2, 1u << 20 );
                buffer.Reset(); capacity = 0;
                if (FAILED( m_Device->CreateBuffer( &desc, nullptr, buffer.Put() ) )) { Log( "Deferred eye draws: constant buffer of %u bytes failed", desc.ByteWidth ); return false; }
                capacity = desc.ByteWidth;
            }
            D3D11_MAPPED_SUBRESOURCE mapped = {};
            if (FAILED( m_Context->Map( buffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped ) )) return false;
            std::memcpy( mapped.pData, blocks.data(), bytes );
            m_Context->Unmap( buffer.Get(), 0 );
            return true;
        };
        // Shadow trace: the shadows of this frame's earlier pieces are counted again after this one (what is drawn later may
        // cover them): their constants go along once more. The last count stays.
        std::vector<DeferredDraw> shadowsAgain;
        if (m_ShadowTrace && !m_EyeQueue.empty())
        {
            for (auto & row : m_ShadowRows)
            {
                if (row.flip != m_FlipCount || row.blocks[0].empty()) continue;
                DeferredDraw d = row.draw; d.drawSlot = PushBlock( m_DrawBlocks, row.blocks[0].data(), 256 );
                UINT slot[6]; for (unsigned n = 0; n < 6; ++n) slot[n] = PushBlock( m_EyeBlocks, row.blocks[1].data() + n * 256, 256 );
                d.eyeSlot[0] = slot[0]; d.eyeSlot[1] = slot[1]; for (unsigned e = 0; e < 2; ++e) for (unsigned n = 0; n < 2; ++n) d.traceSlot[e][n] = slot[2 + e * 2 + n];
                shadowsAgain.push_back( d ); row.split = true;
            }
            for (const auto & d : m_EyeQueue)
            {
                if (d.trace < 0 || std::size_t( d.trace ) >= m_ShadowRows.size()) continue;
                auto & row = m_ShadowRows[std::size_t( d.trace )]; row.draw = d;
                const auto keep = []( std::vector<std::uint8_t> & to, const std::vector<std::uint8_t> & from, UINT slot ) { to.insert( to.end(), from.begin() + std::ptrdiff_t( slot ) * 256, from.begin() + (std::ptrdiff_t( slot ) + 1) * 256 ); };
                keep( row.blocks[0], m_DrawBlocks, d.drawSlot );
                for (const UINT slot : {d.eyeSlot[0], d.eyeSlot[1], d.traceSlot[0][0], d.traceSlot[0][1], d.traceSlot[1][0], d.traceSlot[1][1]}) keep( row.blocks[1], m_EyeBlocks, slot );
            }
        }
        const bool ok = upload( m_DrawBlockBuffer, m_DrawBlockCapacity, m_DrawBlocks ) && upload( m_EyeBlockBuffer, m_EyeBlockCapacity, m_EyeBlocks );
        if (ok)
        {
            ID3D11Buffer * vertexBuffer = m_VertexBuffer.Get(); UINT stride = sizeof( TlVertex ), offset = 0;
            m_Context->IASetInputLayout( m_SceneLayout.Get() );
            m_Context->IASetVertexBuffers( 0, 1, &vertexBuffer, &stride, &offset );
            m_Context->IASetIndexBuffer( m_IndexBuffer.Get(), DXGI_FORMAT_R16_UINT, 0 );
            m_Context->IASetPrimitiveTopology( D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );
            m_Context->VSSetShader( m_SceneVs.Get(), nullptr, 0 );
            const float factor[4] = {};
            const UINT sixteen = 16;
            // One target's pass over a queue; state set only when it changes from the previous record.
            auto pass = [&]( const std::vector<DeferredDraw> & queue, unsigned eyeIndex, bool cube )
            {
                ID3D11BlendState * blend = nullptr; ID3D11DepthStencilState * depth = nullptr; ID3D11RasterizerState * raster = nullptr; UINT stencil = ~0u;
                ID3D11ShaderResourceView * views[2] = {reinterpret_cast<ID3D11ShaderResourceView *>( 1 ), nullptr}; ID3D11SamplerState * samplers[2] = {};
                int env = -1; unsigned face = ~0u;
                for (const auto & d : queue)
                {
                    if (cube && d.face != face) { face = d.face; ID3D11Buffer * faceBuffer = m_CubeFaceBuffers[std::min( face, 6u )].Get(); m_Context->GSSetConstantBuffers( 6, 1, &faceBuffer ); }
                    if (d.blend != blend) { blend = d.blend; m_Context->OMSetBlendState( blend, factor, 0xFFFFFFFF ); }
                    if (d.depth != depth || d.stencilRef != stencil) { depth = d.depth; stencil = d.stencilRef; m_Context->OMSetDepthStencilState( depth, stencil ); }
                    if (d.raster != raster) { raster = d.raster; m_Context->RSSetState( raster ); }
                    if (std::memcmp( views, d.views, sizeof( views ) )) { std::memcpy( views, d.views, sizeof( views ) ); m_Context->PSSetShaderResources( 0, 2, views ); }
                    if (std::memcmp( samplers, d.samplers, sizeof( samplers ) )) { std::memcpy( samplers, d.samplers, sizeof( samplers ) ); m_Context->PSSetSamplers( 0, 2, samplers ); }
                    if (!cube && int( d.env ) != env)
                    {
                        env = int( d.env );
                        ID3D11Buffer * reflect = d.env ? m_ReflectOn.Get() : m_ReflectOff.Get();
                        m_Context->VSSetConstantBuffers( 3, 1, &reflect ); m_Context->PSSetConstantBuffers( 3, 1, &reflect );
                        m_Context->PSSetShader( d.env ? m_ReflectPs.Get() : m_ScenePs.Get(), nullptr, 0 );
                    }
                    const UINT drawFirst = d.drawSlot * 16, eyeFirst = d.eyeSlot[eyeIndex] * 16;
                    ID3D11Buffer * drawBuffer = m_DrawBlockBuffer.Get(), * eyeBuffer = m_EyeBlockBuffer.Get();
                    m_Context1->VSSetConstantBuffers1( 0, 1, &drawBuffer, &drawFirst, &sixteen );
                    m_Context1->PSSetConstantBuffers1( 0, 1, &drawBuffer, &drawFirst, &sixteen );
                    m_Context1->VSSetConstantBuffers1( 1, 1, &eyeBuffer, &eyeFirst, &sixteen );
                    if (cube) m_Context1->GSSetConstantBuffers1( 1, 1, &eyeBuffer, &eyeFirst, &sixteen );
                    const bool counted = !cube && d.ordinal;
                    if (counted && !m_SamplesQuery) { D3D11_QUERY_DESC q = {D3D11_QUERY_OCCLUSION, 0}; m_Device->CreateQuery( &q, m_SamplesQuery.Put() ); }
                    if (counted && m_SamplesQuery) m_Context->Begin( m_SamplesQuery.Get() );
                    m_Context->DrawIndexed( d.count, d.start, d.base );
                    if (counted && m_SamplesQuery)
                    {
                        std::uint64_t samples = 0;
                        m_Context->End( m_SamplesQuery.Get() );
                        while (m_Context->GetData( m_SamplesQuery.Get(), &samples, sizeof( samples ), 0 ) == S_FALSE) {}
                        std::uint32_t hash = 2166136261u; for (unsigned n = 0; n < 256; ++n) hash = (hash ^ m_EyeBlocks[std::size_t( d.eyeSlot[eyeIndex] ) * 256 + n]) * 16777619u;
                        Log( "  samples #%u eye %u: %llu, indices %u raster %p depth %p blend %p env %d eye block %08X", d.ordinal, eyeIndex, (unsigned long long)samples, d.count, (void *)d.raster, (void *)d.depth, (void *)d.blend, d.env ? 1 : 0, hash );
                    }
                }
                if (!cube && m_ShadowTrace) { for (const auto & d : queue) if (d.trace >= 0) ShadowTraceDraw( d, eyeIndex ); for (const auto & d : shadowsAgain) ShadowTraceDraw( d, eyeIndex ); }
            };
            if (!m_EyeQueue.empty() && m_DeferEyesValid)
            {
                const int mark = BusyMark();
                ID3D11ShaderResourceView * cubeViews[7]; EnvViews( cubeViews );
                ID3D11SamplerState * envSamplers[2] = {m_EnvSampler.Get(), m_EnvPointSampler.Get()};
                if (cubeViews[0]) { m_Context->PSSetShaderResources( 2, 7, cubeViews ); m_Context->PSSetSamplers( 2, 2, envSamplers ); }
                for (unsigned index = 0; index < 2; ++index)
                {
                    const auto & eye = m_DeferEyes[index];
                    ID3D11RenderTargetView * target = eye.rtv;
                    m_Context->OMSetRenderTargets( 1, &target, eye.dsv );
                    const D3D11_VIEWPORT viewport = {0, 0, float( eye.width ), float( eye.height ), 0, 1};
                    const D3D11_RECT scissor = {0, 0, LONG( eye.width ), LONG( eye.height )};
                    m_Context->RSSetViewports( 1, &viewport ); m_Context->RSSetScissorRects( 1, &scissor );
                    pass( m_EyeQueue, index, false );
                }
                ID3D11ShaderResourceView * none[7] = {};
                m_Context->PSSetShaderResources( 2, 7, none );
                BusyDone( mark, 0 );
            }
            // The cube passes: this flip's live cube (Main), then the side cube being built (mirror-type passes).
            auto cubePass = [&]( const std::vector<DeferredDraw> & queue, EnvCube & cube, bool & cleared, ID3D11GeometryShader * gs )
            {
                if (queue.empty() || !cube.rtv) return;
                const int mark = BusyMark();
                if (!cleared)
                {
                    const float clear[4] = {0, 0, 0, 0};
                    m_Context->ClearRenderTargetView( cube.rtv.Get(), clear );
                    m_Context->ClearDepthStencilView( cube.dsv.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0 );
                    cleared = true;
                }
                ID3D11RenderTargetView * target = cube.rtv.Get();
                m_Context->OMSetRenderTargets( 1, &target, cube.dsv.Get() );
                const D3D11_VIEWPORT viewport = {0, 0, float( m_EnvSize ), float( m_EnvSize ), 0, 1};
                const D3D11_RECT scissor = {0, 0, LONG( m_EnvSize ), LONG( m_EnvSize )};
                m_Context->RSSetViewports( 1, &viewport ); m_Context->RSSetScissorRects( 1, &scissor );
                ID3D11Buffer * reflect = m_ReflectOff.Get();
                m_Context->VSSetConstantBuffers( 3, 1, &reflect ); m_Context->GSSetConstantBuffers( 3, 1, &reflect ); m_Context->PSSetConstantBuffers( 3, 1, &reflect );
                m_Context->PSSetShader( m_ScenePs.Get(), nullptr, 0 );
                m_Context->GSSetShader( gs, nullptr, 0 );
                pass( queue, 0, true );
                m_Context->GSSetShader( nullptr, nullptr, 0 );
                BusyDone( mark, 1 );
            };
            cubePass( m_CubeQueue, m_EnvCubes[m_EnvCurrent], m_EnvCleared, m_CubeGs.Get() );
            // The sky of all passes into the sky cube being built (no depth: the sky layers in the game's order).
            auto & skyCube = m_SkyCubes[m_SkyCurrent];
            if (!m_SkyQueue.empty() && skyCube.rtv)
            {
                const int mark = BusyMark();
                if (!m_SkyCleared)
                {
                    const float clear[4] = {0, 0, 0, 0};
                    m_Context->ClearRenderTargetView( skyCube.rtv.Get(), clear );
                    m_SkyCleared = true;
                }
                ID3D11RenderTargetView * target = skyCube.rtv.Get();
                m_Context->OMSetRenderTargets( 1, &target, nullptr );
                const D3D11_VIEWPORT viewport = {0, 0, float( m_SkySize ), float( m_SkySize ), 0, 1};
                const D3D11_RECT scissor = {0, 0, LONG( m_SkySize ), LONG( m_SkySize )};
                m_Context->RSSetViewports( 1, &viewport ); m_Context->RSSetScissorRects( 1, &scissor );
                ID3D11Buffer * reflect = m_ReflectOff.Get();
                m_Context->VSSetConstantBuffers( 3, 1, &reflect ); m_Context->GSSetConstantBuffers( 3, 1, &reflect ); m_Context->PSSetConstantBuffers( 3, 1, &reflect );
                m_Context->PSSetShader( m_ScenePs.Get(), nullptr, 0 );
                m_Context->GSSetShader( m_CubeGs.Get(), nullptr, 0 );
                pass( m_SkyQueue, 0, true );
                m_Context->GSSetShader( nullptr, nullptr, 0 );
                BusyDone( mark, 1 );
            }
            cubePass( m_SideQueue, m_SideCubes[m_SideCurrent], m_SideCleared, m_CubeGs.Get() );
            // The face passes once more, without the opponents (BeginFace cleared its face): GPU only.
            if (m_FacesOn && m_CubeFreeGs) { bool cleared = true; cubePass( m_SideQueue, m_SideFreeCubes[m_SideCurrent], cleared, m_CubeFreeGs.Get() ); }
        }
        m_TestEyeOrdinal = 0; m_EyeQueue.clear(); m_CubeQueue.clear(); m_SideQueue.clear(); m_SkyQueue.clear(); m_DrawBlocks.clear(); m_EyeBlocks.clear();
        // Back to the desktop state; the next batch's ApplyPipeline sets the rest.
        ID3D11Buffer * reflect = m_ReflectOff.Get();
        if (reflect) { m_Context->VSSetConstantBuffers( 3, 1, &reflect ); m_Context->PSSetConstantBuffers( 3, 1, &reflect ); }
        ID3D11Buffer * drawBuffer = m_DrawConstants.Get(), * desktopBuffer = m_EyeConstants.Get();
        m_Context->VSSetConstantBuffers( 0, 1, &drawBuffer ); m_Context->PSSetConstantBuffers( 0, 1, &drawBuffer );
        m_Context->VSSetConstantBuffers( 1, 1, &desktopBuffer );
        m_Context->PSSetShader( m_ScenePs.Get(), nullptr, 0 );
        if (m_BlendApplied) { const float factor[4] = {}; m_Context->OMSetBlendState( m_BlendApplied, factor, 0xFFFFFFFF ); }
        if (m_DepthApplied) m_Context->OMSetDepthStencilState( m_DepthApplied, m_StencilRefApplied );
        if (m_RasterApplied) m_Context->RSSetState( m_RasterApplied );
        ID3D11ShaderResourceView * views[2] = {m_Bound[0] ? m_Bound[0]->m_View.Get() : nullptr, m_Bound[1] ? m_Bound[1]->m_View.Get() : nullptr};
        m_Context->PSSetShaderResources( 0, 2, views );
        ID3D11RenderTargetView * frame = m_FrameView.Get();
        m_Context->OMSetRenderTargets( 1, &frame, m_DepthView.Get() );
        const D3D11_VIEWPORT viewport = {0, 0, static_cast<float>(m_RenderWidth), static_cast<float>(m_RenderHeight), 0, 1};
        m_Context->RSSetViewports( 1, &viewport );
        const D3D11_RECT scissor = ScaledClip();
        m_Context->RSSetScissorRects( 1, &scissor );
    }

    std::uint32_t Driver::NativeSetMirrorRect( const float * rect, std::uint32_t valid )
    {
        m_LiveNative.setMirror( rect, valid != 0, float( m_Width ), float( m_Height ) );
        return nfs5_live::Ok;
    }

    std::uint32_t Driver::NativeCameraCommit()
    {
        return m_LiveNative.cameraCommit();
    }

    std::uint32_t Driver::NativeController( float * out, std::uint32_t count, char * profile, std::uint32_t profileBytes )
    {
        float values[nfs5_live::Consumer::ControllerValues];
        const bool valid = m_LiveNative.controller( values, profile, profileBytes );
        if (out) std::memcpy( out, values, sizeof( float ) * std::min<std::uint32_t>( count, nfs5_live::Consumer::ControllerValues ) );
        return valid ? nfs5_live::Ok : nfs5_live::NotReady;
    }

    std::uint32_t Driver::NativeXrBegin()
    {
        LARGE_INTEGER t0, t1; ::QueryPerformanceCounter( &t0 );
        const std::uint32_t r = m_LiveNative.xrBegin( m_Device.Get(), m_Context.Get() );
        ::QueryPerformanceCounter( &t1 ); m_TraceXrTicks += t1.QuadPart - t0.QuadPart;
        return r;
    }

    void Driver::TraceFrame()
    {
        if (!m_TraceChecked)
        {
            m_TraceChecked = true;
            char b[16] = {};
            if (!::GetEnvironmentVariableA( "NFS5_FRAME_TRACE", b, sizeof( b ) ) || !(m_TraceLeft = unsigned( std::atoi( b ) ))) return;
            std::string path = m_LogPath; const std::size_t slash = path.find_last_of( "\\/" );
            path = (slash == std::string::npos ? std::string() : path.substr( 0, slash + 1 )) + "frame_trace.csv";
            m_TraceFile = std::fopen( path.c_str(), "w" );
            if (m_TraceFile) std::fprintf( m_TraceFile, "flip,frameMs,busyMs,idleMs,xrWaitMs,blockedMs,gameMs,gameBusyMs,lagMs,batches,sideMirror,envSide,mirror,texUploads,texKB,texMs,gameSyncMs,toMainMs,mainMs,afterMainMs,replayMs,replays,flushMs,wraps,flipMs\n" );
        }
        if (!m_TraceFile || !m_TraceLeft) return;
        LARGE_INTEGER now, f; ::QueryPerformanceCounter( &now ); ::QueryPerformanceFrequency( &f );
        ULONG64 cycles = 0; ::QueryThreadCycleTime( ::GetCurrentThread(), &cycles );
        const std::uint64_t tsc = __builtin_ia32_rdtsc();
        const std::int64_t idle = RenderThread::Get().IdleTicks();
        if (!m_TraceQpc0) { m_TraceQpc0 = now.QuadPart; m_TraceTsc0 = tsc; }
        const double ms = 1000.0 / double( f.QuadPart ), elapsed = double( now.QuadPart - m_TraceQpc0 ) * ms;
        const double tscPerMs = elapsed > 100 ? double( tsc - m_TraceTsc0 ) / elapsed : 0;
        if (m_TraceLast && tscPerMs > 0)
        {
            const double frame = double( now.QuadPart - m_TraceLast ) * ms, busy = double( cycles - m_TraceCycles0 ) / tscPerMs;
            const double idleMs = double( idle - m_TraceIdle0 ) * ms, xr = double( m_TraceXrTicks ) * ms;
            const FrontFrame & g = m_FrontFrame;
            const double game = g.flipPosted && g.xrBeginDone ? double( g.flipPosted - g.xrBeginDone ) * ms : 0;
            const double gameBusy = m_TraceFront.gameCycles && g.gameCycles > m_TraceFront.gameCycles ? double( g.gameCycles - m_TraceFront.gameCycles ) / tscPerMs : 0;
            const double lag = g.flipPosted ? double( now.QuadPart - g.flipPosted ) * ms : 0;
            const double sync = double( g.syncTicks - m_TraceFront.syncTicks ) * ms;
            const double toMain = g.mainBegin > g.xrBeginDone ? double( g.mainBegin - g.xrBeginDone ) * ms : 0, mainMs = g.mainEnd > g.mainBegin ? double( g.mainEnd - g.mainBegin ) * ms : 0;
            const double afterMain = g.flipPosted > g.mainEnd && g.mainEnd ? double( g.flipPosted - g.mainEnd ) * ms : 0;
            std::fprintf( m_TraceFile, "%llu,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%llu,%llu,%llu,%llu,%u,%llu,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%u,%.3f,%u,%.3f\n", (unsigned long long)m_FlipCount, frame, busy, idleMs, xr,
                frame - busy - idleMs - xr, game, gameBusy, lag, (unsigned long long)(m_TraceBatches - m_TraceBatches0), (unsigned long long)(m_SideMirrorBatches - m_TraceSide0),
                (unsigned long long)(m_EnvSideBatches - m_TraceEnvSide0), (unsigned long long)(m_MirrorBatches - m_TraceMirror0), m_HitchTexUploads, (unsigned long long)(m_HitchTexBytes / 1024), m_HitchTexMs, sync, toMain, mainMs, afterMain,
                double( m_TraceReplayTicks ) * ms, m_TraceReplays, double( m_TraceFlushTicks ) * ms, m_TraceWraps, double( m_TraceFlipTicks ) * ms );
            if (!--m_TraceLeft) { std::fclose( m_TraceFile ); m_TraceFile = nullptr; Log( "frame trace written" ); }
        }
        m_TraceLast = now.QuadPart; m_TraceCycles0 = cycles; m_TraceIdle0 = idle; m_TraceXrTicks = 0; m_TraceFront = m_FrontFrame;
        m_TraceReplayTicks = m_TraceFlushTicks = m_TraceFlipTicks = 0; m_TraceWraps = m_TraceReplays = 0;
        m_TraceBatches0 = m_TraceBatches; m_TraceSide0 = m_SideMirrorBatches; m_TraceEnvSide0 = m_EnvSideBatches; m_TraceMirror0 = m_MirrorBatches;
    }

    std::uint32_t Driver::NativeSetSunRect( int x, int y, bool valid )
    {
        // The block the game reads (x, y, 4x4), a pixel more on each side: its rounding of the sun's position is the FPU's.
        m_SunBlock[0] = x - 1; m_SunBlock[1] = y - 1; m_SunBlock[2] = x + 5; m_SunBlock[3] = y + 5;
        m_SunBlockValid = valid && m_ConfigTlEyes;
        return nfs5_live::Ok;
    }


    void Driver::DrawSunBlock( UINT indices )
    {
        // The lens flare (nfs5.exe 0x460290 / 0x460460) takes a 4x4 reference of its frame at the sun once, right after the sun
        // sprite, and reads the block again after the world: the pixels still equal to the reference are the sun not hidden,
        // and the flare's strength. Batches drawn into the eyes skip that frame (VrDesktopWorld auto), so the block held
        // whatever was last there and the flare showed through rock or never; drawn here, clipped to the block, it holds what
        // the flat game draws there. The game's TL vertices are in that frame's pixels already.
        m_SunBlockUsed = true;
        LARGE_INTEGER t0; ::QueryPerformanceCounter( &t0 );
        struct Clock { LARGE_INTEGER t0; std::int64_t & sum; ~Clock() { LARGE_INTEGER t1; ::QueryPerformanceCounter( &t1 ); sum += t1.QuadPart - t0.QuadPart; } } clock{ t0, m_SunBlockTicks };
        // Only a batch with a triangle near the block (its bounds over it): a whole batch's bounds span the screen for most.
        const float bx0 = float( m_SunBlock[0] ), by0 = float( m_SunBlock[1] ), bx1 = float( m_SunBlock[2] ), by1 = float( m_SunBlock[3] );
        const std::size_t vertices = m_BatchVertices.size();
        bool over = false;
        for (UINT t = 0; t + 2 < indices && !over; t += 3)
        {
            const std::uint16_t * ix = &m_BatchIndices[t];
            if (ix[0] >= vertices || ix[1] >= vertices || ix[2] >= vertices) continue;
            const auto & a = m_BatchVertices[ix[0]], & b = m_BatchVertices[ix[1]], & c = m_BatchVertices[ix[2]];
            over = std::max( { a.m_X, b.m_X, c.m_X } ) >= bx0 && std::min( { a.m_X, b.m_X, c.m_X } ) <= bx1 &&
                std::max( { a.m_Y, b.m_Y, c.m_Y } ) >= by0 && std::min( { a.m_Y, b.m_Y, c.m_Y } ) <= by1;
        }
        if (!over) return;
        const D3D11_RECT clip = ScaledClip();
        D3D11_RECT r;
        r.left = std::max( clip.left, LONG( std::lround( float( m_SunBlock[0] ) * m_ScaleX ) ) );
        r.top = std::max( clip.top, LONG( std::lround( float( m_SunBlock[1] ) * m_ScaleY ) ) );
        r.right = std::min( clip.right, LONG( std::lround( float( m_SunBlock[2] ) * m_ScaleX ) ) );
        r.bottom = std::min( clip.bottom, LONG( std::lround( float( m_SunBlock[3] ) * m_ScaleY ) ) );
        if (r.left >= r.right || r.top >= r.bottom) return;
        if (!ApplyPipeline()) return; // the eye draws changed state: this batch's own, for the frame, again
        m_Context->RSSetScissorRects( 1, &r );
        m_Context->DrawIndexed( indices, m_BatchStartIndex, INT( m_BatchBaseVertex ) );
        m_Context->RSSetScissorRects( 1, &clip );
        ++m_SunBlockDraws;
    }


    std::uint32_t Driver::NativeSetHudRacing( std::uint32_t racing )
    {
        m_LiveNative.setHudRacing( (racing & 1) != 0 ); // bit 1: the driver sits on the right
        m_LiveNative.setHudRightSeat( (racing & 2) != 0 );
        return nfs5_live::Ok;
    }

    std::uint32_t Driver::NativeSetPreviewHead( const float * head )
    {
        m_LiveNative.setPreviewHead( head );
        return nfs5_live::Ok;
    }

    std::uint32_t Driver::NativeCameraUsed( std::uint32_t serial )
    {
        return m_LiveNative.cameraUsed( serial ) ? nfs5_live::Ok : nfs5_live::NotReady;
    }

    std::uint32_t Driver::NativeSetTlCamera( const float * pinhole, std::uint32_t valid )
    {
        m_FramePinholeValid = false;
        m_FrameDepthValid = false;
        if (!(valid & 1) || !pinhole) return nfs5_live::Ok;
        if ((valid & 2) && std::isfinite( pinhole[4] ) && std::isfinite( pinhole[5] ) && std::abs( pinhole[5] ) > 1e-12f)
        { m_FrameDepth[0] = pinhole[4]; m_FrameDepth[1] = pinhole[5]; m_FrameDepthValid = true; }
        for (unsigned i = 0; i < 4; ++i)
            if (!std::isfinite( pinhole[i] ) || std::abs( pinhole[i] ) > 1e8f || (i < 2 && pinhole[i] < 1e-4f)) return nfs5_live::Invalid;
        std::memcpy( m_FramePinhole, pinhole, sizeof( m_FramePinhole ) );
        m_FramePinholeValid = true;
        return nfs5_live::Ok;
    }

    // Screen-space copy of a non-eye batch into the HUD layer: the whole logical screen is fitted
    // uniformly and centred (as the HUD capture did), with the batch's own clip and depth.
    void Driver::DrawTlHud( UINT index_count )
    {
        ProfScope prof( m_Prof[5], m_ConfigProfile );
        nfs5_live::Consumer::TlEye hud;
        m_LiveNative.setScreenSize( float( std::max( m_Width, 1 ) ), float( std::max( m_Height, 1 ) ) );
        if (!m_LiveNative.tlHud( hud )) return;
        MeasureHudPanels();
        ReadHudLayout();
        if (m_ConfigDashGauges) TrackDashHud();
        const double width = std::max( m_Width, 1 ), height = std::max( m_Height, 1 );
        const double fit = std::min( double( hud.width ) / width, double( hud.height ) / height );
        const double ox = (double( hud.width ) - width * fit) / 2, oy = (double( hud.height ) - height * fit) / 2;
        ID3D11RenderTargetView * target = hud.rtv;
        m_Context->OMSetRenderTargets( 1, &target, hud.dsv );
        const D3D11_VIEWPORT viewport = {float( ox ), float( oy ), float( width * fit ), float( height * fit ), 0, 1};
        const D3D11_RECT scissor = {LONG( std::floor( ox + m_Clip.left * fit ) ), LONG( std::floor( oy + m_Clip.top * fit ) ),
                                    LONG( std::ceil( ox + m_Clip.right * fit ) ), LONG( std::ceil( oy + m_Clip.bottom * fit ) )};
        m_Context->RSSetViewports( 1, &viewport );
        m_Context->RSSetScissorRects( 1, &scissor );
        m_Context->DrawIndexed( index_count, m_BatchStartIndex, INT( m_BatchBaseVertex ) );
        ++m_TlHudBatches;
        ID3D11RenderTargetView * desktop = m_FrameView.Get();
        m_Context->OMSetRenderTargets( 1, &desktop, m_DepthView.Get() );
        const D3D11_VIEWPORT desktopViewport = {0, 0, static_cast<float>(m_RenderWidth), static_cast<float>(m_RenderHeight), 0, 1};
        m_Context->RSSetViewports( 1, &desktopViewport );
        const D3D11_RECT desktopScissor = ScaledClip();
        m_Context->RSSetScissorRects( 1, &desktopScissor );
    }

    void Driver::LastFlipStages(double (&ms)[FlipStages])const{LARGE_INTEGER f;::QueryPerformanceFrequency(&f);for(unsigned i=0;i<FlipStages;++i)ms[i]=double(m_FlipStageTicks[i])*1000.0/double(f.QuadPart);}


    int Driver::SetTexture(
        std::uintptr_t handle
    )
    {
        if (handle < 16)
        {
            Flush();

            if (handle == 0)
            {
                m_Bound.fill( nullptr );
            }
            else if (handle == 1)
            {
                m_Bound[0] = nullptr;
            }
            else if (handle == 2)
            {
                m_Bound[1] = nullptr;
            }

            StoreState( 1, static_cast<std::uint32_t>(handle) );
            return 1;
        }

        if (!ValidHandle( handle ))
            return 0;

        auto * texture = reinterpret_cast<Texture *>(handle);

        if (m_Bound[static_cast<std::size_t>(texture->m_Stage)] != texture)
        {
            Flush();
            m_Bound[static_cast<std::size_t>(texture->m_Stage)] = texture;
        }

        StoreState( 1, static_cast<std::uint32_t>(handle) );
        return 1;
    }

    // States.

    void Driver::StoreState(
        std::uint32_t id,
        std::uint32_t value
    )
    {
        const std::uint32_t stage = (id >> 16) & 7;
        m_StateStore[id & 0xFFFF][stage] = value;
    }


    std::intptr_t Driver::GetState(
        std::uint32_t id
    )
    {
        const auto it = m_StateStore.find( id & 0xFFFF );

        if (it == m_StateStore.end())
            return 0;

        return static_cast<std::intptr_t>(it->second[(id >> 16) & 7]);
    }


    void Driver::SetTextureStageMode(
        int stage,
        std::uint32_t mode
    )
    {
        auto & s = m_D3D.m_Stage[static_cast<std::size_t>(stage)];
        const std::uint32_t current_or_diffuse = stage == 0 ? ta::DIFFUSE : ta::CURRENT;

        auto standard = [&] ( std::uint32_t color_op, std::uint32_t alpha_op )
        {
            s[tss::COLORARG1] = ta::TEXTURE;
            s[tss::COLORARG2] = ta::CURRENT;
            s[tss::COLOROP] = color_op;
            s[tss::ALPHAOP] = alpha_op;
            s[tss::ALPHAARG1] = ta::TEXTURE;
            s[tss::ALPHAARG2] = current_or_diffuse;
        };

        switch (mode)
        {
            case 0:
            case 8:
                if (stage == 0)
                {
                    s[tss::COLOROP] = top::MODULATE;
                    s[tss::COLORARG1] = ta::TEXTURE;
                    s[tss::COLORARG2] = ta::DIFFUSE;
                    s[tss::ALPHAOP] = top::MODULATE;
                    s[tss::ALPHAARG1] = ta::TEXTURE;
                    s[tss::ALPHAARG2] = ta::DIFFUSE;
                }
                else if (mode == 0)
                {
                    s[tss::COLOROP] = top::DISABLE;
                    s[tss::ALPHAOP] = top::DISABLE;
                }
                else
                {
                    s[tss::COLORARG1] = ta::TEXTURE;
                    s[tss::COLORARG2] = ta::CURRENT;
                    s[tss::ALPHAARG1] = ta::TEXTURE;
                    s[tss::ALPHAARG2] = ta::CURRENT;
                    s[tss::COLOROP] = top::BLENDTEXTUREALPHA;
                    s[tss::ALPHAOP] = top::DISABLE;
                }
                break;

            case 1:
                standard( top::ADD, top::ADD );
                break;

            case 2:
                standard( top::DISABLE, top::DISABLE );
                break;

            case 3:
                standard( top::MODULATE, top::MODULATE );
                break;

            case 4:
                standard( top::SUBTRACT, top::SELECTARG1 );
                break;

            case 5:
                standard( top::SELECTARG2, top::ADDSIGNED );
                s[tss::ALPHAARG1] = ta::TEXTURE | ta::COMPLEMENT;
                s[tss::ALPHAARG2] = ta::CURRENT;
                break;

            case 6:
                standard( top::MODULATE2X, top::MODULATE2X );
                break;

            case 7:
                standard( top::MODULATE4X, top::MODULATE4X );
                break;

            case 0x61:
                standard( top::ADDSIGNED, top::ADDSIGNED );
                break;

            case 0x62:
                standard( top::ADD, top::BLENDFACTORALPHA );
                s[tss::ALPHAARG2] = ta::TFACTOR;
                break;

            case 0x63:
                standard( top::BLENDFACTORALPHA, top::SELECTARG1 );
                break;

            default:
                break;
        }
    }

    std::intptr_t Driver::SetState(
        std::uint32_t id,
        std::uintptr_t value
    )
    {
        const std::uint32_t state = id & 0xFFFF;
        const int stage = std::min<int>( static_cast<int>((id >> 16) & 7), MAX_STAGES - 1 );
        const std::uint32_t v = static_cast<std::uint32_t>(value);

        auto & render = m_D3D.m_Render;
        auto & tex_stage = m_D3D.m_Stage[static_cast<std::size_t>(stage)];

        std::intptr_t result = 1;

        // State changes end the current batch, as dx7z does before every render state call.
        Flush();

        switch (state)
        {
            case 1:
                return SetTexture( value );

            case 2:
                if (v == 0)
                {
                    render[rs::CULLMODE] = 1;
                }
                else if (v == 2)
                {
                    render[rs::CULLMODE] = 2;
                }
                else if (v == 1)
                {
                    render[rs::CULLMODE] = 3;
                }
                else
                {
                    return 0;
                }
                break;

            case 3:
                m_BackgroundColor = v;
                break;

            case 4:
                if (v == 0)
                {
                    render[rs::ZWRITEENABLE] = 0;
                    render[rs::ZENABLE] = 0;
                    render[rs::ZFUNC] = 8;
                }
                else if (v == 1 || v == 2)
                {
                    render[rs::ZENABLE] = 1;
                    render[rs::ZWRITEENABLE] = 1;

                    const std::intptr_t stored = GetState( 0x28 );
                    render[rs::ZFUNC] = static_cast<std::uint32_t>(stored) + 1;
                }
                else
                {
                    return 0;
                }
                break;

            case 5:
                render[rs::DITHERENABLE] = v != 0;
                break;

            case 6:
                if (v == 0)
                {
                    render[rs::SHADEMODE] = 1;
                    render[rs::SPECULARENABLE] = 0;
                    m_WhiteDiffuse = true;
                }
                else if (v == 1 || v == 2)
                {
                    render[rs::SHADEMODE] = 2;
                    render[rs::SPECULARENABLE] = v == 2;
                    m_WhiteDiffuse = false;
                }
                else
                {
                    return 0;
                }
                break;

            case 7:
                if (v == 0)
                {
                    tex_stage[tss::MAGFILTER] = 1;
                    tex_stage[tss::MINFILTER] = 1;
                }
                else if (v == 1)
                {
                    tex_stage[tss::MAGFILTER] = 2;
                    tex_stage[tss::MINFILTER] = 2;
                }
                else if (v == 2)
                {
                    tex_stage[tss::MAGFILTER] = 5;
                    tex_stage[tss::MINFILTER] = 3;
                }
                else
                {
                    return 0;
                }
                break;

            case 8:
                tex_stage[tss::MIPMAPLODBIAS] = v;
                break;

            case 9:
                render[rs::ANTIALIAS] = v >= 2 ? 2 : 0;
                break;

            case 0x0A:
                if (v == 0)
                {
                    render[rs::ALPHABLENDENABLE] = 0;
                }
                else if (v == 2)
                {
                    render[rs::ALPHABLENDENABLE] = 1;
                }
                else
                {
                    return 0;
                }
                break;

            case 0x0B:
                if (v == 0)
                {
                    tex_stage[tss::MIPFILTER] = 1;
                }
                else if (v == 1)
                {
                    tex_stage[tss::MIPFILTER] = 2;
                }
                else if (v == 3)
                {
                    tex_stage[tss::MIPFILTER] = 3;
                }
                else
                {
                    return 0;
                }
                break;

            case 0x0C:
            case 0x10:
            case 0x11:
            case 0x31:
            case 0x32:
            case 0x33:
                return 0;

            case 0x0D:
            {
                const std::uint32_t address = v == 0 ? 3u : (v == 1 ? 1u : (v == 2 ? 2u : 0u));

                if (address == 0)
                {
                    return 0;
                }

                tex_stage[tss::ADDRESSU] = address;
                tex_stage[tss::ADDRESSV] = address;
                break;
            }

            case 0x0E:
                if (v == 0 || (v & 0xFFFFF000u) != 0)
                {
                    render[rs::FOGDENSITY] = v;
                }
                else
                {
                    render[rs::FOGDENSITY] = AsBits( 1.0f / static_cast<float>(v) );
                }
                break;

            case 0x0F:
                render[rs::FOGCOLOR] = v & 0xFFFFFF;
                break;

            case 0x12:
                m_Windowed = v != 0;
                break;

            case 0x13:
                if (value == 0)
                {
                    m_Callbacks.fill( 0 );
                }
                else
                {
                    std::memcpy( m_Callbacks.data(), reinterpret_cast<const void *>(value), sizeof( m_Callbacks ) );
                }
                break;

            case 0x14:
            case 0x69:
                if (value != 0)
                {
                    // Linear interpolation of the game table over z, stored inverted as in dx7z
                    const auto * table = reinterpret_cast<const std::uint8_t *>(value);

                    for (int i = 0; i < 256; ++i)
                    {
                        m_FogTable[static_cast<std::size_t>( i )] = static_cast<std::uint8_t>( 255 - table[i] );
                    }

                    render[rs::FOGTABLEMODE] = 0;
                    m_FogTableActive = true;
                }
                break;

            case 0x15:
                if (v == 4 || v == 8 || v == 2)
                {
                    m_FogTableActive = false;
                    render[rs::FOGTABLEMODE] = v == 4 ? 1u : (v == 8 ? 2u : 3u);
                    render[rs::FOGVERTEXMODE] = 0;

                    if (v == 2)
                    {
                        render[rs::FOGSTART] = AsBits( 0.0f );
                        render[rs::FOGEND] = AsBits( 1.0f );
                    }
                }
                else if (v == 0)
                {
                    render[rs::FOGENABLE] = 0;
                }
                else if (v == 1)
                {
                    render[rs::FOGENABLE] = 1;
                }
                else
                {
                    return 0;
                }
                break;

            case 0x16:
            case 0x17:
                break;

            case 0x18:
            case 0x66:
                m_DepthBias = static_cast<float>(static_cast<std::int32_t>(v)) * DEPTH_BIAS_UNIT;
                break;

            case 0x19:
                m_Window = reinterpret_cast<HWND>(value);
                break;

            case 0x23:
                result = 1;
                break;

            case 0x24:
                if (v == 0)
                {
                    render[rs::ALPHATESTENABLE] = 0;
                    render[rs::ALPHAFUNC] = 8;
                }
                else
                {
                    const std::intptr_t func = GetState( 0x40 );
                    render[rs::ALPHATESTENABLE] = 1;
                    render[rs::ALPHAFUNC] = m_StateStore.count( 0x40 ) != 0 ? static_cast<std::uint32_t>(func) + 1 : 5u;
                    render[rs::ALPHAREF] = v;
                }
                break;

            case 0x25:
            case 0x26:
            case 0x3F:
            case 0x193:
                // No callback timer, no DirectDraw object, no guard band, no D3D7 caps.
                return 0;

            case 0x28:
                if (v > 7)
                {
                    return 1;
                }
                render[rs::ZFUNC] = v + 1;
                break;

            case 0x29:
                SetTextureStageMode( stage, v );
                break;

            case 0x2A:
                m_TwoUvSets = v != 0;
                break;

            case 0x2E:
            case 0x65:
            {
                float brightness = AsFloat( v );

                if (!(brightness > 0.0f))
                    brightness = 0.0f;

                m_Brightness = std::min( brightness, 4.0f );
                break;
            }

            case 0x2F:
                render[rs::STENCILENABLE] = v != 0;
                break;

            case 0x30:
                if (v > 7)
                    return 1;

                render[rs::STENCILFUNC] = v + 1;
                break;

            case 0x34:
            case 0x35:
            case 0x36:
                if (v > 8 || v == 6)
                    return 1;

                render[state == 0x34 ? rs::STENCILFAIL : (state == 0x35 ? rs::STENCILZFAIL : rs::STENCILPASS)] = v + 1;
                break;

            case 0x38:
            case 0x68:
                if (v == 0)
                {
                    render[rs::SRCBLEND] = 5;
                    render[rs::DESTBLEND] = 6;
                }
                else if (v == 1)
                {
                    render[rs::SRCBLEND] = 5;
                    render[rs::DESTBLEND] = 2;
                }
                else if (v == 2)
                {
                    render[rs::SRCBLEND] = 1;
                    render[rs::DESTBLEND] = 6;
                }
                else if (v == 3)
                {
                    render[rs::SRCBLEND] = 9;
                    render[rs::DESTBLEND] = 1;
                }
                else
                {
                    return 0;
                }
                break;

            case 0x39:
            case 0x6A:
                render[rs::ZWRITEENABLE] = v != 0;
                break;

            case 0x3B:
                m_SelectedWindow = static_cast<int>(v);
                break;

            case 0x3C:
            case 0x67:
                m_WaitVblank = v != 0;
                break;

            case 0x40:
                if (v > 7)
                {
                    return 1;
                }
                render[rs::ALPHAFUNC] = v + 1;
                break;

            case 0x41:
            case 0x42:
            {
                const std::uint32_t address = v == 0 ? 3u : (v == 1 ? 1u : (v == 2 ? 2u : 0u));

                if (address == 0)
                {
                    return 0;
                }
                tex_stage[state == 0x41 ? tss::ADDRESSU : tss::ADDRESSV] = address;
                break;
            }

            case 0x43:
                m_ClearDepthValue = std::clamp( AsFloat( v ), 0.0f, 1.0f );
                break;

            case 0x194:
            case 0x195:
            {
                static constexpr std::uint32_t BLENDS[10] = { 2, 1, 5, 6, 7, 8, 3, 9, 4, 10 };

                if (v < 10)
                {
                    render[state == 0x194 ? rs::SRCBLEND : rs::DESTBLEND] = BLENDS[v];
                }
                break;
            }

            case 0x19A:
                render[rs::TEXTUREFACTOR] = v;
                break;

            case 0x1B3:
                DrawRaw( reinterpret_cast<const std::uint32_t *>(value) );
                return 1;

            case 0x1C3:
                // Modulated texture alpha is supported.
                return 1;

            default:
                // Values only stored for 'getstate', like in dx7z [6000A430].
                break;
        }

        StoreState( id, v );
        return result;
    }

    // Drawing.

    void Driver::CapturedIndex(std::uint16_t index)
    {
        const auto ordinal=static_cast<std::uint32_t>(m_BatchIndices.size());
        m_BatchIndices.push_back(index);
        if(m_NativeCapture.collecting()) m_NativeCapture.index(ordinal,m_DepthBias,m_WhiteDiffuse,m_FogTableActive,m_FogTable);
        CaptureHudIndex(index);
    }

    // Shared copier for buffered PushVertex and already-normalized raw TL.
    // No original index order, treatment, batching or Flush timing changes.
    void Driver::CaptureHudIndex(std::uint16_t index)
    {
        if(m_LiveNative.hudActive() && m_BatchPrimitive==Primitive::TRIANGLES && index<m_BatchVertices.size()){
            m_HudTriangle[m_HudCorner++]=m_BatchVertices[index];
            if(m_HudCorner==3){m_HudCorner=0;nfw_backend::Snapshot snapshot;
                if(ObserveCPU(snapshot)){ID3D11Texture2D*t[2]{};for(unsigned i=0;i<2;++i)if(m_Bound[i])t[i]=m_Bound[i]->m_Texture.Get();
                    try{m_LiveNative.captureHud(m_HudTriangle,snapshot,m_Device.Get(),m_Context.Get(),t);}catch(...){}}
            }
        }else m_HudCorner=0;
    }

    void Driver::BeginDiagnosticBatch()
    {
        const float clip[4] = {float(m_Clip.left), float(m_Clip.top), float(m_Clip.right), float(m_Clip.bottom)};
        m_PassCapture.beginDraw(m_FlipCount, m_SelectedWindow, clip);
    }

    void Driver::BeginBatch(
        Primitive primitive,
        std::size_t vertices,
        std::size_t indices
    )
    {
        if (m_Locked)
        {
            UnlockWindow( nullptr );
        }

        GameCamera camera;
        if (m_ConfigTlEyes)
            ReadGameCamera( camera );

        if (m_BatchPrimitive != primitive || m_BatchVertices.size() + vertices > BATCH_VERTICES ||
            m_BatchIndices.size() + indices > BATCH_INDICES ||
            (m_ConfigTlEyes && !m_BatchVertices.empty() && (camera.valid != m_BatchCamera.valid || camera.eagl != m_BatchCamera.eagl ||
             std::memcmp( camera.projection, m_BatchCamera.projection, sizeof( camera.projection ) ) ||
             std::memcmp( camera.viewport, m_BatchCamera.viewport, sizeof( camera.viewport ) ))))
        {
            Flush();
        }

        if (m_BatchVertices.empty())
        {
            BeginDiagnosticBatch();
            m_BatchCamera = camera;
        }
        m_BatchPrimitive = primitive;
    }


    void Driver::PushVertex(
        const std::uint8_t * source
    )
    {
        TlVertex vertex = {};
        std::memcpy( &vertex, source, VertexStride() );
        vertex.m_Z += m_DepthBias;

        if (m_WhiteDiffuse)
        {
            vertex.m_Diffuse = 0xFFFFFFFF;
        }
        if (m_FogTableActive)
        {
            const int index = std::clamp( static_cast<int>(std::lround( vertex.m_Z * 255.0f )), 0, 255 );
            vertex.m_Specular = static_cast<std::uint32_t>(m_FogTable[static_cast<std::size_t>(index)]) << 24;
        }

        m_BatchVertices.push_back( vertex );
    }


    void Driver::DrawTriangles(
        const std::uint8_t * vertices,
        const int * indices,
        int count,
        int stride_indices
    )
    {
        if (vertices == nullptr || count <= 0)
            return;

        const std::uint32_t stride = VertexStride();

        for (int i = 0; i < count; ++i)
        {
            BeginBatch( Primitive::TRIANGLES, 3, 3 );
            const auto base = static_cast<std::uint16_t>( m_BatchVertices.size() );

            for (int corner = 0; corner < 3; ++corner)
            {
                const int index = indices != nullptr ? indices[i * stride_indices + corner] : i * 3 + corner;
                PushVertex( vertices + static_cast<std::size_t>( index ) * stride );
                CapturedIndex( static_cast<std::uint16_t>( base + corner ) );
            }
        }
    }


    void Driver::DrawPolygon(
        const std::uint8_t * const * corners,
        int count
    )
    {
        if (corners == nullptr || (count != 3 && count != 4))
            return;

        for (int corner = 0; corner < count; ++corner)
        {
            if (corners[corner] == nullptr)
            {
                return;
            }
        }

        BeginBatch( Primitive::TRIANGLES, static_cast<std::size_t>( count ), count == 4 ? 6 : 3 );
        const auto base = static_cast<std::uint16_t>( m_BatchVertices.size() );

        for (int corner = 0; corner < count; ++corner)
        {
            PushVertex( corners[corner] );
        }

        static constexpr std::uint16_t QUAD[6] = { 0, 1, 2, 0, 2, 3 };
        for (int i = 0; i < (count == 4 ? 6 : 3); ++i)
        {
            CapturedIndex( static_cast<std::uint16_t>( base + QUAD[i] ) );
        }
    }


    void Driver::DrawQuads(
        const std::uint8_t * vertices,
        const int * indices,
        int count
    )
    {
        if (vertices == nullptr || count <= 0)
            return;

        const std::uint32_t stride = VertexStride();

        for (int i = 0; i < count; ++i)
        {
            BeginBatch( Primitive::TRIANGLES, 4, 6 );
            const auto base = static_cast<std::uint16_t>( m_BatchVertices.size() );

            for (int corner = 0; corner < 4; ++corner)
            {
                const int index = indices != nullptr ? indices[i * 4 + corner] : i * 4 + corner;
                PushVertex( vertices + static_cast<std::size_t>( index ) * stride );
            }
            for (const int corner : { 0, 1, 2, 0, 2, 3 })
            {
                CapturedIndex( static_cast<std::uint16_t>( base + corner ) );
            }
        }
    }


    void Driver::DrawStrip(
        const std::uint8_t * vertices,
        const int * indices,
        int triangles,
        bool fan
    )
    {
        if (vertices == nullptr || triangles <= 0)
        {
            return;
        }
        const std::uint32_t stride = VertexStride();
        const int count = triangles + 2;

        if (static_cast<std::size_t>(count) > BATCH_VERTICES)
            return;

        // Strips and fans bypass the per vertex processing in dx7z.
        const float bias = m_DepthBias;
        const bool white = m_WhiteDiffuse;
        const bool table = m_FogTableActive;

        m_DepthBias = 0.0f;
        m_WhiteDiffuse = false;
        m_FogTableActive = false;

        BeginBatch( Primitive::TRIANGLES, static_cast<std::size_t>(count), static_cast<std::size_t>(triangles) * 3 );
        const auto base = static_cast<std::uint16_t>(m_BatchVertices.size());

        for (int i = 0; i < count; ++i)
        {
            const int index = indices != nullptr ? indices[i] : i;
            PushVertex( vertices + static_cast<std::size_t>( index ) * stride );
        }

        for (int i = 0; i < triangles; ++i)
        {
            std::uint16_t a;
            std::uint16_t b;
            std::uint16_t c;

            if (fan)
            {
                a = 0;
                b = static_cast<std::uint16_t>( i + 1 );
                c = static_cast<std::uint16_t>( i + 2 );
            }
            else if ((i & 1) == 0)
            {
                a = static_cast<std::uint16_t>(i);
                b = static_cast<std::uint16_t>(i + 1);
                c = static_cast<std::uint16_t>(i + 2);
            }
            else
            {
                a = static_cast<std::uint16_t>(i + 1);
                b = static_cast<std::uint16_t>(i);
                c = static_cast<std::uint16_t>(i + 2);
            }

            CapturedIndex( static_cast<std::uint16_t>(base + a) );
            CapturedIndex( static_cast<std::uint16_t>(base + b) );
            CapturedIndex( static_cast<std::uint16_t>(base + c) );
        }

        m_DepthBias = bias;
        m_WhiteDiffuse = white;
        m_FogTableActive = table;
    }


    void Driver::DrawLines(
        const std::uint8_t * vertices,
        const int * indices,
        int count,
        bool strip
    )
    {
        if (vertices == nullptr || count <= 0)
            return;

        const std::uint32_t stride = VertexStride();

        for (int i = 0; i < count; ++i)
        {
            BeginBatch( Primitive::LINES, 2, 2 );

            const auto base = static_cast<std::uint16_t>( m_BatchVertices.size() );
            int a;
            int b;

            if (strip)
            {
                a = indices != nullptr ? indices[i] : i;
                b = indices != nullptr ? indices[i + 1] : i + 1;
            }
            else
            {
                a = indices != nullptr ? indices[i * 2] : i * 2;
                b = indices != nullptr ? indices[i * 2 + 1] : i * 2 + 1;
            }

            PushVertex( vertices + static_cast<std::size_t>(a) * stride );
            PushVertex( vertices + static_cast<std::size_t>(b) * stride );

            CapturedIndex( base );
            CapturedIndex( static_cast<std::uint16_t>(base + 1) );
        }
    }


    void Driver::DrawPoints(
        const std::uint8_t * vertices,
        const int * indices,
        int count
    )
    {
        if (vertices == nullptr || count <= 0)
            return;

        const std::uint32_t stride = VertexStride();

        for (int i = 0; i < count; ++i)
        {
            BeginBatch( Primitive::POINTS, 1, 1 );

            const auto base = static_cast<std::uint16_t>( m_BatchVertices.size() );
            const int index = indices != nullptr ? indices[i] : i;
            PushVertex( vertices + static_cast<std::size_t>( index ) * stride );
            CapturedIndex( base );
        }
    }


    void Driver::DrawRaw(
        const std::uint32_t * description
    )
    {
        if (description == nullptr || !m_FrameView)
            return;

        Flush();

        if (m_Locked)
            UnlockWindow( nullptr );

        // { primitive, fvf, vertices, vertex count (u16), indices, index count (u16) }.
        const std::uint32_t primitive = description[0];
        const std::uint32_t fvf = description[1];
        const auto * vertices = reinterpret_cast<const std::uint8_t *>(description[2]);
        const std::size_t vertex_count = description[3] & 0xFFFF;
        const auto * indices = reinterpret_cast<const std::uint16_t *>(description[4]);
        const std::size_t index_count = description[5] & 0xFFFF;
        const std::size_t stride = (fvf & 0xF00) == 0x200 ? 40 : 32;

        if (vertices == nullptr || vertex_count == 0 || vertex_count > RAW_VERTICES)
        {
            return;
        }

        // Expand strips and fans into lists so one topology per primitive class suffices (sized once, then written:
        // a push_back per index cost ~0.3 ms a frame).
        auto & list = m_BatchIndices;
        list.clear();

        const std::size_t count = indices != nullptr ? index_count : vertex_count; // both at most 0xFFFF
        static std::uint16_t sequence[0x10000] = {};
        if (sequence[1] == 0) for (std::size_t i = 0; i < 0x10000; ++i) sequence[i] = static_cast<std::uint16_t>(i);
        const std::uint16_t * in = indices != nullptr ? indices : sequence;

        Primitive kind = Primitive::TRIANGLES;
        switch (primitive)
        {
            case 1:
                kind = Primitive::POINTS;
                list.assign( in, in + count );
                break;

            case 2:
                kind = Primitive::LINES;
                list.assign( in, in + (count & ~std::size_t( 1 )) );
                break;

            case 3:
            {
                kind = Primitive::LINES;
                const std::size_t n = count > 1 ? count - 1 : 0;
                list.resize( 2 * n );
                for (std::size_t i = 0; i < n; ++i) { list[2 * i] = in[i]; list[2 * i + 1] = in[i + 1]; }
                break;
            }

            case 4:
                list.assign( in, in + (count - count % 3) );
                break;

            case 5:
            {
                const std::size_t n = count > 2 ? count - 2 : 0;
                list.resize( 3 * n );
                std::uint16_t * out = list.data();
                for (std::size_t i = 0; i < n; ++i, out += 3)
                {
                    const bool odd = (i & 1) != 0;
                    out[0] = in[odd ? i + 1 : i]; out[1] = in[odd ? i : i + 1]; out[2] = in[i + 2];
                }
                break;
            }

            case 6:
            {
                const std::size_t n = count > 2 ? count - 2 : 0;
                list.resize( 3 * n );
                std::uint16_t * out = list.data();
                for (std::size_t i = 1; i <= n; ++i, out += 3) { out[0] = in[0]; out[1] = in[i]; out[2] = in[i + 1]; }
                break;
            }

            default:
                list.clear();
                return;
        }

        if (list.empty() || list.size() > RAW_INDICES)
        {
            list.clear();
            return;
        }

        if(m_NativeCapture.collecting()) for(std::size_t i=0;i<list.size();++i) m_NativeCapture.index(static_cast<std::uint32_t>(i),0,false,false,m_FogTable,true);
        BeginDiagnosticBatch();
        m_BatchCamera = {}; // raw TL submissions carry no proven camera
        if (stride == sizeof( TlVertex ))
        {
            const auto * first = reinterpret_cast<const TlVertex *>( vertices );
            m_BatchVertices.assign( first, first + vertex_count );
        }
        else
        {
            m_BatchVertices.resize( vertex_count );
            for (std::size_t i = 0; i < vertex_count; ++i)
            {
                TlVertex & vertex = m_BatchVertices[i];
                std::memcpy( &vertex, vertices + i * stride, stride );
                vertex.m_U1 = vertex.m_V1 = 0.0f; // stride 32: no second texture set
            }
        }

        m_BatchPrimitive = kind;
        m_HudCorner=0;
        // (hudActive holds for the whole batch: asked once, not per index)
        if(kind==Primitive::TRIANGLES&&m_LiveNative.hudActive()) for(const auto index:list) CaptureHudIndex(index);
        m_HudCorner=0;
        Flush();
    }


    ID3D11SamplerState * Driver::GetSampler(
        int stage
    )
    {
        const auto & s = m_D3D.m_Stage[static_cast<std::size_t>(stage)];

        const std::uint64_t key = static_cast<std::uint64_t>(s[tss::MAGFILTER] & 7) | (static_cast<std::uint64_t>(s[tss::MINFILTER] & 7) << 3) |
            (static_cast<std::uint64_t>(s[tss::MIPFILTER] & 3) << 6) | (static_cast<std::uint64_t>(s[tss::ADDRESSU] & 7) << 8) |
            (static_cast<std::uint64_t>(s[tss::ADDRESSV] & 7) << 11) | (static_cast<std::uint64_t>(s[tss::MIPMAPLODBIAS]) << 32);

        if (!m_LastSampler[stage] || m_LastSamplerKey[stage] != key) { m_LastSampler[stage] = &m_Samplers[key]; m_LastSamplerKey[stage] = key; }
        auto & cached = *m_LastSampler[stage];

        if (cached)
        {
            return cached.Get();
        }

        const bool anisotropic = s[tss::MAGFILTER] == 5 || s[tss::MINFILTER] == 3 || (m_ConfigAnisotropy > 1 && s[tss::MINFILTER] >= 2);
        const bool mag_linear = s[tss::MAGFILTER] >= 2;
        const bool min_linear = s[tss::MINFILTER] >= 2;
        // About 60% of NFS5's world draws ask for mip filter none (top level only): fine on a 640x480
        // screen, but in the headsets' resolution and FOV distant textures shimmer like point sampling.
        const std::uint32_t mip = m_ConfigForceMips && s[tss::MIPFILTER] <= 1 ? 3u : s[tss::MIPFILTER];

        D3D11_SAMPLER_DESC desc = {};
        if (anisotropic)
        {
            desc.Filter = D3D11_FILTER_ANISOTROPIC;
            desc.MaxAnisotropy = m_ConfigAnisotropy > 1 ? static_cast<UINT>(std::min( m_ConfigAnisotropy, 16 )) : 16u;
        }
        else
        {
            int filter = 0;

            if (mip == 3)
            {
                filter |= 0x1;
            }

            if (mag_linear)
            {
                filter |= 0x4;
            }

            if (min_linear)
            {
                filter |= 0x10;
            }

            desc.Filter = static_cast<D3D11_FILTER>(filter);
            desc.MaxAnisotropy = 1;
        }

        desc.AddressU = ToAddress( s[tss::ADDRESSU] );
        desc.AddressV = ToAddress( s[tss::ADDRESSV] );
        desc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        desc.MipLODBias = AsFloat( s[tss::MIPMAPLODBIAS] );
        desc.ComparisonFunc = D3D11_COMPARISON_NEVER;
        desc.MinLOD = 0.0f;

        // Mip filter none samples the top level only.
        desc.MaxLOD = mip <= 1 ? 0.0f : D3D11_FLOAT32_MAX;
        m_Device->CreateSamplerState( &desc, cached.Put() );
        return cached.Get();
    }

    bool Driver::ApplyPipeline()
    {
        ProfScope prof( m_Prof[6], m_ConfigProfile );
        const auto & render = m_D3D.m_Render;

        // Constants.
        DrawConstants constants = {};
        constants.m_Target[0] = static_cast<float>(m_Width);
        constants.m_Target[1] = static_cast<float>(m_Height);
        constants.m_Target[2] = 1.0f / static_cast<float>(std::max( m_Width, 1 ));
        constants.m_Target[3] = 1.0f / static_cast<float>(std::max( m_Height, 1 ));

        for (int stage = 0; stage < MAX_STAGES; ++stage)
        {
            const auto & s = m_D3D.m_Stage[static_cast<std::size_t>( stage )];

            constants.m_ColorOp[stage][0] = static_cast<std::int32_t>( s[tss::COLOROP] );
            constants.m_ColorOp[stage][1] = static_cast<std::int32_t>( s[tss::COLORARG1] );
            constants.m_ColorOp[stage][2] = static_cast<std::int32_t>( s[tss::COLORARG2] );
            constants.m_AlphaOp[stage][0] = static_cast<std::int32_t>( s[tss::ALPHAOP] );
            constants.m_AlphaOp[stage][1] = static_cast<std::int32_t>( s[tss::ALPHAARG1] );
            constants.m_AlphaOp[stage][2] = static_cast<std::int32_t>( s[tss::ALPHAARG2] );
        }

        ColorToFloat4( render[rs::TEXTUREFACTOR], constants.m_Factor );
        ColorToFloat4( render[rs::FOGCOLOR] | 0xFF000000u, constants.m_FogColor );

        constants.m_FogParams[0] = AsFloat( render[rs::FOGSTART] );
        constants.m_FogParams[1] = AsFloat( render[rs::FOGEND] );
        constants.m_FogParams[2] = AsFloat( render[rs::FOGDENSITY] );
        constants.m_FogParams[3] = static_cast<float>(render[rs::FOGTABLEMODE] + (m_TestFog == 2 ? 8u : 0u)); // test: fog over the depth value, as before
        constants.m_Flags[0] = render[rs::FOGENABLE] != 0 && m_TestFog != 1;
        // What the game asks for as fog, logged when it changes (a few lines a race): mode 1 exp, 2 exp2, 3 linear, 0 = the
        // per-vertex table.
        if (render[rs::FOGENABLE] && m_FogLogged < 24 && (m_FogSeen[0] != render[rs::FOGTABLEMODE] || m_FogSeen[1] != render[rs::FOGDENSITY] || m_FogSeen[2] != render[rs::FOGCOLOR] || m_FogSeen[3] != (m_FogTableActive ? 1u : 0u)))
        {
            m_FogSeen[0] = render[rs::FOGTABLEMODE]; m_FogSeen[1] = render[rs::FOGDENSITY]; m_FogSeen[2] = render[rs::FOGCOLOR]; m_FogSeen[3] = m_FogTableActive ? 1u : 0u; ++m_FogLogged;
            Log( "Fog asked: mode %u density %g colour %06X vertex table %u (start %g end %g)", m_FogSeen[0], AsFloat( render[rs::FOGDENSITY] ), m_FogSeen[2], m_FogSeen[3], AsFloat( render[rs::FOGSTART] ), AsFloat( render[rs::FOGEND] ) );
        }
        constants.m_Flags[1] = render[rs::SPECULARENABLE] != 0;
        constants.m_Flags[2] = render[rs::ALPHATESTENABLE] != 0 ? static_cast<std::int32_t>(render[rs::ALPHAFUNC]) : 8;
        constants.m_Flags[3] = (m_Bound[0] != nullptr ? 1 : 0) | (m_Bound[1] != nullptr ? 2 : 0);
        constants.m_AlphaRef[0] = static_cast<float>(render[rs::ALPHAREF] & 0xFF) / 255.0f;

        // Only this function writes the buffer: the same constants as the batch before (most of a frame's) are still in it.
        static_assert(sizeof(constants)==sizeof(m_CapturedConstants));
        if (!m_DrawConstantsHeld || std::memcmp( &constants, &m_CapturedConstants, sizeof( constants ) ) != 0)
        {
            D3D11_MAPPED_SUBRESOURCE mapped = {};
            if (FAILED( m_Context->Map( m_DrawConstants.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped ) ))
                return false;
            std::memcpy( mapped.pData, &constants, sizeof( constants ) );
            m_Context->Unmap( m_DrawConstants.Get(), 0 );
            m_DrawConstantsHeld = true;
        }
        std::memcpy(&m_CapturedConstants,&constants,sizeof(constants));

        // Blend.
        const std::uint64_t blend_key = static_cast<std::uint64_t>(render[rs::ALPHABLENDENABLE] != 0) |
            (static_cast<std::uint64_t>(render[rs::SRCBLEND] & 0xFF) << 8) |
            (static_cast<std::uint64_t>(render[rs::DESTBLEND] & 0xFF) << 16);

        if (!m_LastBlend || m_LastBlendKey != blend_key) { m_LastBlend = &m_Blends[blend_key]; m_LastBlendKey = blend_key; }
        auto & blend = *m_LastBlend;

        if (!blend)
        {
            D3D11_BLEND_DESC desc = {};
            auto & target = desc.RenderTarget[0];
            std::uint32_t source_blend = render[rs::SRCBLEND];
            std::uint32_t destination_blend = render[rs::DESTBLEND];

            // BOTHSRCALPHA and BOTHINVSRCALPHA set both factors
            if (source_blend == 12)
            {
                source_blend = 5;
                destination_blend = 6;
            }
            else if (source_blend == 13)
            {
                source_blend = 6;
                destination_blend = 5;
            }

            target.BlendEnable = render[rs::ALPHABLENDENABLE] != 0;
            target.SrcBlend = ToBlend( source_blend, false );
            target.DestBlend = ToBlend( destination_blend, false );
            target.BlendOp = D3D11_BLEND_OP_ADD;
            target.SrcBlendAlpha = ToBlend( source_blend, true );
            target.DestBlendAlpha = ToBlend( destination_blend, true );
            target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
            target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
            m_Device->CreateBlendState( &desc, blend.Put() );
        }

        const float factor[4] = {};
        m_Context->OMSetBlendState( blend.Get(), factor, 0xFFFFFFFF );
        m_BlendKey = blend_key; m_BlendApplied = blend.Get();

        // Depth and stencil.
        const bool depth_enable = render[rs::ZENABLE] != 0;
        const std::uint64_t depth_key = static_cast<std::uint64_t>(depth_enable) | (static_cast<std::uint64_t>(render[rs::ZWRITEENABLE] != 0) << 1) |
            (static_cast<std::uint64_t>(render[rs::ZFUNC] & 15) << 2) |
            (static_cast<std::uint64_t>(render[rs::STENCILENABLE] != 0) << 6) |
            (static_cast<std::uint64_t>(render[rs::STENCILFUNC] & 15) << 7) |
            (static_cast<std::uint64_t>(render[rs::STENCILFAIL] & 15) << 11) |
            (static_cast<std::uint64_t>(render[rs::STENCILZFAIL] & 15) << 15) |
            (static_cast<std::uint64_t>(render[rs::STENCILPASS] & 15) << 19) |
            (static_cast<std::uint64_t>(render[rs::STENCILMASK] & 0xFF) << 23) |
            (static_cast<std::uint64_t>(render[rs::STENCILWRITEMASK] & 0xFF) << 31);

        if (!m_LastDepth || m_LastDepthKey != depth_key) { m_LastDepth = &m_DepthStates[depth_key]; m_LastDepthKey = depth_key; }
        auto & depth = *m_LastDepth;

        if (!depth)
        {
            D3D11_DEPTH_STENCIL_DESC desc = {};
            desc.DepthEnable = depth_enable;
            desc.DepthWriteMask = depth_enable && render[rs::ZWRITEENABLE] != 0 ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
            desc.DepthFunc = ToCompare( render[rs::ZFUNC] );
            desc.StencilEnable = render[rs::STENCILENABLE] != 0;
            desc.StencilReadMask = static_cast<UINT8>(render[rs::STENCILMASK] & 0xFF);
            desc.StencilWriteMask = static_cast<UINT8>(render[rs::STENCILWRITEMASK] & 0xFF);
            desc.FrontFace.StencilFunc = ToCompare( render[rs::STENCILFUNC] );
            desc.FrontFace.StencilFailOp = ToStencilOp( render[rs::STENCILFAIL] );
            desc.FrontFace.StencilDepthFailOp = ToStencilOp( render[rs::STENCILZFAIL] );
            desc.FrontFace.StencilPassOp = ToStencilOp( render[rs::STENCILPASS] );
            desc.BackFace = desc.FrontFace;
            m_Device->CreateDepthStencilState( &desc, depth.Put() );
        }

        m_Context->OMSetDepthStencilState( depth.Get(), render[rs::STENCILREF] & 0xFF );
        m_DepthKey = depth_key; m_DepthApplied = depth.Get(); m_StencilRefApplied = render[rs::STENCILREF] & 0xFF;

        // Rasterizer, D3D7 culls by screen winding like D3D11 with clockwise front faces.
        const std::uint64_t raster_key = static_cast<std::uint64_t>(render[rs::CULLMODE] & 3) |
            (static_cast<std::uint64_t>(render[rs::FILLMODE] == 2) << 2);

        if (!m_LastRaster || m_LastRasterKey != raster_key) { m_LastRaster = &m_Rasters[raster_key]; m_LastRasterKey = raster_key; }
        auto & raster = *m_LastRaster;

        if (!raster)
        {
            D3D11_RASTERIZER_DESC desc = {};
            desc.FillMode = render[rs::FILLMODE] == 2 ? D3D11_FILL_WIREFRAME : D3D11_FILL_SOLID;
            const std::uint32_t cull = render[rs::CULLMODE];
            desc.CullMode = cull == 2 ? D3D11_CULL_FRONT : (cull == 3 ? D3D11_CULL_BACK : D3D11_CULL_NONE);
            desc.FrontCounterClockwise = FALSE;
            desc.DepthClipEnable = TRUE;
            desc.ScissorEnable = TRUE;
            m_Device->CreateRasterizerState( &desc, raster.Put() );
        }

        m_Context->RSSetState( raster.Get() );
        m_RasterApplied = raster.Get();

        D3D11_VIEWPORT viewport = { 0, 0, static_cast<float>(m_RenderWidth), static_cast<float>(m_RenderHeight), 0, 1 };
        m_Context->RSSetViewports( 1, &viewport );
        const D3D11_RECT scissor = ScaledClip();
        m_Context->RSSetScissorRects( 1, &scissor );

        ID3D11RenderTargetView * target = m_FrameView.Get();
        m_Context->OMSetRenderTargets( 1, &target, m_DepthView.Get() );

        m_Context->IASetInputLayout( m_SceneLayout.Get() );
        UINT stride = sizeof( TlVertex );
        UINT offset = 0;
        ID3D11Buffer * vertex_buffer = m_VertexBuffer.Get();
        m_Context->IASetVertexBuffers( 0, 1, &vertex_buffer, &stride, &offset );
        m_Context->IASetIndexBuffer( m_IndexBuffer.Get(), DXGI_FORMAT_R16_UINT, 0 );
        m_Context->VSSetShader( m_SceneVs.Get(), nullptr, 0 );
        m_Context->PSSetShader( m_ScenePs.Get(), nullptr, 0 );
        ID3D11Buffer * constant_buffer = m_DrawConstants.Get();
        m_Context->VSSetConstantBuffers( 0, 1, &constant_buffer );
        m_Context->PSSetConstantBuffers( 0, 1, &constant_buffer );

        ID3D11Buffer *eye_buffer = m_EyeConstants.Get();
        m_Context->VSSetConstantBuffers(1, 1, &eye_buffer);

        ID3D11ShaderResourceView * views[MAX_STAGES] = {};
        ID3D11SamplerState * samplers[MAX_STAGES] = {};

        for (int stage = 0; stage < MAX_STAGES; ++stage)
        {
            if (m_Bound[static_cast<std::size_t>( stage )] != nullptr)
            {
                views[stage] = m_Bound[static_cast<std::size_t>( stage )]->m_View.Get();
            }

            samplers[stage] = GetSampler( stage );
        }

        m_Context->PSSetShaderResources( 0, MAX_STAGES, views );
        m_Context->PSSetSamplers( 0, MAX_STAGES, samplers );
        return blend && depth && raster;
    }


    void Driver::Flush()
    {
        ProfScope prof( m_Prof[0], m_ConfigProfile );
        // GPU stage 6: everything one batch costs (its draws and target switches); idle time between batches stays out.
        struct BatchSpan { Driver & d; int mark; ~BatchSpan() { d.BusyDone( mark, 6 ); } } batchSpan{ *this, BusyMark() };
        if (m_BatchIndices.empty() || m_BatchVertices.empty() || !m_FrameView)
        {
            m_PassCapture.cancelBatch();
            m_BatchVertices.clear();
            m_BatchIndices.clear();
        m_NativeCapture.clearPending();
            return;
        }
        ++m_TraceBatches;
        struct TraceClock { std::int64_t * sum; LARGE_INTEGER t0{}; TraceClock( std::int64_t * s ) : sum( s ) { if (sum) ::QueryPerformanceCounter( &t0 ); } ~TraceClock() { if (!sum) return; LARGE_INTEGER t1; ::QueryPerformanceCounter( &t1 ); *sum += t1.QuadPart - t0.QuadPart; } } traceClock{ m_TraceFile ? &m_TraceFlushTicks : nullptr };

        auto discard = [this](){m_PassCapture.cancelBatch();m_BatchVertices.clear();m_BatchIndices.clear();
        m_NativeCapture.clearPending();m_BatchPrimitive=Primitive::NONE;};
        // A ring wrap discards the buffers deferred records still draw from: replay them first.
        if (m_VertexRing + m_BatchVertices.size() > RING_VERTICES || m_IndexRing + m_BatchIndices.size() > RING_INDICES) { ++m_TraceWraps; ReplayDeferred(); }
        if (!ApplyPipeline())
        {
            discard();
            return;
        }

        if (m_Bound[0] && m_Bound[0]->m_EnvMap)
        {
            if (m_EnvSigned) EnvGeometryNormals();
            if (m_EnvSmoothCos < 1.0f && m_BatchPrimitive == Primitive::TRIANGLES) SmoothEnvNormals();
        }
        D3D11_MAPPED_SUBRESOURCE mapped = {};
        LARGE_INTEGER q0{}, q1{}, q2{}, q3{}; if (m_ConfigProfile) ::QueryPerformanceCounter( &q0 );
        const UINT vertices = UINT( m_BatchVertices.size() ), indexCount = UINT( m_BatchIndices.size() );
        const bool vertexWrap = m_VertexRing + vertices > RING_VERTICES;
        if (FAILED( m_Context->Map( m_VertexBuffer.Get(), 0, vertexWrap ? D3D11_MAP_WRITE_DISCARD : D3D11_MAP_WRITE_NO_OVERWRITE, 0, &mapped ) ))
        {discard();return;}
        if (vertexWrap) { m_VertexRing = 0; ShadowTraceWrapped(); }
        std::memcpy( static_cast<char *>( mapped.pData ) + std::size_t( m_VertexRing ) * sizeof( TlVertex ), m_BatchVertices.data(), vertices * sizeof( TlVertex ) );
        m_Context->Unmap( m_VertexBuffer.Get(), 0 );
        m_BatchBaseVertex = m_VertexRing; m_VertexRing += vertices;
        const bool indexWrap = m_IndexRing + indexCount > RING_INDICES;
        if (FAILED( m_Context->Map( m_IndexBuffer.Get(), 0, indexWrap ? D3D11_MAP_WRITE_DISCARD : D3D11_MAP_WRITE_NO_OVERWRITE, 0, &mapped ) ))
        {discard();return;}
        if (indexWrap) { m_IndexRing = 0; ShadowTraceWrapped(); }
        std::memcpy( static_cast<char *>( mapped.pData ) + std::size_t( m_IndexRing ) * sizeof( std::uint16_t ), m_BatchIndices.data(), indexCount * sizeof( std::uint16_t ) );
        m_Context->Unmap( m_IndexBuffer.Get(), 0 );
        m_BatchStartIndex = m_IndexRing; m_IndexRing += indexCount;

        D3D11_PRIMITIVE_TOPOLOGY topology = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;

        if (m_BatchPrimitive == Primitive::LINES)
        {
            topology = D3D11_PRIMITIVE_TOPOLOGY_LINELIST;
        }
        else if (m_BatchPrimitive == Primitive::POINTS)
        {
            topology = D3D11_PRIMITIVE_TOPOLOGY_POINTLIST;
        }

        m_Context->IASetPrimitiveTopology( topology );
        if (m_ConfigProfile) { ::QueryPerformanceCounter( &q1 ); m_Prof[7] += q1.QuadPart - q0.QuadPart; }
        m_PassCapture.recordBatch(static_cast<std::uint32_t>(m_BatchPrimitive),
            m_BatchVertices.data(), static_cast<std::uint32_t>(m_BatchVertices.size()), sizeof(TlVertex),
            m_BatchIndices.data(), static_cast<std::uint32_t>(m_BatchIndices.size()));
        std::array<nfs5material::TextureKey,2> captureKeys{};
        for(unsigned i=0;i<2;++i) if(m_Bound[i]) captureKeys[i]={m_Bound[i]->m_CaptureIdentity,m_Bound[i]->m_CaptureRevision};
        m_NativeCapture.record(m_Context.Get(),m_CapturedConstants,m_BatchVertices.data(),m_BatchVertices.size(),
            m_BatchIndices.data(),m_BatchIndices.size(),m_BatchPrimitive==Primitive::TRIANGLES?3u:m_BatchPrimitive==Primitive::LINES?2u:1u,captureKeys);
        if (m_ConfigProfile) { ::QueryPerformanceCounter( &q2 ); m_Prof[8] += q2.QuadPart - q1.QuadPart; }
        // While the desktop window shows an eye image (F10) the game's own desktop picture is not seen:
        // batches drawn into the eyes skip it; HUD, mirror pass and menus still reach it.
        const bool desktopWorld = m_ConfigDesktopWorld > 0 || (m_ConfigDesktopWorld < 0 && m_DesktopView == 0);
        if (!m_Bound[0] && m_D3D.m_Render[rs::ZFUNC] == 8 && !m_D3D.m_Render[rs::ZWRITEENABLE] && m_BatchVertices.size() > 20) // sky dome batches by pass
            ++m_DomeBatches[!m_MirrorCamValid ? 0 : !m_MirrorCaptureOnly ? 1 : m_MirrorKind == 2 ? 2 : m_MirrorKind == 4 ? 3 : m_MirrorKind == 8 ? 4 : 5];
        if ((m_ConfigTlEyes || m_FlatReflect) && (m_EnvSideActive || (m_MirrorCamValid && m_MirrorCaptureOnly)))
        {
            // A reflection side pass: only the cube sees it (desktop, HUD layer and mirror glass keep the real mirror).
            if (m_MirrorCamValid && m_MirrorCaptureOnly && m_BatchPrimitive == Primitive::TRIANGLES) { ++m_EnvSideBatches; CaptureMirrorEnv( static_cast<UINT>(m_BatchIndices.size()) ); }
            if (m_MirrorCamValid && m_MirrorSide && m_BatchPrimitive == Primitive::TRIANGLES) DrawMirrorEyes( static_cast<UINT>(m_BatchIndices.size()) ); // a side mirror
        }
        else if (m_FlatReflect)
        {
            // The flat game with dynamic reflections: the picture as the game drew it; Main batches also go into the cube.
            const UINT indices = static_cast<UINT>(m_BatchIndices.size());
            if (m_BatchPrimitive != Primitive::TRIANGLES || !DrawFlatReflect( indices ))
                m_Context->DrawIndexed( indices, m_BatchStartIndex, INT( m_BatchBaseVertex ) );
            if (m_MirrorCamValid && m_BatchPrimitive == Primitive::TRIANGLES) CaptureMirrorEnv( indices );
        }
        else if (m_ConfigTlEyes)
        {
            const UINT indices = static_cast<UINT>(m_BatchIndices.size());
            const std::uint64_t drawn = m_TlDrawn;
            if (desktopWorld)
            {
                m_Context->DrawIndexed( indices, m_BatchStartIndex, INT( m_BatchBaseVertex ) );
                if (m_ConfigProfile) { ::QueryPerformanceCounter( &q3 ); m_Prof[9] += q3.QuadPart - q2.QuadPart; }
                if (m_BatchPrimitive != Primitive::TRIANGLES || !DrawTlEyes( indices ))
                    DrawTlHud( indices );
            }
            else if (m_BatchPrimitive != Primitive::TRIANGLES || !DrawTlEyes( indices ))
            {
                m_Context->DrawIndexed( indices, m_BatchStartIndex, INT( m_BatchBaseVertex ) );
                DrawTlHud( indices );
            }
            else if (m_SunBlockValid) DrawSunBlock( indices ); // in the eyes: the part over the sun's block goes into the frame too
            if (m_MirrorCamValid && m_BatchPrimitive == Primitive::TRIANGLES) { CaptureMirrorEnv( indices ); DrawMirrorEyes( indices ); }
            if (m_TlDump == 2) DumpTlBatch( m_TlDrawn != drawn ? "eyes" : "hud" );
        }
        else
            m_Context->DrawIndexed( static_cast<UINT>(m_BatchIndices.size()), m_BatchStartIndex, INT( m_BatchBaseVertex ) );

        m_BatchVertices.clear();
        m_BatchIndices.clear();
        m_NativeCapture.clearPending();
        m_BatchPrimitive = Primitive::NONE;
    }
}
