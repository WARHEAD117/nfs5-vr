#pragma once

// THRASH driver on Direct3D 11.
// Keeps the D3D7 state dx7z.dll would have set, batches the pre transformed vertices
// and draws them with a fixed function emulation shader into an off screen target at
// the game resolution, which is scaled into a flip model swap chain on pageflip.

#include <windows.h>
#include <d3d11.h>
#include <d3d11_1.h>
#include <dxgi1_5.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include <map>

#include "d3d7_state.h"
#include "../../material_gpu/driver_capture.hpp"
#include "../../material_gpu/backend_observation.hpp"
#include "desktop_aspect.hpp"
#include "mirror_glass.hpp"
#include "vr_projection.hpp"
#include "dash_gauges.hpp"
#include "hud_layout.hpp"
#include "../../diagnostics/vr_diagnostics.hpp"
#include "../../live_consumer.hpp"

namespace dx11z
{
    template <typename T>
    class ComPtr
    {
    private:

        T * m_Pointer = nullptr;

    public:

        ComPtr() = default;

        ComPtr( const ComPtr & other ) : m_Pointer( other.m_Pointer )
        {
            if (m_Pointer)
            {
                m_Pointer->AddRef();
            }
        }

        ComPtr & operator=( const ComPtr & other )
        {
            if (this != &other)
            {
                Reset();
                m_Pointer = other.m_Pointer;

                if (m_Pointer)
                {
                    m_Pointer->AddRef();
                }
            }

            return *this;
        }

        ~ComPtr()
        {
            Reset();
        }

        void Reset()
        {
            if (m_Pointer)
            {
                m_Pointer->Release();
                m_Pointer = nullptr;
            }
        }

        T * Get() const
        {
            return m_Pointer;
        }

        T ** Put()
        {
            Reset();
            return &m_Pointer;
        }

        T * operator->() const
        {
            return m_Pointer;
        }

        explicit operator bool() const
        {
            return m_Pointer != nullptr;
        }
    };

    // Lock description returned by 'lockwindow', layout fixed by the game.
    struct LockInfo
    {
        void * m_Bits;
        std::int32_t m_Pitch;
        std::int32_t m_Format;
        std::int32_t m_Width;
        std::int32_t m_Height;
    };

    // Mode list entry, 40 bytes, layout fixed by the game.
    struct ModeRecord
    {
        std::int32_t m_Width;
        std::int32_t m_Height;
        std::int32_t m_Bpp;
        std::int32_t m_Format;
        std::int32_t m_Valid;
        std::int32_t m_Buffers;
        std::int32_t m_Capability;
        std::int32_t m_Reserved[3];
    };

    // About block, 208 bytes, layout fixed by the game.
    struct AboutBlock
    {
        std::uint32_t m_Signature; // +00
        std::uint32_t m_Size; // +04
        std::uint32_t m_Version; // +08
        std::uint32_t m_Flags; // +0C
        std::int32_t m_TextureWidthMin; // +10
        std::int32_t m_TextureWidthMax; // +14
        std::int32_t m_TextureWidthMultiple;
        std::int32_t m_TextureHeightMin; // +1C
        std::int32_t m_TextureHeightMax; // +20
        std::int32_t m_TextureHeightMultiple;
        std::int32_t m_ClipAlign; // +28
        std::int32_t m_FormatCount; // +2C
        const std::int32_t * m_Formats; // +30
        std::int32_t m_PaletteFormatCount; // +34
        const std::int32_t * m_PaletteFormats;
        std::int32_t m_ModeCount; // +3C
        ModeRecord * m_Modes; // +40
        std::int32_t m_Stages; // +44
        std::int32_t m_Unknown48;
        std::uint32_t m_Constants[3]; // +4C
        std::uint32_t m_Unknown58[5];
        std::int32_t m_Subtype; // +6C
        std::uint32_t m_TextureMemory; // +70
        std::int32_t m_TextureMemoryType; // +74
        const char * m_Author; // +78
        std::int32_t m_DxVersion; // +7C
        char m_Name[80]; // +80
    };

    // Vertex as the game passes it, the second UV pair only with state 2A.
    // A vector whose resize leaves new elements uninitialised (batch buffers are filled right after: the zeroing
    // memset of every game batch cost ~0.15 ms a frame).
    template <class T> struct UninitAllocator : std::allocator<T>
    {
        template <class U> struct rebind { using other = UninitAllocator<U>; };
        UninitAllocator() = default;
        template <class U> UninitAllocator( const UninitAllocator<U> & ) noexcept {}
        template <class U> void construct( U * p ) noexcept { ::new (static_cast<void *>( p )) U; }
        template <class U, class... A> void construct( U * p, A &&... a ) { ::new (static_cast<void *>( p )) U( std::forward<A>( a )... ); }
    };

    struct TlVertex
    {
        float m_X;
        float m_Y;
        float m_Z;
        float m_Rhw;
        std::uint32_t m_Diffuse;
        std::uint32_t m_Specular;
        float m_U0;
        float m_V0;
        float m_U1;
        float m_V1;
    };

    struct Texture
    {
        std::uint32_t m_Magic = 0x58544433;
        std::int32_t m_Width = 0;
        std::int32_t m_Height = 0;
        std::int32_t m_Format = 0;
        std::int32_t m_Levels = 1;
        std::int32_t m_Stage = 0;
        std::uint64_t m_CaptureIdentity = 0, m_CaptureRevision = 0;
        bool m_EnvMap = false; // the game's car reflection sphere map (SPC2/SPC3 of carcmn.fsh, DetectEnvMap)
        ComPtr<ID3D11Texture2D> m_Texture;
        ComPtr<ID3D11ShaderResourceView> m_View;
    };

    class Driver
    {
    private:

        static constexpr std::size_t BATCH_VERTICES = 16384;
        static constexpr std::size_t BATCH_INDICES = BATCH_VERTICES * 3;
        static constexpr int STATE_SLOTS = 8;

        enum WindowMode
        {
            WINDOW_BORDERLESS = 0,
            WINDOW_FULLSCREEN = 1,
            WINDOW_WINDOWED = 2
        };

        enum class Primitive
        {
            NONE,
            TRIANGLES,
            LINES,
            POINTS
        };

        // Window and swap chain.
        HWND m_Window = nullptr;
        bool m_Windowed = false;
        HMODULE m_Compiler = nullptr;

        ComPtr<ID3D11Device> m_Device;
        ComPtr<ID3D11DeviceContext> m_Context;
        ComPtr<IDXGISwapChain1> m_SwapChain;
        ComPtr<ID3D11RenderTargetView> m_BackBufferView;
        std::int32_t m_BackBufferWidth = 0;
        std::int32_t m_BackBufferHeight = 0;

        // Off screen frame, rendered at a scaled resolution and with multisampling. The
        // game sees 'm_Width' by 'm_Height', locks and rectangle copies go through game sized
        // copies of the frame.
        ComPtr<ID3D11Texture2D> m_Frame;
        ComPtr<ID3D11RenderTargetView> m_FrameView;
        ComPtr<ID3D11Texture2D> m_Resolved;
        ComPtr<ID3D11ShaderResourceView> m_ResolvedView;
        ComPtr<ID3D11Texture2D> m_Depth;
        ComPtr<ID3D11DepthStencilView> m_DepthView;

        // Front buffer, window 1. It holds the last presented frame, the movie player
        // writes into it through locks and expects the picture to show at once.
        ComPtr<ID3D11Texture2D> m_Front;
        ComPtr<ID3D11RenderTargetView> m_FrontTarget;
        ComPtr<ID3D11ShaderResourceView> m_FrontView;
        ComPtr<ID3D11Texture2D> m_GameFrame;
        ComPtr<ID3D11RenderTargetView> m_GameFrameView;
        ComPtr<ID3D11Texture2D> m_Upload;
        ComPtr<ID3D11ShaderResourceView> m_UploadView;
        ComPtr<ID3D11Texture2D> m_Staging;
        std::int32_t m_Width = 0;
        std::int32_t m_Height = 0;
        std::int32_t m_RenderWidth = 0;
        std::int32_t m_RenderHeight = 0;
        float m_ScaleX = 1.0f;
        float m_ScaleY = 1.0f;
        UINT m_Samples = 1;
        bool m_Resolve = false;

