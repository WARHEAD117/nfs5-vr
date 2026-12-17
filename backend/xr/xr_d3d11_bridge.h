#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#ifndef XR_USE_GRAPHICS_API_D3D11
#define XR_USE_GRAPHICS_API_D3D11
#endif
#ifndef XR_USE_PLATFORM_WIN32
#define XR_USE_PLATFORM_WIN32
#endif
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <cstdint>
#include <memory>

namespace nfs5xr {
enum class SwapchainColorPolicy {PreferSrgb,RequireSrgb,LinearUnorm};
struct DeviceRequirements {LUID adapterLuid{};D3D_FEATURE_LEVEL minFeatureLevel{};};
// VR controllers through OpenXR actions (optional: absent runtime functions or bindings
// leave valid=false). Buttons: see ControllerButton. Synced once per focused frame.
enum ControllerButton : std::uint32_t {ButtonA=1,ButtonB=2,ButtonX=4,ButtonY=8,ButtonMenu=16,ButtonLeftStick=32,ButtonRightStick=64};
struct ControllerState {
    bool valid=false;
    float leftStick[2]{},rightStick[2]{},leftTrigger=0,rightTrigger=0,leftGrip=0,rightGrip=0;
    std::uint32_t buttons=0;
    bool aimValid=false;XrPosef aim{}; // right-hand pointing ray (aim pose) in the LOCAL space, -Z along the ray
    char profile[96]{}; // current right-hand interaction profile path, for diagnostics
};
struct EyeImage {
    ID3D11Texture2D *texture=nullptr; // borrowed; never Release this pointer
    std::uint32_t width=0,height=0,index=0;
    std::int64_t format=0;
};
struct Frame {
    std::uint64_t token=0;
    XrTime predictedDisplayTime=0;
    XrDuration predictedDisplayPeriod=0;
    XrViewStateFlags trackingFlags=0;
    XrPosef headPose{}; // actual VIEW-space pose located in LOCAL, never eye-average
    XrSpaceLocationFlags headLocationFlags=0;
    std::uint64_t spaceGeneration=0; // invalidate seated anchor when this changes
    bool shouldRender=false;
    XrView views[2]{{XR_TYPE_VIEW},{XR_TYPE_VIEW}};
    EyeImage eyes[2]{};
    EyeImage quad{};
};

// Single render-thread owner. There is deliberately no automatic runtime start
// or global singleton: the caller gates construction/prepare with VR enabled.
class XrD3D11Bridge {
public:
    // Injection replaces only xrGetInstanceProcAddr, not any lifecycle logic.
    explicit XrD3D11Bridge(PFN_xrGetInstanceProcAddr injected=nullptr);
    ~XrD3D11Bridge();
    XrD3D11Bridge(const XrD3D11Bridge&)=delete;
    XrD3D11Bridge& operator=(const XrD3D11Bridge&)=delete;
    // Legacy encoded pixels must be copied into an SRGB swapchain without an
    // additional encoding pass. PreferSrgb permits a UNORM fallback, which
    // requires the caller to convert encoded legacy RGB into linear RGB.
    XrResult prepare(const char *appName,DeviceRequirements &out,const char *loaderPath=nullptr,SwapchainColorPolicy policy=SwapchainColorPolicy::PreferSrgb);
    XrResult attach(ID3D11Device *device);
    bool setRenderScale(float scale,std::uint32_t cap=2048);
    // Eye 0: the runtime's recommended size (its 100%), then the size rendered (scaled, capped). Zeros before prepare.
    void eyeSizes(std::uint32_t out[4])const;
    XrResult enableQuad(std::uint32_t width,std::uint32_t height);
    XrResult pollEvents();
    XrResult beginFrame(Frame &out);
    // Must be called once after every successful beginFrame, even when
    // shouldRender=false. On begin failure the bridge already aborts its frame.
    // Before rendered=true, submit all D3D commands touching both borrowed eye
    // images. The caller owns RTV/depth/MSAA resources and GPU synchronization.
    // Drains bounded events again before submission. actuallySubmitted is true
    // only if a non-empty projection layer reached a successful xrEndFrame;
    // XR_SUCCESS alone can also describe a valid empty frame.
    XrResult endFrame(Frame &frame,bool rendered,bool *actuallySubmitted=nullptr,
                      bool quadRendered=false,float quadWidth=2,float quadDistance=1.5f,
                      const XrPosef *quadPoseInLocal=nullptr, // null: head-locked at quadDistance
                      const XrView *heldViews=nullptr); // eye images drawn for an earlier frame: the poses and fovs they were drawn with (null: this frame's)
    // Caller-owned RTVs must be unbound/released and GPU commands referencing
    // borrowed textures completed before shutdown/destruction destroys chains.
    void shutdown();
    bool running() const;
    bool restartRequired() const;
    bool frameActive() const;
    XrSessionState sessionState() const;
    // Test only (environment NFS5_XR_FORCE_RENDER=1): frames are drawn although the runtime says not to (headset
    // not worn, session not focused), so a run with the headset on the desk measures the real VR frame cost.
    static bool forceRender();
    // Mean time xrWaitFrame blocked per frame since the last call (the frame budget the game left unused), and the
    // time spent syncing the controllers and in xrEndFrame.
    double takeWaitMs(unsigned &frames,double *inputMs=nullptr,double *endMs=nullptr);
    // Each frame's own time (from xrWaitFrame's return to the next xrWaitFrame) since the last call, as averages hide
    // the frames that miss: percentiles, and how much of it the thread ran (its CPU cycles) against waited elsewhere
    // (driver, GPU, locks), for all frames and for the late ones (longer than the display period).
    struct FrameStats { unsigned frames=0,late=0; double periodMs=0,p50=0,p90=0,p99=0,maxMs=0,runMs=0,blockedMs=0,lateRunMs=0,lateBlockedMs=0; };
    void takeFrameStats(FrameStats &out);
    XrResult lastResult() const;
    const ControllerState &controller() const;
private:
    struct Impl;
    std::unique_ptr<Impl> p;
};
}
