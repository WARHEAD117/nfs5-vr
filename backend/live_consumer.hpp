#pragma once
#include "include/live_protocol.hpp"
#include "material_gpu/backend_observation.hpp"
#include <d3d11.h>
#include <memory>
namespace nfs5_live {
class Consumer {
 struct Impl;std::unique_ptr<Impl> impl_;
public:
 explicit Consumer(std::uintptr_t injectedXRProc=0);~Consumer();
 std::uint32_t configure(const Config&);
 std::uint32_t locate(Owner&,ID3D11Device*,ID3D11DeviceContext*,const nfw_backend::Snapshot&);
 std::uint32_t recenter();std::uint32_t stopXR();
 std::uint32_t requestSnapshot();
 std::uint32_t presentationDomain(std::uint32_t,std::uint64_t);
 bool hudActive()const;
 void captureHud(const void*,const nfw_backend::Snapshot&,ID3D11Device*,ID3D11DeviceContext*,ID3D11Texture2D*const[2]);
 std::uint32_t begin(const Owner&,ID3D11Device*,ID3D11DeviceContext*,const nfw_backend::Snapshot&);
 std::uint32_t bind(const Owner&);
 std::uint32_t append(const Command&,const nfw_backend::Snapshot&,ID3D11Texture2D*const textures[2]);
 std::uint32_t end(const Owner&);
 std::uint32_t abort(std::uint64_t session,std::uint64_t owner);
 void flip(ID3D11Device*,ID3D11DeviceContext*,ID3D11Texture2D* desktop,std::uint64_t flip,bool desktopBatchEmpty);
 void reset();
 Counters counters()const;
 // TL reprojection path: the driver redraws each desktop batch into these eye
 // targets during an active Main; Flip then skips the native clear/draw and only
 // forwards the targets (XR copy / snapshot).
 struct TlEye {ID3D11RenderTargetView*rtv=nullptr;ID3D11DepthStencilView*dsv=nullptr;UINT width=0,height=0;const Eye*eye=nullptr;};
 void setTlEyes(bool enabled);
 // Stereo car mirror: per-eye textures mapped onto the mirror glass (TL, TR, BL, BR = u, v 0..1). The driver
 // draws the mirror pass into them after Main, with the eyes of the owner that just ended; cleared on first use
 // per flip, shown on the glass at flip (held a few flips when a render has no mirror pass).
 bool mirrorEye(unsigned index,UINT width,UINT height,TlEye&out);
 // Test (NFS5_TEST_MIRROR_DUMP): the mirrors' eye images as they are, <run folder>mirrordump_<m>_<eye>_<w>x<h>.rgba (m 0 car, 1/2 sides).
 void dumpMirrorImages();
 // The colour the mirror textures start from each flip: the sky of the Main view (the game draws little sky dome).
 void setMirrorClear(const float rgba[4]);
 // TL eyes use reversed depth (near 1, far 0, 32-bit float): the driver mirrors its depth compares.
 bool reversedDepth()const;
 bool previewXR()const;
 void xrEyeSizes(std::uint32_t out[4])const; // headset: recommended (runtime 100%) and rendered eye size // Mode 1 (headset): the desktop window is only a spectator view
 std::uint64_t eyesHeld()const; // headset: race flips without a Main that showed the last eye images again
 bool xrView(float out[11])const; // headset: the last head pose as the runtime gave it (orientation xyzw, position) and the left eye's field of view (left, right, up, down; degrees)
 std::uint64_t xrRestarts()const; // headset: XR sessions shut down after a runtime fault and prepared again
 std::uint64_t redFrames()const;
 std::uint64_t takeFlash(); // a flip caught flashing red since the last call (0: none), for the driver's batch log
 // Headset, camera follow: where the seat (the head's recentred place) is in this frame's source camera space (+X right, +Y up,
 // +Z forward, game units): the head pose applied to the game camera, undone. False without one (desktop: the camera is the seat).
 bool seatInSource(double out[3])const; // flips caught turning the eyes or the 2D panel mostly red (redframe_<flip> dumps in the run folder)
 // The last flip's eye image (0 left, 1 right) for the desktop window, resolved; null when no race frame was drawn.
 ID3D11ShaderResourceView*eyeView(unsigned index,UINT&width,UINT&height);
 // The last flip's 2D panel (menus, movies, the floating HUD) as the headset's screen gets it, resolved; null when none was drawn.
 ID3D11ShaderResourceView*panelView(UINT&width,UINT&height);
 void setReversedDepth(bool enabled);
 // HUD panels in the cockpit (hud_panels_layer.hpp): layout from the driver config, racing from the observer.
 void setHudPanels(bool enabled);
 void setHudPanel(unsigned index,const float centerWidth[4],bool on);
 void setHudRacing(bool racing);
 void setHudObstacles(const float*rects,unsigned count,bool interiorFirst); // the car's mirrors from the seat (hud_panels_layer.hpp setObstacles)
 void setHudAvoid(bool on);
 // The car mirror's glass outline in its quad's (s, t), 0..1, count of 8 points (null/0: the whole quad), convex.
 void setMirrorShape(const float outline[16],unsigned count);
 static constexpr unsigned MirrorMeshMax=32; // triangles of a faceted interior glass (993): 9 coordinates each, then 6 (s, t) each; 0: flat
 void setMirrorMesh(const float*mesh,unsigned count,bool masked=false); // masked: cut by setSideMask(2)
 // Side mirror 0/1 this frame: glass corners (TL, TR, BL, BR, source space) and outline in their (s, t) (count of 8 points).
 void setSideMirror(unsigned side,const float corners[12],const float outline[16],unsigned count,bool valid,const float*mesh=nullptr,unsigned meshCount=0,bool masked=false);
 // A side mirror's black glass (64 x 64 coverage of its rectangle, rows down t): with masked, the image only where it is half or more.
 static constexpr unsigned SideMaskSize=64,SideMaskBytes=SideMaskSize*SideMaskSize;
 void setSideMask(unsigned side,const unsigned char mask[SideMaskBytes]); // mesh: glass triangles (9 floats each), then their s, t (6 each)
 // Side mirror `side`'s eye image `index` for its pass (driver DrawMirrorEyes), cleared once per flip.
 bool sideMirrorEye(unsigned side,unsigned index,UINT width,UINT height,TlEye&out);
 // The driver sits on the right (observer: the car's cockpit camera offset): the panels change sides.
 void setHudRightSeat(bool right);
 // Desktop check (not XR): the simulated head written into the game camera (quaternion x,y,z,w and position, XR
 // axes, metres; null: none), so the cockpit HUD panels stay in the car as in the headset.
 void setPreviewHead(const float head[7]);
 // The game's HUD layout this frame: panel rectangles (x0,y0,x1,y1 logical pixels, HudPanelLayer order) or null/invalid
 // to fall back to the fixed ones (driver/src/hud_layout.hpp).
 void setHudLayout(const float rects[][4],bool valid);
 // GPU time of the TL eye frames (first eye clear to flip), averaged since the last call; frames counted.
 double gpuFrameMs(unsigned&frames);
 double xrWaitMs(unsigned&frames,double*inputMs=nullptr,double*endMs=nullptr); // mean xrWaitFrame block per frame since the last call; input sync, xrEndFrame
 // frame times since the last call (XrD3D11Bridge::takeFrameStats): frames, late, periodMs, p50, p90, p99, max, run, blocked, late run, late blocked
 void xrFrameStats(double out[11]);
 unsigned long long xrWaitedFrames()const; // headset frames begun (xrWaitFrame returned)
 bool tlEye(unsigned index,TlEye&out);
 // HUD layer for the TL path: in a race frame every batch that is not drawn into the eyes
 // (UI, text, minimap, gauges, the mirror pass) is drawn here in screen space. Cleared once
 // per frame; Flip then uses it instead of the HUD capture/mirror inset.
 bool tlHud(TlEye&out);
 // Camera follow: cameraHead returns the latest located head pose relative to the seated
 // anchor (XR axes, metres: qx,qy,qz,qw,px,py,pz) for the game camera; cameraCommit marks
 // it applied, after which eyes are located against that applied pose.
 void setCameraFollow(bool enabled);
 bool cameraHead(float out[7]);
 std::uint32_t xrBegin(ID3D11Device*,ID3D11DeviceContext*);
 // VR controllers (synced with each focused XR frame): out[0] valid, [1,2] left stick, [3,4] right
 // stick, [5] left trigger, [6] right trigger, [7] left grip, [8] right grip, [9] button bits
 // (nfs5xr::ControllerButton); [10] menu pointer valid, [11,12] where the right-hand ray meets the
 // 2D screen (0..1, origin top-left); profile receives the interaction profile path when non-null.
 static constexpr unsigned ControllerValues=20; // ... [13,14] ray on the 2D screen (u, v, before the game-screen map), [15..18] that map, [19] what the 2D screen showed (1 TL HUD, 2 menu, 3 HUD capture)
 bool controller(float out[ControllerValues],char*profile,unsigned profileBytes)const;
 // Returns the commit serial (0 if nothing pending). The game rebuilds its camera only on some
 // frames, so the observer reports which commit the frame's camera actually used (cameraUsed).
 std::uint32_t cameraCommit();
 bool cameraUsed(std::uint32_t serial);
 // Rear-view mirror viewport (x,y,w,h in game TL pixels) for the HUD-layer inset this frame.
 void setMirror(const float rect[4],bool valid,float logicalWidth,float logicalHeight);
 // Mirror in the cockpit: the four corners (top-left, top-right, bottom-left, bottom-right) of the
 // car's rear-view mirror glass in this frame's source-camera coordinates (+X right, +Y up, +Z
 // forward, game units). While valid the desktop mirror image is drawn there in both eyes (depth
 // tested) instead of on the 2D layer.
 void setMirrorQuad(const float corners[12],bool valid);
 // Dashboard gauges (driver [Dx11] VrDashGauges): the square on the car's speedometer (gauge 0) or tachometer
 // (1) dial this frame, corners of the dial image (s,t) = (0,0),(1,0),(0,1),(1,1) in source-camera coordinates,
 // clip = s0,t0,s1,t1 of it on the face; and the game's HUD gauge rectangle (x,y,w,h logical pixels) drawn into
 // the TL HUD layer this frame. Where both are known the HUD gauge (art and needle) is drawn on the dial in both
 // eyes (depth tested) and cleared from the 2D panel. dashFrames: frames drawn on the dial.
 void setDashDial(unsigned gauge,const float corners[12],const float clip[4],bool valid);
 void setDashHud(unsigned gauge,const float rect[4],bool valid,float logicalWidth,float logicalHeight);
 std::uint64_t dashFrames(unsigned gauge)const;
 // The gauge was drawn on its dial at the last flip (the driver then leaves the car's 3D needle out of the eyes).
 bool dashOnDial(unsigned gauge)const;
 // Game logical screen size behind the TL 2D layer (its content is fitted, centred, into the quad).
 void setScreenSize(float width,float height);
};
}