        // Settings from [Dx11] in 'nfs5_enhanced.ini'.
        bool m_ConfigLoaded = false;
        int m_ConfigScale = 0;
        int m_ConfigSamples = 4;
        int m_ConfigAnisotropy = 0;
        int m_ConfigWindowMode = WINDOW_BORDERLESS;
        int m_ConfigWindowWidth = 0;
        int m_ConfigWindowHeight = 0;
        bool m_WindowPlaced = false;
        bool m_ConfigVsync = true;
        bool m_ConfigMinimize = true;
        bool m_AllowTearing = false;
        UINT m_SwapChainFlags = 0;
        WNDPROC m_OriginalWndProc = nullptr;

        // Set while another program is active, the game then may not take the focus back.
        volatile bool m_Inactive = false;

        // Set on activation, exclusive fullscreen is entered again on the next page flip.
        volatile bool m_ReenterFullscreen = false;
        bool m_FocusPatched = false;
        bool m_MousePatched = false;
        HRESULT m_LastPresentResult = S_OK;
        HWND m_SubclassedWindow = nullptr;
        int m_TraceLines = 0;
        std::uint32_t m_FlipCount = 0;
        LONGLONG m_FlipStageTicks[5] = {};
        vrdiag::Capture m_PassCapture;
        nfmcollector::Collector m_NativeCapture;
        nfs5_live::Consumer m_LiveNative;
        // TL reprojection: the game camera (EAGL projection 0x148, viewport 0x1D8 of
        // [[0x69E0D4]]) each batch was emitted under, so Flush can restore camera space.
        struct GameCamera { std::uint32_t eagl = 0; float projection[16]{}, viewport[4]{}; bool valid = false; };
        GameCamera m_BatchCamera;
        bool m_ConfigTlEyes = false;
        // Car mirror glass tracking ([Dx11] VrCarMirror): the cockpit mirror glass is
        // found every Main by the texture coordinates of its vertices (per-car table read offline from
        // the car models); its corners (TL,TR,BL,BR) in
        // source-camera coordinates go to the consumer, which draws the desktop mirror there in both eyes.
        bool m_ConfigCarMirror = false;
        std::vector<mirror_glass::Key> m_GlassKeys;
        std::vector<mirror_glass::Model> m_GlassModels;
        std::vector<unsigned> m_GlassOrder;                                  // m_GlassKeys indices by u
        struct GlassCandidates { const TlVertex * v[3]; unsigned n; };
        std::vector<GlassCandidates> m_GlassCand;                            // per key, current batch
        unsigned m_GlassModel = ~0u;                                         // last accepted model (log on change)
        unsigned m_GlassRejectLogged[64] = {}; // per glass model: rejected fits logged
        std::uint64_t m_TlRawFrame = 0; std::string m_TlRawPath; // diagnostic: tl_frame.bin of the first TL dump
        std::uint64_t m_GlassRejects[mirror_glass::RejectCount] = {};       // [0] partial matches, then by reason
        float m_Glass[12] = {};
        float m_GlassHold[12] = {}, m_GlassMatch[12] = {};                   // static glass (observer), glass matched by VrCarMirrorCheck
        bool m_GlassHoldValid = false, m_GlassMatched = false, m_ConfigCarMirrorCheck = false;
        std::uint64_t m_GlassChecks = 0, m_GlassCheckFar = 0, m_GlassHoldFrames = 0; double m_GlassCheckSum = 0, m_GlassCheckMax = 0; // static vs matched, corner distance (m)
        void CheckGlass( unsigned model );
        unsigned m_GlassFound = 0;
        // Background at infinity ([Dx11] VrSkyInfinity): depth-always, no-write batches drawn before
        // any depth-writing batch of the frame (sky dome, sun, clouds) get the eye rotation only.
        bool m_ConfigSkyInfinity = true, m_MainDepthWritten = false;
        bool m_ConfigForceMips = true; // [Dx11] ForceMipFilter: mip filter "none" sampled as linear (distant texture shimmer in VR)
        std::uint64_t m_TlBackground = 0;
        std::uint64_t m_TlTexStats[4] = {}; // eye batches: textured, one-level texture, mip filter none, mag/min point
        std::uint64_t m_GlassFrames = 0;
        std::uint64_t m_HudBatchesAtFlip = 0; char m_HudHistory[121] = {}; unsigned m_HudHistoryLen = 0; // per-flip HUD presence (diagnostic)
        unsigned m_DecalsFrame = 0; char m_DecalHistory[121] = {}; unsigned m_DecalHistoryLen = 0; // per-flip count of nudged blended decals (shadows), 0-9/+ (diagnostic)
        void TrackMirrorGlass();
        // Dashboard gauges ([Dx11] VrDashGauges, dash_gauges.hpp): the speedometer/tachometer dial squares of
        // the cockpit are found every Main by their texture coordinates (per-car table read offline from the car
        // models) and the game's HUD gauges by their layout rectangle among the HUD batches; the consumer draws
        // the HUD gauge onto the dial in both eyes and removes it from the 2D panel.
        bool m_ConfigDashGauges = false;
        int m_ConfigHideHands = 2;                                        // VrHideHands: driver arms only from VrArmNear on (2), no hands and arms (1)
        int m_ConfigArmNear = 30;                                         // VrArmNear: cm from the eyes where the arms start (no hands seen)
        int m_ConfigArmKeep = 22;                                         // VrArmKeep: cm of arm kept round each hand
        struct ArmTri { float cut; std::uint16_t index[3]; };             // cut: 0 the hands (uncut), 1 the arms
        struct ArmGroup { UINT start, count; float cut; };
        std::vector<ArmTri> m_ArmTris; std::vector<ArmGroup> m_ArmGroups;  // this batch's arms, after the kept dash indices
        ComPtr<ID3D11PixelShader> m_ArmPs; ComPtr<ID3D11Buffer> m_ArmBuffer;
        std::map<ID3D11RasterizerState *, ComPtr<ID3D11RasterizerState>> m_ArmRasters;
        // Blended overlays that write depth with no offset of their own (lit windows laid on a facade): the flat game's
        // depth buffer rounds them onto the facade and LESSEQUAL lets the later one win; the eyes' float depth tells
        // the two triangles' rounding apart, so whole windows came and went with the view. Eye draws get these states
        // with a few float steps of depth bias toward the eye (per game rasterizer state).
        std::unordered_map<ID3D11RasterizerState *, ComPtr<ID3D11RasterizerState>> m_OverlayRasters;
        ID3D11RasterizerState * OverlayRaster( bool reversed );
        float m_Hands[2][3]{}; std::uint32_t m_HandFlip[2] = {~0u, ~0u}; // the hands' centres in source space and the flip they were seen
        std::vector<float> m_HandPoints;                                   // this batch's hand triangle vertices (x, y, z)
        void TrackHands();
        void DrawArms( bool envUse, ID3D11Buffer * eyeBuffer, const float * eyeFromSource, UINT width, UINT height, ID3D11RasterizerState * raster );
        struct HandTexture { const void * texture = nullptr; unsigned long long flip = 0; } m_HandTextures[4]; // the textures hand and arm triangles were found on (HideDashNeedles)
        std::uint64_t m_HandsHidden = 0;
        std::vector<unsigned> m_DashOrder;                                   // dash_gauges::kKeys indices by u
        std::vector<dash_gauges::Candidates> m_DashCand;                     // per key, current batch
        std::vector<unsigned> m_DashTouched;                                 // keys with candidates (cleared next batch)
        int m_DashModel = -1;                                                // last accepted model (log on change)
        unsigned long long m_DashRejects[dash_gauges::RejectCount] = {};     // per model with candidates, by reason
        std::uint64_t m_DashFrames = 0, m_DashHudFrames[dash_gauges::GaugeCount] = {}, m_DashHudMisses[dash_gauges::GaugeCount] = {};
        bool m_DashFound = false, m_DashDial[dash_gauges::GaugeCount] = {}, m_DashHudSeen[dash_gauges::GaugeCount] = {}, m_DashHudExpected[dash_gauges::GaugeCount] = {};
        std::uint32_t m_DashHudFlip = ~0u; unsigned m_DashHudLogged = 0, m_DashHudQuadCount = 0, m_DashHudMissRun = 0;
        float m_DashHudRect[dash_gauges::GaugeCount][4] = {}, m_DashHudQuads[8][4] = {};      // layout rectangles; large HUD quads this frame (diagnostic)
        void TrackDashGauges();
        void SetDashDial( unsigned gauge, const float corners[12], const float clip[4], const double centre[3] );
        std::uint64_t m_DashStaticFrames = 0;                                 // frames the observer placed the dials (NL_SetDashDials)
        // VrDashCheck=1 (tests): the dials are still searched in the batches and compared with the observer's static ones.
        bool m_ConfigDashCheck = false, m_DashStaticValid[dash_gauges::GaugeCount] = {}; float m_DashStatic[dash_gauges::GaugeCount][12] = {};
        std::uint64_t m_DashChecks = 0, m_DashCheckFar = 0; double m_DashCheckSum = 0, m_DashCheckMax = 0;   // largest corner distance, metres
        void TrackDashHud();
        // The game's HUD layout (hud_layout.hpp), read once per frame on the first HUD batch: element positions and
        // sizes for the dash gauges and the cockpit HUD panels (Consumer::setHudLayout).
        hud_layout::Layout m_HudLayout{};
        bool m_HudLayoutValid = false;
        std::uint32_t m_HudLayoutFlip = ~0u, m_HudLayoutIndex = ~0u;
        int m_HudLayoutScreen[2] = {};
        void ReadHudLayout();
    public:
        // The game's HUD layout as its memory holds it (ReadHudLayout): with the render thread on, read on the game thread
        // when the HUD begins (NL_PresentationDomain) and handed over with that call, as the game moves on meanwhile.
        struct HudLayoutRead { bool ok = false; hud_layout::Layout layout{}; std::uint32_t index = 0; };
        static HudLayoutRead ReadHudLayoutMemory();
        void SetHudLayoutRead( const HudLayoutRead & read ) { m_HudLayoutRead = read; m_HudLayoutReadGiven = true; }
    private:
        HudLayoutRead m_HudLayoutRead; bool m_HudLayoutReadGiven = false;
        // The cockpit panels' rectangles as the HUD is drawn: the game moves elements whose layout position is off the
        // screen (16:9: the map at x -110, the time and gear past the right edge) back onto it and lines them up, so the
        // layout table's positions cut the wrong part. Each HUD batch's screen box goes to the panel of its corner (top
        // left damage, top right time and positions, bottom left map, bottom right gauges, the gear box in that corner);
        // the union of a flip replaces the layout's rectangle from the next flip, kept while a panel draws nothing.
        void MeasureHudPanels();
        float m_HudMeasure[hud_layout::PieceCount][4] = {}, m_HudMeasured[hud_layout::PieceCount][4] = {}, m_HudGearSize[2] = {};
        bool m_HudMeasureAny[hud_layout::PieceCount] = {}, m_HudMeasuredValid[hud_layout::PieceCount] = {};
        std::uint32_t m_HudMeasureFlip = ~0u;
        void EndDashFrame();
        // The car's own 3D needles (dash_gauges::kNeedles) are left out of the eye draws of a batch while the HUD gauge
        // covers their dial (drawn last flip, dial placed this or last frame): HideDashNeedles binds a filtered index
        // buffer for the eyes and returns its count, RestoreDashIndices puts the batch's own buffer back.
        double m_DashNeedleCentre[dash_gauges::GaugeCount][3] = {};
        double m_DashNeedleRadius[dash_gauges::GaugeCount] = {};               // half the dial square's diagonal: the needle stays within it
        std::uint32_t m_DashNeedleFlip[dash_gauges::GaugeCount] = {~0u, ~0u};
        std::vector<unsigned> m_DashNeedleOrder;                             // dash_gauges::kNeedles indices by u[0]
        std::vector<std::uint16_t> m_DashIndices;
        ComPtr<ID3D11Buffer> m_DashIndexBuffer;
        UINT m_DashIndexCapacity = 0;
        bool m_DashIndicesBound = false;
        std::uint64_t m_DashNeedlesHidden = 0;
        UINT HideDashNeedles( UINT count );
        void RestoreDashIndices();
        std::uint64_t m_TlDrawn = 0, m_TlOrtho = 0, m_TlInset = 0, m_TlNoCamera = 0, m_TlNoEye = 0;
        int m_TlDump = 0; // F5: 1 armed, 2 logging every batch/clear of the next frame (TL diagnostics)
        unsigned m_TlDumpLines = 0;
        void DumpTlBatch( const char * where );
        void DumpEnvCube(); bool m_DumpCubes = false; // [Dx11] VrDumpCubes: every snapshot frame's cubes, all mips (diagnostic)
        std::uint64_t m_TlNoContext = 0, m_TlNoEagl = 0, m_TlFrameFallback = 0, m_TlHud = 0; unsigned m_TlOrthoLogged = 0;
        // Main-camera pinhole from the observer: world TL is submitted after the program
        // returns, when the context camera may already be cleared.
        float m_FramePinhole[4]{}; bool m_FramePinholeValid = false;
        float m_FrameDepth[2]{}; bool m_FrameDepthValid = false; // main dc, e0
        // One-frame diagnostic: which camera each Main batch read at submission time.
        struct TlCameraRow { std::uint32_t eagl = 0; float projection[16]{}, viewport[4]{}; std::uint64_t batches = 0, indices = 0; };
        std::vector<TlCameraRow> m_TlCameraRows; int m_TlCameraTable = 0; // 0 idle, 1 collecting, 2 done
        void RecordTlCamera( UINT index_count );
        bool ReadGameCamera( GameCamera & out );
        bool TlPinhole( const GameCamera & camera, float pinhole[4] );
        bool DrawTlEyes( UINT index_count );
        // Red flash hunt (Consumer::takeFlash): per flip the FlashKeep blended batches drawn into the eyes that cover most of
        // the screen (sum of their triangles' screen areas over the game's screen), for the last FlashFlips flips; a flip the
        // consumer finds flashing red has them and its neighbours' logged (LogFlash).
        struct FlashBatch { float cover = 0, rhwMin = 0, rhwMax = 0, zMin = 0, zMax = 0; std::uint32_t verts = 0, tris = 0, texW = 0, texH = 0, tex = 0, src = 0, dst = 0, zfunc = 0, zwrite = 0, kind = 0, diffuse = 0, specular = 0; };
        static constexpr unsigned FlashKeep = 6, FlashFlips = 16;
        struct FlashFlip { std::uint64_t flip = ~0ull; unsigned count = 0, blended = 0; FlashBatch batches[FlashKeep]; };
        FlashFlip m_FlashFlips[FlashFlips];
        void NoteFlashBatch( UINT index_count, unsigned kind );
        void LogFlash( std::uint64_t flip );
        bool DrawFlatReflect( UINT index_count );
        void DrawTlHud( UINT index_count );
        std::uint64_t m_TlHudBatches = 0;
        void LogOrthoCamera( const GameCamera & camera );
        TlVertex m_HudTriangle[3]{}; unsigned m_HudCorner=0;
        nfs5material::SceneConstants m_CapturedConstants{}; bool m_DrawConstantsHeld = false; // m_DrawConstants holds m_CapturedConstants
        void CapturedIndex(std::uint16_t index);
        void CaptureHudIndex(std::uint16_t index);

        // Pipeline objects.
        ComPtr<ID3D11VertexShader> m_SceneVs;
        ComPtr<ID3D11PixelShader> m_ScenePs;
        ComPtr<ID3D11InputLayout> m_SceneLayout;
        ComPtr<ID3D11VertexShader> m_PresentVs;
        ComPtr<ID3D11PixelShader> m_PresentPs;
        ComPtr<ID3D11VertexShader> m_ClearVs;
        ComPtr<ID3D11PixelShader> m_ClearPs;
        ComPtr<ID3D11Buffer> m_DrawConstants;
        // Disabled zero constants preserve desktop output. A future guarded
        // source-camera pass supplies per-eye values; no XR is enabled here.
        ComPtr<ID3D11Buffer> m_EyeConstants; // desktop draws: all zero, bound at b1 between eye draws
        // Per-eye constants, uploaded only when they change (consecutive batches nearly always share them).
        ComPtr<ID3D11Buffer> m_EyeBuffers[2];
        vr_dx11::EyeConstants m_EyeCached[2] = {};
        bool m_EyeCachedValid[2] = {};
        // GPU busy time of the eye draws (diagnostic): every 60th flip a timestamp pair brackets each batch's eye
        // draws; the sum (read back a few flips later) excludes the GPU's idle waits for the game's CPU.
        std::vector<ComPtr<ID3D11Query>> m_BusyQueries; ComPtr<ID3D11Query> m_BusyDisjoint;
        unsigned m_BusyUsed = 0; bool m_BusySampling = false, m_BusyPending = false; std::uint64_t m_BusyFlip = 0;
        double m_BusySum = 0; unsigned m_BusyFrames = 0; std::uint64_t m_BusyBatches = 0;
        // Sampled GPU timestamp pairs by stage: 0 eye draws, 1 cube capture, 2 mirror eyes, 3 cube persist/mips,
        // 4 VR flip (consumer), 5 desktop resolve/present, 6 whole batches (Flush), 7 the whole sampled frame.
        std::vector<std::uint8_t> m_BusyTags; double m_BusyTagSum[8] = {}; int m_BusyFrameMark = -1;
        int BusyMark(); void BusyDone( int mark, unsigned tag );
        // Deferred eye and cube draws ([Dx11] VrDeferEyes): switching render targets 3-4 times for each of the
        // game's ~1000 batches cost the GPU more than the pixels at headset resolution. Batches record their draw
        // (state objects, textures, constants) and are replayed per target: all into the left eye, all into the
        // right, then the reflection cube. Replayed at the flip, and early before anything that would change what a
        // record refers to (ring wrap, texture update or free, a batch with needles hidden from its own indices).
        struct DeferredDraw
        {
            UINT count, start; INT base;
            ID3D11BlendState * blend; ID3D11DepthStencilState * depth; ID3D11RasterizerState * raster; UINT stencilRef;
            ID3D11ShaderResourceView * views[2]; ID3D11SamplerState * samplers[2];
            UINT drawSlot, eyeSlot[2]; bool env;
            std::uint8_t face; // cube passes: 1 + the only face it goes into (0: all)
            std::uint32_t ordinal = 0; // dumped frames with the test switch `samples`: its number in the frame, its pixels are counted
            int trace = -1; UINT traceSlot[2][2] = {}; // shadow trace (test): its row, the eye blocks with other pulls
        };
        bool m_ConfigDeferEyes = true, m_DeferReady = false;
        ComPtr<ID3D11DeviceContext1> m_Context1;
        std::vector<DeferredDraw> m_EyeQueue, m_CubeQueue;
        std::vector<std::uint8_t> m_DrawBlocks, m_EyeBlocks; // 256-byte constant blocks
        ComPtr<ID3D11Buffer> m_DrawBlockBuffer, m_EyeBlockBuffer; UINT m_DrawBlockCapacity = 0, m_EyeBlockCapacity = 0;
        nfs5_live::Consumer::TlEye m_DeferEyes[2] = {}; bool m_DeferEyesValid = false;
        bool m_EnvCleared = false; // this flip's cube cleared (at its first replay)
        UINT PushBlock( std::vector<std::uint8_t> & blocks, const void * data, std::size_t bytes );
        float BatchNudge( float dc, float e0 ) const;
        bool DeferInit();
        void ReplayDeferred();
        void BusyFlip();
        // CPU time per stage (diagnostic, logged per frame every 600 flips): flush, eye draws, mirror glass,
        // dash gauges, needle filter, HUD layer, pipeline state.
        std::int64_t m_Prof[10] = {}; std::uint64_t m_ProfFlips = 0;
        bool m_ConfigProfile = false; // [Dx11] VrProfile
        struct ProfScope { std::int64_t & sum; bool on; LARGE_INTEGER t0{}; ProfScope( std::int64_t & s, bool enabled ) : sum( s ), on( enabled ) { if (on) ::QueryPerformanceCounter( &t0 ); } ~ProfScope() { if (!on) return; LARGE_INTEGER t1; ::QueryPerformanceCounter( &t1 ); sum += t1.QuadPart - t0.QuadPart; } };
        // Batches are appended to ring vertex/index buffers (map no-overwrite, discard only on wrap): a discard
        // per batch cost ~2.9 ms of CPU per frame in buffer renaming. Draws use the batch's start/base.
        UINT m_VertexRing = 0, m_IndexRing = 0, m_BatchStartIndex = 0, m_BatchBaseVertex = 0;
        // Stereo car mirror ([Dx11] VrStereoMirror): the mirror pass, rebuilt in Main source space, reflected across the
        // tracked glass and drawn from each eye through the glass into that eye's glass texture (Consumer::mirrorEye).
        bool m_ConfigStereoMirror = true, m_MirrorCamValid = false, m_MirrorDepthWritten = false, m_MirrorCaptureOnly = false; // capture only: the observer's reflection side passes
        float m_MirrorCam[18] = {};
        unsigned long long m_MirrorNeedFlip[2] = {~0ull, ~0ull}; // see g_MirrorNeed (driver.cpp)
        double m_MirrorNeed[2] = {};
        float m_MirrorZoom = 2.5f; // [Dx11] VrMirrorZoom: convex mirror field widening (1 = flat)
        // The mirror plane, fixed to the car: its normal in the glass frame (along the glass x, y, normal), taken
        // once per sighting of the glass or recentre, and the head-to-glass distance then (convex focal length).
        bool m_MirrorPlaneLocked = false; double m_MirrorPlane[3] = {}, m_MirrorHeadDistance = 0.5; std::uint64_t m_MirrorSeenFlip = 0; unsigned m_MirrorLockLogs = 0; std::uint64_t m_MirrorLockRefused = 0;
        ComPtr<ID3D11Buffer> m_MirrorW;
        ComPtr<ID3D11Buffer> m_MirrorBuffers[2];
        ComPtr<ID3D11RasterizerState> m_MirrorRaster;
        ID3D11RasterizerState * m_RasterApplied = nullptr;
        std::uint64_t m_MirrorBatches = 0, m_MirrorFrames = 0;
        void DrawMirrorEyes( UINT index_count );
        // Dynamic car reflections ([Dx11] VrDynamicReflections): every Main and mirror pass batch also goes into a cube
        // around the player's car (world axes, CubeGS); the next frame's env passes (m_EnvMap textures) look it up
        // along each eye's real reflection. Two cubes: one written this flip, the other (last flip's) read.
        struct EnvCube { ComPtr<ID3D11Texture2D> color, depth; ComPtr<ID3D11RenderTargetView> rtv; ComPtr<ID3D11DepthStencilView> dsv; ComPtr<ID3D11ShaderResourceView> srv;
            ComPtr<ID3D11RenderTargetView> faceRtv[6]; ComPtr<ID3D11DepthStencilView> faceDsv[6]; // one face each (cleared alone, VrReflectionFaces)
            ComPtr<ID3D11ShaderResourceView> depthSrv; }; // the depth as distances for ReflectPS (the side cube: SideDistance)
        struct ReflectConstants { float k[3][4]; float world[3][4]; float reflect[4]; float sky[4]; float car[3][4]; float params[4]; float side[4]; float faces[6][4]; float eye[4]; float carInfo[4]; float cars[64][4]; float faceCars[96][4]; };
        bool m_ConfigDynReflect = true, m_EnvCaptureValid = false, m_EnvCaptured = false, m_EnvReady = false, m_EnvFailed = false, m_EnvMirrorDepthWritten = false;
        UINT m_EnvSize = 256; float m_EnvNear = 0.15f, m_EnvFar = 10000.0f, m_EnvMix = 1.0f, m_EnvBlur = 1.0f; // VrReflectionBlur: mip bias
        // VrReflectionSmooth: cosine of the largest angle between normals averaged at a shared corner (1 = off); counts.
        float m_EnvSmoothCos = 0.0f; std::uint64_t m_EnvSmoothVerts = 0, m_EnvSmoothShared = 0, m_EnvSmoothMoved = 0;
        std::vector<std::uint32_t> m_SmoothOrder, m_SmoothSlots, m_SmoothGroup, m_SmoothStart; std::vector<float> m_SmoothUv;
        // SmoothEnvNormals' groups (2..32 corners at one point) per batch shape (vertex count and indices): members, group ends.
        struct SmoothGroups { std::uint32_t count = 0; std::vector<std::uint32_t> members, ends; };
        std::unordered_map<std::uint64_t, SmoothGroups> m_SmoothCache; std::uint64_t m_SmoothCacheHits = 0;
        bool m_MirrorDumped = false, m_MirrorDumpLog = false; // NFS5_TEST_MIRROR_DUMP (PageFlip)
        float m_SideMirrorStereo = 1.0f, m_SideMirrorZoom = 2.5f; // VrSideMirrorStereo, VrSideMirrorZoom (1 flat)
        double m_SideHeadDistance[2] = {}; std::uint64_t m_SideSeenFlip[2] = {};
        bool m_MirrorStereoKeys[2] = {};
        std::uint64_t m_DomeBatches[6] = {}; // sky dome batches: main, real mirror, left, right, up, rear
        void SmoothEnvNormals();
        void PreferPerformanceCores();
        // Hybrid CPUs: the efficiency class of each logical processor (by number), the highest class, and the flips whose
        // game thread ran on a slower class (sampled once per flip). [Dx11] VrPerformanceCores=0 leaves scheduling alone.
        bool m_ConfigPerformanceCores = true, m_CoresChecked = false; std::vector<unsigned char> m_CoreClass; unsigned char m_TopCoreClass = 0;
        std::uint64_t m_FlipsSlowCore = 0, m_FlipsCoreSampled = 0;
        void TraceFrame();
        FILE * m_TraceFile = nullptr; unsigned m_TraceLeft = 0; bool m_TraceChecked = false;
        std::uint64_t m_TraceBatches = 0, m_TraceBatches0 = 0, m_TraceCycles0 = 0, m_TraceSide0 = 0, m_TraceEnvSide0 = 0, m_TraceMirror0 = 0, m_TraceTsc0 = 0;
        // Frames paced by the headset (see HeadsetPaced, PresentFront): the desktop picture then never waits or sleeps.
        bool HeadsetPaced();
        unsigned long long m_XrWaitedSeen = 0; std::int64_t m_XrWaitedQpc = 0, m_DesktopPresentQpc = 0, m_PresentFrequency = 0;
        std::uint64_t m_PresentsHeld = 0, m_PresentsShown = 0, m_PresentsOccluded = 0; double m_PresentBlockMs = 0;
        std::int64_t m_TraceIdle0 = 0, m_TraceQpc0 = 0, m_TraceLast = 0, m_TraceXrTicks = 0, m_TraceReplayTicks = 0, m_TraceFlushTicks = 0, m_TraceFlipTicks = 0; unsigned m_TraceWraps = 0, m_TraceReplays = 0;
        // Hitch log: a flip interval well above the running average is logged with what this driver did in it.
        LARGE_INTEGER m_HitchLastFlip = {}, m_HitchFlipStart = {}; double m_HitchAverage = 0, m_HitchFlipWork = 0, m_HitchTexMs = 0;
        unsigned m_HitchTexUploads = 0, m_HitchTexAllocs = 0, m_HitchReplays = 0, m_HitchLogged = 0; std::uint64_t m_HitchTexBytes = 0;
        double m_HitchSyncMs = 0, m_HitchEyeMs = 0; unsigned m_HitchSyncs = 0;
        // Small game frame reads (the 4x4 sun glare test, every frame) without waiting for the GPU: each read queues
        // a copy and gets the newest earlier copy that has finished (VrAsyncFrameReads).
        struct AsyncRead { ComPtr<ID3D11Texture2D> texture; DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN; int width = 0, height = 0; std::uint64_t serial = 0; bool pending = false; };
        AsyncRead m_AsyncReads[4]; std::uint64_t m_AsyncSerial = 0, m_AsyncServed = 0, m_AsyncFallbacks = 0; std::vector<std::uint8_t> m_AsyncLast; int m_AsyncLastWidth = 0, m_AsyncLastHeight = 0;
        bool m_ConfigAsyncReads = true;
        bool ReadRectAsync( ID3D11Texture2D * source, const D3D11_BOX & box, int width, int height, std::uint8_t * out, std::size_t pixel );
        std::uint64_t m_FrameLocks = 0, m_FrameReads = 0, m_FrameReadFlips = 0, m_FrameReadLastFlip = 0; double m_FrameReadMax = 0; // game reads of the frame (GPU waits)
        struct HitchClock { double & ms; LARGE_INTEGER t0; explicit HitchClock( double & m ) : ms( m ) { ::QueryPerformanceCounter( &t0 ); }
            ~HitchClock() { LARGE_INTEGER t1, f; ::QueryPerformanceCounter( &t1 ); ::QueryPerformanceFrequency( &f ); ms += double( t1.QuadPart - t0.QuadPart ) * 1000.0 / double( f.QuadPart ); } };
        unsigned m_SnapshotFrames = 1, m_SnapshotLeft = 0; // [Dx11] VrSnapshotFrames: F5 saves this many consecutive frames
        bool m_EnvSideActive = false, m_EnvBoxLogged = false;
        // The side cube: mirror-type passes (the real mirror, left, right, up) built over a cycle of 3 flips, then
        // read whole while the next is built. Nothing is kept or faded from one picture to the next.
        EnvCube m_SideCubes[2]; unsigned m_SideCurrent = 0; bool m_SideCaptured = false, m_SideCleared = false, m_SideReady = false;
        EnvCube m_SideFreeCubes[2]; // the side cube without the opponents (CubeFreeGS, face passes only), alongside m_SideCubes
        // The opponents (NativeSetEnvCapture, valid & 8): where each is now, and where each was when a face was taken.
        static constexpr int MaxEnvCars = 16; int m_EnvCarCount = 0; float m_EnvCarAbs[16][3] = {};
        float m_FaceCarsNew[6][16][3] = {}, m_FaceCars[6][16][3] = {}; int m_FaceCarCountNew[6] = {}, m_FaceCarCount[6] = {};
        // Passes in the cube being built (1 real mirror, 2 left, 4 right, 8 up, 16 rear), the current pass, whether it is captured.
        unsigned m_SideKinds = 0, m_MirrorKind = 0; bool m_MirrorCapture = true; std::uint64_t m_SideDoneFlip = 0;
        std::vector<DeferredDraw> m_SideQueue;
        float m_EnvCapture[3][4] = {}; // Main source -> capture space (world axes, origin at the car)
        // The side cube is built over several flips while the car moves: every pass goes in about the car's place at the
        // cube's first pass (its anchor), and the shaders read the ground in it from where the car is now (SideShift).
        float m_EnvCarPos[3] = {}, m_SideAnchor[2][3] = {}, m_EnvGroundHeight = 0.0f; bool m_SideAnchored = false;
        ReflectConstants m_ReflectOnData{};
        void SideShift();
        // [Dx11] VrReflectionFaces: the side and sky cubes as real cube maps, face by face. The observer's face passes
        // (bit 0x400) each look along one world axis from the car's centre, square and a little wider than the face; a
        // face pass clears and draws only its own face of the cubes being built (CubeGS, g_CubeFace) and that face goes
        // over to the cubes being read at the flip (CommitFaces), with the place it was taken from (its pass camera):
        // the shaders read each face from there (g_EnvFaceShift). Nothing else goes into these cubes while the face
        // passes run: not the real mirror (a strip every other frame), not Main's sky (the live cube holds Main's view).
        int m_EnvSources = 0; // [Dx11] VrReflectionSources: reflections show where they come from (1) or where their rays start (2; ReflectPS)
        bool m_EnvOrigin = true; // [Dx11] VrReflectionOrigin: reflected rays start at the surface, not the car's centre
        int m_EnvShiftMode = 2; // [Dx11] VrReflectionShift: the side cube read from where the car is now: 0 not, 1 the road plane, 2 by its depth
        bool m_ConfigFaces = false, m_FacesOn = false; unsigned m_MirrorFace = 0, m_FacesDrawn = 0, m_FacesRead = 0;
        std::uint64_t m_FaceFlip = 0, m_FacePasses = 0, m_FaceBatches[6] = {};
        float m_FaceAnchorNew[6][3] = {}, m_FaceAnchor[6][3] = {};
        ComPtr<ID3D11Buffer> m_CubeFaceBuffers[7]; // g_CubeFace 0..6
        ComPtr<ID3D11SamplerState> m_EnvPointSampler; // the side cube's depth (s3)
        void EnvViews( ID3D11ShaderResourceView * views[7] ) const; // t2..t8: live, side, sky, side depth, live depth, cars-free side, its depth
        void BeginFace( unsigned face );
        void CommitFaces();
        float m_SkyColor[4] = {}; // the last full colour clear: the sky wherever the game draws no dome
        EnvCube m_EnvCubes[2]; unsigned m_EnvCurrent = 0; std::uint64_t m_EnvFlip = ~0ull;
        // The game's sky: the background batches of every pass (Main, the mirror and the side passes, which draw it
        // since the observer turns it on there) in a cube of their own, built over a round of side passes like the
        // side cube and then read. The scenery cubes keep no sky, so one pass's sky never covers another's scenery.
        EnvCube m_SkyCubes[2]; UINT m_SkySize = 128; unsigned m_SkyCurrent = 0; bool m_SkyCleared = false, m_SkyReady = false;
        std::uint64_t m_SkyDoneFlip = 0; std::vector<DeferredDraw> m_SkyQueue;
        void EndSkyCycle();
        ComPtr<ID3D11GeometryShader> m_CubeGs, m_CubeFreeGs; // CubeGS; the same without the opponents (CUBE_FREE)
        ComPtr<ID3D11PixelShader> m_ReflectPs;
        ComPtr<ID3D11Buffer> m_ReflectOn, m_ReflectOff, m_CubeBuffer, m_EnvDrawConstants, m_FlatEyeBuffer;
        bool m_FlatReflect = false, m_PresentationHud = false; // flat game with dynamic reflections (observer, [Preview] Mode=3); a HUD program is drawing
        // Env pass u, v are normals from the batch's own triangles, the sign of z in u's lowest bit (EnvGeometryNormals);
        // m_EnvK: live view normal = K * env view normal (rows, as the shaders' g_EnvK).
        bool m_EnvSigned = false; float m_EnvK[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}; std::vector<float> m_GeometryNormals;
        void EnvGeometryNormals();
        std::uint64_t m_FlatEnvDraws = 0, m_FlatCaptures = 0;
        float m_MainFogColor[4] = {}; bool m_MainFogValid = false; // mirror passes fog to the mirror's own (dark) colour
        ComPtr<ID3D11SamplerState> m_EnvSampler;
        std::unordered_map<std::uint64_t, ComPtr<ID3D11BlendState>> m_CaptureBlends;
        std::uint64_t m_BlendKey = 0; ID3D11BlendState * m_BlendApplied = nullptr;
        std::uint64_t m_EnvFrames = 0, m_EnvUsed = 0, m_EnvDraws = 0, m_EnvMaps = 0, m_EnvSideBatches = 0;
        bool EnsureEnvCubes();
        bool BeginEnvFrame();
        void CaptureEnv( UINT index_count, UINT start, const float source[4], bool depthValid, const float depth[2], const float fromSource[3][4], bool background, bool decalLike, float nudge, bool side );
        void CaptureMirrorEnv( UINT index_count );
        void DetectEnvMap( Texture * texture, const std::uint8_t * level0, std::size_t pitch );
        void EndSideCycle();
        ID3D11DepthStencilState * ReversedDepthState();
        // The headlight beam pass (453CA0) and the depth state it gets in the eyes and the cubes: tested, never written.
        bool BeamBatch( float dc, float e0 ) const;
        ID3D11DepthStencilState * NoDepthWrite( ID3D11DepthStencilState * state );
        std::unordered_map<ID3D11DepthStencilState *, ComPtr<ID3D11DepthStencilState>> m_NoDepthWrite;
        int m_ConfigDesktopWorld = -1;
        unsigned m_DesktopView = 0; // [Dx11] VrDesktopView / F10: desktop window shows 0 the game, 1 the left eye, 2 the right eye
        bool m_DesktopViewKey = false; // [Dx11] VrDesktopWorld: -1 auto (off with a headset), 0 off, 1 on
        ComPtr<ID3D11Buffer> m_PresentConstants;
        ComPtr<ID3D11Buffer> m_ClearConstants;
        ComPtr<ID3D11Buffer> m_VertexBuffer;
        ComPtr<ID3D11Buffer> m_IndexBuffer;
        ComPtr<ID3D11SamplerState> m_PresentSampler;
        ComPtr<ID3D11SamplerState> m_PointSampler;
        ComPtr<ID3D11BlendState> m_OpaqueBlend;
        ComPtr<ID3D11RasterizerState> m_PlainRaster;
        ComPtr<ID3D11DepthStencilState> m_ClearDepth;
        ComPtr<ID3D11DepthStencilState> m_ClearColorOnly;
        std::unordered_map<std::uint64_t, ComPtr<ID3D11SamplerState>> m_Samplers;
        std::unordered_map<std::uint64_t, ComPtr<ID3D11BlendState>> m_Blends;
        std::unordered_map<std::uint64_t, ComPtr<ID3D11DepthStencilState>> m_DepthStates;
        // Eye draws use reversed depth (Consumer::reversedDepth): the applied state with mirrored compares.
        std::unordered_map<std::uint64_t, ComPtr<ID3D11DepthStencilState>> m_DepthStatesReversed;
        std::uint64_t m_DepthKey = 0;
        ID3D11DepthStencilState * m_DepthApplied = nullptr;
        UINT m_StencilRefApplied = 0;
        std::unordered_map<std::uint64_t, ComPtr<ID3D11RasterizerState>> m_Rasters;

        // Batch of converted vertices and 16 bit indices.
        std::vector<TlVertex, UninitAllocator<TlVertex>> m_BatchVertices;
        std::vector<std::uint16_t, UninitAllocator<std::uint16_t>> m_BatchIndices;
        // The state cache entries the last batch used (map nodes stay put): most batches repeat their predecessor's.
        std::uint64_t m_LastBlendKey = 0, m_LastDepthKey = 0, m_LastRasterKey = 0, m_LastReversedKey = 0, m_LastSamplerKey[MAX_STAGES] = {};
        ComPtr<ID3D11BlendState> * m_LastBlend = nullptr; ComPtr<ID3D11DepthStencilState> * m_LastDepth = nullptr, * m_LastReversed = nullptr;
        ComPtr<ID3D11RasterizerState> * m_LastRaster = nullptr; ComPtr<ID3D11SamplerState> * m_LastSampler[MAX_STAGES] = {};
        Primitive m_BatchPrimitive = Primitive::NONE;

        // THRASH and D3D7 state.
        D3D7State m_D3D;
        DWORD m_ObservationThread = 0;
        std::array<Texture *, MAX_STAGES> m_Bound = {};
        std::unordered_map<std::uint32_t, std::array<std::uint32_t, STATE_SLOTS>> m_StateStore;
        std::uint32_t m_BackgroundColor = 0;
        float m_ClearDepthValue = 1.0f;
        float m_DepthBias = 0.0f;
        bool m_WhiteDiffuse = false;
        bool m_TwoUvSets = false;
        bool m_FogTableActive = false;
        std::array<std::uint8_t, 256> m_FogTable = {};
        bool m_WaitVblank = true;
        float m_Brightness = 1.0f;
        D3D11_RECT m_Clip = {};
        int m_SelectedWindow = 0;

        // Lock emulation.
        std::vector<std::uint8_t> m_LockSnapshot;
        std::vector<std::uint8_t> m_LockPixels;
        void * m_LockMapped = nullptr;
        std::uint32_t m_LockMappedPitch = 0;

        // Color depth the game sees through locks and rectangle copies, 16 is RGB565 like
        // dx7z in 16 bit modes, the software movie player needs it.
        int m_FrameBits = 32;
        LockInfo m_Lock = {};
        LockInfo m_FrameInfo = {};
        bool m_Locked = false;
        bool m_LockFront = false;

        // Display information.
        AboutBlock m_About = {};
        std::vector<ModeRecord> m_Modes;
        std::array<std::int32_t, 16> m_FormatFlags = {};
        std::array<std::int32_t, 4> m_PaletteFlags = {};
        std::array<std::uint32_t, 8> m_Callbacks = {};
        std::string m_LogPath;

        std::vector<std::unique_ptr<Texture>> m_Textures;

        Driver() = default;

        void LoadConfig();

        void MakeDpiAware();

        void ReleaseFrame();

        void ReleaseAll();

        // Returns 'true' when the frame matches the game resolution and is single sampled.
        [[nodiscard]] bool IsDirect() const
        {
            return m_RenderWidth == m_Width && m_RenderHeight == m_Height && m_Samples == 1 && !IsFrontSelected();
        }

        void ComputeRenderSize();

        void ResolveFrame();

        // Scales the frame or the front buffer down into 'm_GameFrame'.
        void DownsampleFrame(
            bool front
        );

        // Shows the front buffer.
        void PresentFront();

        [[nodiscard]] bool IsFrontSelected() const
        {
            return m_SelectedWindow == 1;
        }

        void Blit(
            ID3D11ShaderResourceView * source,
            ID3D11RenderTargetView * target,
            int target_width,
            int target_height,
            const float * destination_rect,
            const float * source_rect,
            float brightness,
            ID3D11SamplerState * sampler
        );

        [[nodiscard]] D3D11_RECT ScaledClip() const;

        bool CreateDevice();

        bool CreateShaders();

        bool CreateSwapChain();

        bool CreateFrame(
            int width,
            int height
        );

        void BuildModeList();

        void FitWindow(bool updateSize = true);

        // Exclusive fullscreen at the desktop resolution, also called to return after alt tab.
        void EnterFullscreen();

        // Watches activation of the game window for alt tab.
        void SubclassWindow();

        void RestoreWindowProc();

        // The game window code calls 'SetForegroundWindow' on 'WM_PAINT', after input errors and
        // in its message loop, which pulls it back in front right after Alt+Tab.
        void PatchFocusImports();

        void RestoreImports();

        void PatchMouseImports();

        desktop_aspect::Rect ContentRect() const;

        desktop_aspect::Rect PointerRect() const;

        static BOOL WINAPI ScreenToClientFilter(HWND window, POINT * point);

        static BOOL WINAPI ClientToScreenFilter(HWND window, POINT * point);

        static BOOL WINAPI SetForegroundWindowFilter(
            HWND window
        );

        static HWND WINAPI SetActiveWindowFilter(
            HWND window
        );

        static LRESULT CALLBACK WindowProc(
            HWND window,
            UINT message,
            WPARAM wparam,
            LPARAM lparam
        );

        bool ApplyPipeline();

        bool ValidHandle(std::uintptr_t handle) const;

        ID3D11SamplerState * GetSampler(
            int stage
        );

        void Flush();

        void BeginDiagnosticBatch();

        void BeginBatch(
            Primitive primitive,
            std::size_t vertices,
            std::size_t indices
        );

        void PushVertex(
            const std::uint8_t * source
        );

        void SetTextureStageMode(
            int stage,
            std::uint32_t mode
        );

        void StoreState(
            std::uint32_t id,
            std::uint32_t value
        );

    public:

        Driver( const Driver & ) = delete;
        Driver & operator=( const Driver & ) = delete;

        static Driver & GetInstance();

        // CPU-only observation on the naturally established render thread.
        bool ObserveCPU(nfw_backend::Snapshot & out) const;
        std::uint32_t NativeConfigure(const nfs5_live::Config&);
        std::uint32_t NativeLocate(nfs5_live::Owner&);
        std::uint32_t NativeRecenter();
        std::uint32_t NativeStopXR();
        std::uint32_t NativeSnapshot();
        std::uint32_t NativePresentation(std::uint32_t,std::uint64_t);
        std::uint32_t NativeBegin(const nfs5_live::Owner&);
        std::uint32_t NativeBind(const nfs5_live::Owner&);
        std::uint32_t NativeAppend(const nfs5_live::Command&);
        std::uint32_t NativeEnd(const nfs5_live::Owner&);
        std::uint32_t NativeAbort(std::uint64_t,std::uint64_t);
        nfs5_live::Counters NativeCounters() const;
        std::uint32_t NativeSetTlCamera( const float * pinhole, std::uint32_t valid );
        std::uint32_t NativeCameraHead( float * out, std::uint32_t count );
        std::uint32_t NativeCameraCommit();
        std::uint32_t NativeCameraUsed( std::uint32_t serial );
        std::uint32_t NativeSetHudRacing( std::uint32_t racing );
        std::uint32_t NativeSetHudObstacles( const float * rects, std::uint32_t count ) { m_LiveNative.setHudObstacles( rects, count & 0xFF, (count & 0x100) != 0 ); return nfs5_live::Ok; }
        std::uint32_t NativeSetTest( std::uint32_t key, std::uint32_t value ) { if (key == 1) m_TestFog = static_cast<int>(value); else if (key == 2) m_TestSkip[0] = value; else if (key == 3) m_TestSkip[1] = value; else if (key == 4) m_TestDecal = static_cast<int>(value); else if (key == 5) m_TestNudge = float( value ) * 0.01f; else if (key == 6) m_TestNudgeAll = value != 0; else if (key == 8) m_ShadowLiftM = float( value ) * 0.001f; else if (key == 9) m_ShadowPaint = value != 0; else if (key == 10) m_ShadowSplit = value != 0; else if (key == 11) m_TestScreen = value; else if (key == 13) m_TestSamples = value != 0; else if (key == 12) m_LiveNative.setHudAvoid( value != 0 ); else if (key == 7) { m_ShadowTrace = value != 0; if (!m_ShadowTrace) ShadowTraceWrite( true ); } return 0; }
        // Shadow trace (test key 7): every black blended batch (car shadows) of every frame counted by the GPU in both
        // eyes: samples drawn, samples it covers with no depth test, samples drawn with a pull of 10 and of 40 of the
        // game's z steps. One row each in VRLogs\\shadow_trace.csv (tools/shadow_flicker.py reads it).
        struct ShadowRow { std::uint64_t flip; unsigned order, vertices; float nearM, farM, steps, box[4]; unsigned alpha[2]; float pull; std::size_t queued; bool split, lost; DeferredDraw draw; std::vector<std::uint8_t> blocks[2]; /* kept: the frame's later pieces count it again */ ComPtr<ID3D11Query> query[2][4]; };
        std::vector<ShadowRow> m_ShadowRows; std::vector<ComPtr<ID3D11Query>> m_ShadowFree; bool m_ShadowTrace = false; unsigned m_ShadowOrder = 0; std::uint64_t m_ShadowFlip = ~0ull;
        std::FILE * m_ShadowFile = nullptr; ComPtr<ID3D11BlendState> m_ShadowNoColour; ComPtr<ID3D11DepthStencilState> m_ShadowNoDepth;
        int ShadowTraceBatch( UINT index_count, float nudge );
        float ShadowLift( const float pinhole[4], float lift ) const; // 0: no car shadow; else the pull for `lift` metres
        std::uint32_t m_TestScreen = 0; void SaveScreen(); // test key 11: the game's own picture (menus, flat game) once to VRLogs\screen_<value>.rgba
        bool m_ShadowSplit = false; // test key 10: the left eye without the shadow lift, the right one with it, in one frame
        bool m_ShadowPaint = false; ComPtr<ID3D11BlendState> m_ShadowTint; // test key 9: traced batches tinted where they lie (darkest red, fading ones blue, the rest green)
        float m_ShadowLiftM = 0.10f; // [Dx11] VrShadowLift (centimetres, 0: as the game's steps alone); test key 8 (millimetres)
        void ShadowTraceDraw( const DeferredDraw & d, unsigned eye );
        void ShadowTraceWrapped();
        void ShadowTraceWrite( bool all );
        bool m_TestNudgeAll = false; // key 6: 1 = the decal offset read over all vertices of a batch, unused ones too (as before 2026-12-15)
        float m_TestNudge = 1.0f; // key 5 (percent): the game's own decal offsets (car shadows, lights, road marks) times this in the eyes
        int m_TestDecal = 0; // key 4: 1 = no pull for the blended, offset-less batches of the eyes (decalLike), 2 = all of them pulled (two-pass scenery too)
        // The last eye batch with a decal's states, to be looked at when the next batch comes (DrawTlEyes): its place in
        // the queue, its constant blocks, its triangles (x, y, rhw of each vertex).
        struct DecalTwin { bool valid = false; std::size_t queued = 0; UINT indices = 0; const void * texture = nullptr; UINT slot[2] = {}; std::vector<float> points; } m_DecalTwin;
        std::uint64_t m_DecalPulled = 0, m_DecalTwins = 0; // batches with a decal's states / of those, first passes of two-pass scenery (no pull)
        int m_TestFog = 0; // test switch (NL_SetTest key 1): 1 = no fog, 2 = fog over the depth value (as before 2026-12-15)
        std::uint32_t m_FogSeen[4] = {0xFFFFFFFFu, 0, 0, 0}, m_FogLogged = 0; // the fog last logged (mode, density, colour, table)
        bool m_TestSamples = false; ComPtr<ID3D11Query> m_SamplesQuery; // key 13: a dumped frame's eye batches log how many samples of each they drew
        std::uint32_t m_TestSkip[2] = {0, 0}, m_TestEyeOrdinal = 0; // keys 2, 3: the eye batches from..to (counted from 1 each frame) stay out of the eyes
        // The lens flare reads the 4x4 block at the sun from the game's own frame (NL_SetSunRect): batches drawn into the eyes
        // skip that frame (VrDesktopWorld auto), so the ones over the block are drawn into it too, clipped to it.
        std::uint32_t NativeSetSunRect( int x, int y, bool valid );
        void DrawSunBlock( UINT indices );
        int m_SunBlock[4] = {}; bool m_SunBlockValid = false, m_SunBlockUsed = false; std::uint64_t m_SunBlockDraws = 0, m_SunBlockFrames = 0; std::int64_t m_SunBlockTicks = 0;
        std::uint32_t NativeSetMirrorShape( const float * shape, std::uint32_t count );
        float m_GlassShape[28] = {}, m_GlassMesh[nfs5_live::Consumer::MirrorMeshMax * 15] = {}; std::uint32_t m_GlassShapeCount = 0, m_GlassMeshCount = 0; bool m_GlassShapeValid = false, m_GlassMasked = false; // NL_SetMirrorShape, this frame
        // Side mirrors (NL_SetSideMirror, this frame; their passes come with NL_SetMirrorCamera bit 0x100 / 0x200): glass corners
        // in Main source space (pulled 0.5% toward the camera) per side; m_MirrorSide: 1/2 during such a pass.
        float m_SideGlass[2][12] = {}, m_SideNormal[2][3] = {}; bool m_SideGlassValid[2] = {}; unsigned m_MirrorSide = 0; std::uint64_t m_SideMirrorBatches = 0, m_SideMirrorPasses = 0;
        std::uint32_t NativeSetSideMirror( std::uint32_t side, const float * data, std::uint32_t count );
        std::uint32_t NativeSetPreviewHead( const float * head );
        std::uint32_t NativeXrBegin();
        std::uint32_t NativeSetMirrorQuad( const float * corners, std::uint32_t valid );
        std::uint32_t NativeSetMirrorHold( const float * corners, std::uint32_t valid );
        std::uint32_t NativeSetDashDials( const float * data, std::uint32_t count );
        std::uint32_t NativeSetSideMask( std::uint32_t side, const unsigned char * mask, std::uint32_t bytes );
        std::uint32_t NativeController( float * out, std::uint32_t count, char * profile, std::uint32_t profileBytes );
        std::uint32_t NativeSetMirrorRect( const float * rect, std::uint32_t valid );
        std::uint32_t NativeSetMirrorCamera( const float * camera, std::uint32_t valid );
        std::uint32_t NativeSetEnvCapture( const float * data, std::uint32_t valid );
        // Milliseconds of the last PageFlip stages: flush, capture boundary, live eyes, resolve, present.
        static constexpr unsigned FlipStages = 5;
        void LastFlipStages(double (&ms)[FlipStages]) const;
        std::size_t FramePixelBytes() const { return m_FrameBits == 16 ? 2 : 4; } // a ReadRect pixel
        // Test (NFS5_FRAME_TRACE=<frames>): a line per flip into frame_trace.csv next to the log, the render thread's frame
        // (busy, idle waiting for the game, in xrWaitFrame, blocked elsewhere) against the game thread's (from the export).
        struct FrontFrame { std::int64_t xrBeginDone = 0, flipPosted = 0, syncTicks = 0, mainBegin = 0, mainEnd = 0; std::uint64_t gameCycles = 0; };
        void SetFrontFrame( const FrontFrame & frame ) { m_FrontFrame = frame; }
        FrontFrame m_FrontFrame, m_TraceFront;
        bool ObserveTexture(std::uint32_t handle,nfw_backend::Texture & out) const;
        bool RetainTexture(std::uint32_t,std::uint64_t,std::uint64_t,nfw_backend::Texture &);

        void Log(
            const char * format,
            ...
        );

        // Call trace for diagnosing.
        void Trace(
            const char * format,
            ...
        );

        // THRASH entry points.
        AboutBlock * About();

        int Init();

        int Is();

        int SelectDisplay(
            int display
        );

        int SetVideoMode(
            int mode,
            int buffers,
            int depth
        );

        int Restore();

        int Window(
            int window
        );

        void ClearWindow();

        int Clip(
            int x0,
            int y0,
            int x1,
            int y1
        );

        int FlushWindow();

        void PageFlip();

        int Sync(
            int mode
        );

        LockInfo * LockWindow();

        int UnlockWindow(
            LockInfo * lock
        );

        int ReadRect(
            int x,
            int y,
            int width,
            int height,
            void * out,
            bool exact = false // the frame as it is now, not an earlier copy (the lens flare's reference block)
        );

        int WriteRect(
            int x,
            int y,
            int width,
            int height,
            const void * in
        );

        Texture * TextureAlloc(
            int width,
            int height,
            int format,
            int palette_format,
            int mips
        );

        int TextureUpdate(
            Texture * texture,
            const void * pixels,
            const std::uint32_t * palette
        );

        int TextureFree(
            Texture * texture
        );

        int TextureReset();

        int SetTexture(
            std::uintptr_t handle
        );

        std::intptr_t SetState(
            std::uint32_t id,
            std::uintptr_t value
        );

        std::intptr_t GetState(
            std::uint32_t id
        );

        void DrawTriangles(
            const std::uint8_t * vertices,
            const int * indices,
            int count,
            int stride_indices
        );

        // Single triangle or quad from separate vertex pointers, 'drawtri' and 'drawquad'.
        void DrawPolygon(
            const std::uint8_t * const * corners,
            int count
        );

        void DrawQuads(
            const std::uint8_t * vertices,
            const int * indices,
            int count
        );

        void DrawStrip(
            const std::uint8_t * vertices,
            const int * indices,
            int triangles,
            bool fan
        );

        void DrawLines(
            const std::uint8_t * vertices,
            const int * indices,
            int count,
            bool strip
        );

        void DrawPoints(
            const std::uint8_t * vertices,
            const int * indices,
            int count
        );

        void DrawRaw(
            const std::uint32_t * description
        );

        [[nodiscard]] std::uint32_t VertexStride() const
        {
            return m_TwoUvSets ? 40u : 32u;
        }
    };
}
