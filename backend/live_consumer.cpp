// SPDX-License-Identifier: GPL-3.0-or-later
#include "live_consumer.hpp"
#include "material_gpu/pipeline_builder.hpp"
#include "material_gpu/consumer_guard.hpp"
#include "state_proof.hpp"
#include "xr/xr_d3d11_bridge.h"
#include "head_pose/seated_pose.hpp"
#include "hud_capture.hpp"
#include "gpu_retirement.hpp"
#include "dash_gauges_layer.hpp"
#include "hud_panels_layer.hpp"
#include <unordered_map>
#include <d3dcompiler.h>
#include <d3d11_1.h>
#include <d3d11sdklayers.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>
extern HMODULE g_Module;
namespace nfs5_live {
using vr_dx11::ComPtr;using namespace vr_dx11::native;using nfs5material::PipelineState;
namespace {
float f(std::uint32_t x){return std::bit_cast<float>(x);}
bool same(const Identity&a,const Identity&b){return !std::memcmp(&a,&b,sizeof a);}
bool baseSame(Identity a,Identity b){a.query=b.query=0;a.epoch=b.epoch=0;return same(a,b);}
bool identity(const Identity&i){return i.session&&i.ownerSerial&&i.gameFrame&&i.thread&&i.phase==1&&i.context&&i.eagl&&i.view&&i.matrixA;}
bool matrix(const float*m){for(unsigned i=0;i<16;++i)if(!std::isfinite(m[i]))return false;return true;}
bool owner(const Owner&o,bool bound){
 if(o.version!=Version||o.bytes!=sizeof o||!identity(o.identity)||(o.known&CameraKnown)==0||!o.rigSerial||o.physicalScaleKnown)return false;
 if(o.rigSource==1){if(o.worldUnitsPerMeter!=0||o.xr.frameSerial)return false;}
 else if(o.rigSource==2){const auto required=FrameBegun|ShouldRender|OrientationValid|PositionValid;if(!(o.known&XRLocated)||o.xr.frameSerial!=o.rigSerial||!o.xr.spaceGeneration||o.xr.predictedDisplayTime<=0||o.xr.reserved||(o.xr.flags&required)!=required||!std::isfinite(o.worldUnitsPerMeter)||o.worldUnitsPerMeter<=0)return false;}else return false;
 if(bound&&((o.known&7)!=7||!o.identity.query||!o.identity.epoch))return false;
 for(auto v:o.rawA)if(!std::isfinite(f(v)))return false;
 for(const auto&e:o.eyes)if(!matrix(e.eyeFromSource)||!matrix(e.clipFromEye)||!std::isfinite(e.nearZ)||!std::isfinite(e.farZ)||e.nearZ<=0||e.farZ<=e.nearZ||e.clipFromEye[12]!=0||e.clipFromEye[13]!=0||e.clipFromEye[14]!=1||e.clipFromEye[15]!=0)return false;
 return true;
}
bool rigSame(const Owner&a,const Owner&b){return !std::memcmp(a.rawA,b.rawA,sizeof a.rawA)&&!std::memcmp(a.eyes,b.eyes,sizeof a.eyes)&&a.rigSerial==b.rigSerial&&a.rigSource==b.rigSource&&a.physicalScaleKnown==b.physicalScaleKnown&&a.worldUnitsPerMeter==b.worldUnitsPerMeter&&!std::memcmp(&a.xr,&b.xr,sizeof a.xr);}
unsigned attrs(unsigned k){return 1|((k&1)?8:0)|((k&2)?16:0)|((k&4)?2:0)|((k&8)?4:0);}
bool write(const std::filesystem::path&p,const void*b,std::size_t n){std::ofstream s(p,std::ios::binary);s.write(static_cast<const char*>(b),n);return bool(s);}
struct Swap {
 ID3D11DeviceContext1*c;ComPtr<ID3DDeviceContextState> previous;bool active=false;
 Swap(ID3D11DeviceContext1*ctx,ID3DDeviceContextState*state):c(ctx){c->SwapDeviceContextState(state,previous.put());active=bool(previous);}
 ~Swap(){restore();}void restore(){if(active){c->SwapDeviceContextState(previous.get(),nullptr);active=false;}}
};
struct Image {UINT width=0,height=0,format=0;std::vector<std::uint8_t>bytes;};
HRESULT read(ID3D11Device*d,ID3D11DeviceContext*c,ID3D11Texture2D*source,Image&out){
 if(!source)return E_INVALIDARG;D3D11_TEXTURE2D_DESC td{};source->GetDesc(&td);if(!td.Width||!td.Height||td.Width>8192||td.Height>8192||td.ArraySize!=1||td.MipLevels!=1)return E_INVALIDARG;
 ComPtr<ID3D11Texture2D>resolved,staging;const auto samples=td.SampleDesc.Count;td.SampleDesc={1,0};td.Usage=D3D11_USAGE_DEFAULT;td.BindFlags=td.CPUAccessFlags=td.MiscFlags=0;
 HRESULT hr=d->CreateTexture2D(&td,nullptr,resolved.put());if(FAILED(hr))return hr;
 if(samples>1)c->ResolveSubresource(resolved.get(),0,source,0,td.Format);else c->CopyResource(resolved.get(),source);
 td.Usage=D3D11_USAGE_STAGING;td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;if(FAILED(hr=d->CreateTexture2D(&td,nullptr,staging.put())))return hr;c->CopyResource(staging.get(),resolved.get());
 D3D11_MAPPED_SUBRESOURCE m{};if(FAILED(hr=c->Map(staging.get(),0,D3D11_MAP_READ,0,&m)))return hr;
 out.width=td.Width;out.height=td.Height;out.format=td.Format;out.bytes.resize(std::size_t(td.Width)*td.Height*4);
 for(UINT y=0;y<td.Height;++y)std::memcpy(out.bytes.data()+std::size_t(y)*td.Width*4,static_cast<const std::uint8_t*>(m.pData)+std::size_t(y)*m.RowPitch,td.Width*4);c->Unmap(staging.get(),0);return S_OK;
}
struct Entry {Command command{};Transforms transforms{};unsigned attributes=0;};
struct Slot {enum State{Empty,Recording,Bound,Ready}state=Empty;Owner owner{};std::uint64_t flip=0,lastDraw=0;unsigned rejected=0;vr_dx11::packet::FramePacket packet;std::vector<Entry> entries;void clear(){packet.shutdown();entries.clear();state=Empty;owner={};flip=lastDraw=0;rejected=0;}};
struct PreviewTarget {
 UINT width=0,height=0,samples=0;DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;
 ComPtr<ID3D11Texture2D>color,resolved,depth;ComPtr<ID3D11RenderTargetView>rtv;ComPtr<ID3D11DepthStencilView>dsv;ComPtr<ID3D11ShaderResourceView>view; // view: resolved, for the desktop window
 HRESULT ensure(ID3D11Device*d,UINT w,UINT h,UINT s,DXGI_FORMAT f){if(width==w&&height==h&&samples==s&&format==f&&rtv)return S_OK;
  D3D11_TEXTURE2D_DESC td{w,h,1,1,f,{s,0},D3D11_USAGE_DEFAULT,D3D11_BIND_RENDER_TARGET,0,0};HRESULT hr;
  if(FAILED(hr=d->CreateTexture2D(&td,nullptr,color.put()))||FAILED(hr=d->CreateRenderTargetView(color.get(),nullptr,rtv.put())))return hr;
  td.SampleDesc={1,0};td.BindFlags=D3D11_BIND_SHADER_RESOURCE;view.reset();if(FAILED(hr=d->CreateTexture2D(&td,nullptr,resolved.put())))return hr;
  td.Format=DXGI_FORMAT_D32_FLOAT;td.SampleDesc={s,0};td.BindFlags=D3D11_BIND_DEPTH_STENCIL;if(FAILED(hr=d->CreateTexture2D(&td,nullptr,depth.put()))||FAILED(hr=d->CreateDepthStencilView(depth.get(),nullptr,dsv.put())))return hr;
  width=w;height=h;samples=s;format=f;return S_OK;
 }
 void copy(ID3D11DeviceContext*c,ID3D11Texture2D*out){if(samples>1)c->ResolveSubresource(resolved.get(),0,color.get(),0,format);else c->CopyResource(resolved.get(),color.get());c->CopyResource(out,resolved.get());}
 void reset(){*this=PreviewTarget{};}
};
struct FrozenTexture {ComPtr<ID3D11Texture2D>source,snapshot;ComPtr<ID3D11ShaderResourceView>view;std::uint64_t bytes=0;};
}
struct Consumer::Impl {
 Config config{};Counters stats{};DWORD thread=0;std::array<Slot,MaxOwners>slots;int recording=-1;std::uint64_t lastOwner=0;
 ComPtr<ID3D11Device>device;ComPtr<ID3D11DeviceContext>context;ComPtr<ID3D11Device1>device1;ComPtr<ID3D11DeviceContext1>context1;ComPtr<ID3DDeviceContextState>scratch;NativePipeline native;
 nfs5xr::XrD3D11Bridge xr;nfs5xr::Frame xrFrame{};vr_dx11::pose::SeatedAnchor anchor;std::uint64_t anchorSpace=0,locatedFlip=0;bool xrPrepared=false,recenterPending=true,xrPaused=false,retirementDeferred=false;
 Owner locatedOwner{};PreviewTarget targets[2],quadTarget,mirrorTargets[2];Eye lastEyes[2]{};float mirrorClear[4]{0,0,0,1};bool lastEyesValid=false,mirrorCleared[2]{},mirrorStereoDrawn=false,mirrorStereoHeld=false,mirrorStereoUse=false;unsigned mirrorStereoHold=0;HudCapture hud;bool snapshotPending=false,mainSeen=false,lastHudRendered=false,hudInvalid=false;std::uint64_t hudScope=0;
 std::unordered_map<std::string,FrozenTexture>frozen;std::uint64_t frozenBytes=0;
 std::unordered_map<std::string,std::shared_ptr<nfs5material::MaterialSnapshot>>materialCache;
 // Reversed depth on the TL eyes: 24-bit depth with a 1 cm near plane resolved only ~6 cm at 100 m, so
 // decals a few cm above their surface (car shadows, lit windows) flickered in the distance.
 // The owners keep the standard projection (lifecycle attests it); only depth written into the eye
 // targets is z' = 1 - z: the driver's eye constants and the mirror quad below.
 bool reversed=true; // [Dx11] VrReversedDepth
 // GPU timing of TL eye frames: timestamps at the first eye clear and at flip, read back frames later.
 struct GpuTimer{ComPtr<ID3D11Query>disjoint,begin,end;bool pending=false;};std::array<GpuTimer,4>gpuTimers;unsigned gpuNext=0;int gpuOpen=-1;double gpuSum=0;unsigned gpuFrames=0;
 void gpuCollect(){for(auto&g:gpuTimers){if(!g.pending)continue;D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};UINT64 a=0,b=0;
   if(context->GetData(g.disjoint.get(),&dj,sizeof dj,D3D11_ASYNC_GETDATA_DONOTFLUSH)!=S_OK||context->GetData(g.begin.get(),&a,8,D3D11_ASYNC_GETDATA_DONOTFLUSH)!=S_OK||context->GetData(g.end.get(),&b,8,D3D11_ASYNC_GETDATA_DONOTFLUSH)!=S_OK)continue;
   g.pending=false;if(!dj.Disjoint&&dj.Frequency&&b>a){gpuSum+=double(b-a)*1000.0/double(dj.Frequency);++gpuFrames;}}}
 void gpuBegin(){if(gpuOpen>=0||!device||!context)return;gpuCollect();auto&g=gpuTimers[gpuNext];if(g.pending)return;
  if(!g.disjoint){D3D11_QUERY_DESC q{D3D11_QUERY_TIMESTAMP_DISJOINT,0};D3D11_QUERY_DESC t{D3D11_QUERY_TIMESTAMP,0};if(FAILED(device->CreateQuery(&q,g.disjoint.put()))||FAILED(device->CreateQuery(&t,g.begin.put()))||FAILED(device->CreateQuery(&t,g.end.put()))){g.disjoint={};return;}}
  context->Begin(g.disjoint.get());context->End(g.begin.get());gpuOpen=int(gpuNext);gpuNext=(gpuNext+1)%gpuTimers.size();}
 void gpuEnd(){if(gpuOpen<0)return;auto&g=gpuTimers[gpuOpen];context->End(g.end.get());context->End(g.disjoint.get());g.pending=true;gpuOpen=-1;}
 bool tlEyes=false,tlCleared=false,tlHudDrawn=false; // TL path: eye targets cleared once per recording owner, HUD once per frame
 float screenSize[2]{};float quadMap[4]{0,0,1,1};float quadSource=0; // quadMap: game screen rectangle inside the last 2D quad image (x,y,w,h, 0..1)
 float mirrorRect[4]{},mirrorLogical[2]{};bool mirrorValid=false;float mirrorQuad[12]{};bool mirrorQuadValid=false;float mirrorShape[16]{};unsigned mirrorShapeCount=0;float mirrorMesh[Consumer::MirrorMeshMax*15]{};unsigned mirrorMeshCount=0; /* glass outline in the quad's (s, t) (setMirrorShape) *//* side mirrors (setSideMirror, sideMirrorEye): per side its glass and outline this flip, its eye images, held as the car's mirror's */PreviewTarget sideTargets[2][2];float sideQuad[2][12]{},sideShape[2][16]{};unsigned sideShapeCount[2]{},sideHold[2]{};float sideMesh[2][16*15]{};unsigned sideMeshCount[2]{};bool sideMasked[3]{},sideMaskDirty[3]{};unsigned char sideMask[3][Consumer::SideMaskBytes]{};ComPtr<ID3D11Texture2D>sideMaskTex[3];ComPtr<ID3D11ShaderResourceView>sideMaskView[3]; /* [2]: the car mirror's */bool sideQuadValid[2]{},sideCleared[2][2]{},sideDrawn[2]{},sideHeld[2]{};ComPtr<ID3D11VertexShader>mirrorVS;ComPtr<ID3D11PixelShader>mirrorPS;ComPtr<ID3D11Buffer>mirrorConstants;ComPtr<ID3D11RasterizerState>mirrorRaster;ComPtr<ID3D11DepthStencilState>mirrorDepth;std::uint64_t mirrorQuadFrames=0;
 bool eyesShown=false; // the last flip drew the world into the eyes (desktop eye view)
 float menuMap[4]{0,0,1,1}; // where the letterboxed menu screen sits in the panel (pointer mapping)
 HudPanelLayer panels; // the floating HUD cut into pieces placed in the cockpit while racing (hud_panels_layer.hpp)
 // Desktop check head (observer: simulated or mouse-look head written into the game camera; XR axes, metres).
 float previewHead[7]{0,0,0,1,0,0,0};
 // This eye's transform from the seated frame (game units): the room-fixed anchor in XR; on the desktop the source
 // camera turned back by the simulated head, so the panels stay in the car as in the headset instead of on the eyes.
 bool panelEye(unsigned eye,const Eye&e,float out[3][4]){if(config.mode!=ModePreviewXR){
   // Source from seated: C R^T C and -C R^T p (C = diag(1,1,-1), R/p the head pose, p in game units).
   double x=previewHead[0],y=previewHead[1],z=previewHead[2],w=previewHead[3];const double n=x*x+y*y+z*z+w*w;if(!(n>.25&&n<2.25)){x=y=z=0;w=1;}else{const double s=1/std::sqrt(n);x*=s;y*=s;z*=s;w*=s;}
   const double R[3][3]{{1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w)},{2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w)},{2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y)}};
   const double C[3]{1,1,-1},u=config.positionUnitsPerMeter;double M[3][4]{};
   for(unsigned r=0;r<3;++r){for(unsigned c=0;c<3;++c)M[r][c]=C[r]*R[c][r]*C[c];for(unsigned k=0;k<3;++k)M[r][3]-=C[r]*R[k][r]*previewHead[4+k]*u;}
   for(unsigned r=0;r<3;++r)for(unsigned c=0;c<4;++c){double v=c==3?e.eyeFromSource[r*4+3]:0;for(unsigned k=0;k<3;++k)v+=e.eyeFromSource[r*4+k]*M[k][c];out[r][c]=float(v);}
   return true;}
  XrPosef screen{};if(!screenPose(screen))return false;const auto&v=xrFrame.views[eye].pose;
  return anchor.eyeFromSource({{v.orientation.x,v.orientation.y,v.orientation.z,v.orientation.w},{v.position.x,v.position.y,v.position.z}},true,true,1.0/config.positionUnitsPerMeter,out);}
 DashGaugeLayer dash; // HUD speedometer/tachometer drawn on the car's dials ([Dx11] VrDashGauges, dash_gauges_layer.hpp)
 // Uncapped renders between sim steps often draw no HUD and no mirror pass: the 2D layer and the car
 // mirror then keep the last image (up to HoldFrames renders) instead of blinking.
 // A race flip without a Main (the game skips one now and then, e.g. two at the start): the headset gets the last eye
 // images again for up to HoldFrames flips instead of the menu panel (the 4:3 game screen floating in the dark, seen
 // as a one-frame pink flash of the sky); eyeGap: flips since the eyes were last drawn.
 unsigned eyeGap=~0u;std::uint64_t eyesHeldFlips=0;
 // The eye images that went out last and the views they were drawn with: a flip without a Main (up to HoldFrames) sends
 // them again with those views, so the compositor keeps them still in the room instead of turning them with the head.
 XrView shownViews[2]{{XR_TYPE_VIEW},{XR_TYPE_VIEW}};std::uint64_t shownGeneration=0;bool shownEyes=false;
 static constexpr unsigned HoldFrames=6;bool hudHeld=false,mirrorHeld=false,mirrorRefreshPending=false;unsigned hudHold=0,mirrorHold=0;float heldMirrorRect[4]{};ComPtr<ID3D11RasterizerState>scissorRaster; // mirror inset, game TL pixels
 // HUD fit: the logical screen is scaled uniformly into the HUD target and centred (as HudCapture).
 HRESULT drawMirror(ID3D11Texture2D*desktop,ID3D11RenderTargetView*target,UINT width,UINT height){const double W=mirrorLogical[0],H=mirrorLogical[1];if(!(W>0)||!(H>0))return E_INVALIDARG;
  const double fit=std::min(double(width)/W,double(height)/H),ox=(double(width)-W*fit)/2,oy=(double(height)-H*fit)/2;const D3D11_VIEWPORT vp{float(ox),float(oy),float(W*fit),float(H*fit),0,1};
  const D3D11_RECT sc{LONG(std::floor(ox+mirrorRect[0]*fit)),LONG(std::floor(oy+mirrorRect[1]*fit)),LONG(std::ceil(ox+(mirrorRect[0]+mirrorRect[2])*fit)),LONG(std::ceil(oy+(mirrorRect[1]+mirrorRect[3])*fit))};
  if(sc.right<=sc.left||sc.bottom<=sc.top)return E_INVALIDARG;return menuQuad(desktop,target,width,height,&vp,&sc);}
 bool cameraFollow=false,lastHeadValid=false,pendingValid=false,appliedValid=false;vr_dx11::pose::Pose lastHead{},pendingCamera{},appliedCamera{};vr_dx11::pose::SeatedAnchor cameraAnchor;
 struct CameraCommit{std::uint32_t serial=0;vr_dx11::pose::Pose pose{};};std::array<CameraCommit,8>commits{};CameraCommit held{};std::uint32_t commitSerial=0;bool earlyFrame=false; // earlyFrame: begun by xrBegin before the game built its frame, not located yet // held: last commit the camera was found built from (pause freezes it indefinitely)
 HRESULT ensureEyeTarget(unsigned eye,bool toXR){const auto&image=xrFrame.eyes[eye];const auto format=toXR&&image.format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB?DXGI_FORMAT_B8G8R8A8_UNORM:DXGI_FORMAT_R8G8B8A8_UNORM;
  return targets[eye].ensure(device.get(),toXR?image.width:config.width,toXR?image.height:config.height,config.samples,format);}
 ComPtr<ID3D11VertexShader>quadVS;ComPtr<ID3D11PixelShader>quadPS;ComPtr<ID3D11SamplerState>quadSampler;ComPtr<ID3D11Texture2D>menuResolved;ComPtr<ID3D11ShaderResourceView>menuView;
 std::uint64_t retryAfter=0;
 explicit Impl(std::uintptr_t proc):xr(reinterpret_cast<PFN_xrGetInstanceProcAddr>(proc)){}
 // A session the runtime lost or ended, or one a runtime call failed in (restartRequired), is shut down here and prepared
 // again a second later (and each second until it starts): SteamVR restarted, the headset reconnected or a failed frame
 // wait no longer leave the headset without frames until the game restarts. Only between the game's frames (nothing
 // recorded or waiting to be drawn); the GPU must be done with the swapchain images first. xrRestarts: how often.
 std::uint64_t xrRestarts=0;float shownView[11]{}; // see Consumer::xrView
 bool restartXR(){if(recording>=0)return false;for(const auto&s:slots)if(s.state!=Slot::Empty)return false;retireXR();if(context)context->ClearState();
  if(!waitGPU())return false; /* still busy after 1.5 s: tried again with the next frame */xr.shutdown();xrPrepared=false;anchor.invalidate();anchorSpace=0;recenterPending=true;earlyFrame=false;shownEyes=false;hud.discard();
  ++xrRestarts;retryAfter=GetTickCount64()+1000;return true;}
 bool ensureXR(){if(xrPaused||retirementDeferred)return false;if(xrPrepared){if(!xr.restartRequired())return true;restartXR();return false;}if(GetTickCount64()<retryAfter)return false;retryAfter=GetTickCount64()+1000;
  char path[MAX_PATH]{};GetModuleFileNameA(g_Module,path,MAX_PATH);const auto loader=(std::filesystem::path(path).parent_path()/"openxr_loader.dll").string();
  nfs5xr::DeviceRequirements req;xr.setRenderScale(config.renderScale,4096); /* PSVR2 at SteamVR 100% exceeds 2048 per side */auto result=xr.prepare("NFS5 native VR preview",req,loader.c_str(),nfs5xr::SwapchainColorPolicy::RequireSrgb);stats.xrLastResult=result;
  if(XR_FAILED(result)){++stats.xrErrors;xr.shutdown();return false;}result=xr.attach(device.get());stats.xrLastResult=result;if(XR_FAILED(result)){++stats.xrErrors;xr.shutdown();return false;}
  // Dedicated view-space layer. Failure leaves the world projection usable;
  // it never replaces the world with a full desktop image.
  result=xr.enableQuad(1536,864);if(XR_FAILED(result))++stats.xrErrors;
  xrPrepared=true;recenterPending=true;anchor.invalidate();anchorSpace=0;return true;
 }
 // The 2D layer (menus, pause screen, HUD) is a screen fixed ahead of the seated anchor, so it
 // stays put in the room when the head turns; before the first race the anchor is set here.
 void syncAnchorSpace(){if(anchorSpace!=xrFrame.spaceGeneration){anchor.invalidate();anchorSpace=xrFrame.spaceGeneration;recenterPending=true;pendingValid=appliedValid=false;commits={};held={};}}
 bool screenPose(XrPosef&out){if(!xr.frameActive()||!xrFrame.shouldRender)return false;syncAnchorSpace();const auto&h=xrFrame.headPose;
  if((recenterPending||!anchor.valid())&&anchor.recenter({{h.orientation.x,h.orientation.y,h.orientation.z,h.orientation.w},{h.position.x,h.position.y,h.position.z}},true,true))recenterPending=false;
  vr_dx11::pose::Pose s;if(!anchor.ahead(config.hudDistanceMeters,s))return false;out.orientation={float(s.orientation.x),float(s.orientation.y),float(s.orientation.z),float(s.orientation.w)};out.position={float(s.position.x),float(s.position.y),float(s.position.z)};return true;}
 // true: the projection layer went out
 bool retireXR(bool rendered=false,bool quad=false,const XrView*held=nullptr){earlyFrame=false;bool submitted=false;if(xr.frameActive()){XrPosef screen{};const bool fixed=quad&&screenPose(screen);const auto r=xr.endFrame(xrFrame,rendered,&submitted,quad,config.hudWidthMeters,config.hudDistanceMeters,fixed?&screen:nullptr,held);stats.xrLastResult=r;stats.xrSessionState=xr.sessionState();if(XR_FAILED(r)){++stats.xrErrors;submitted=false;}if(submitted)++stats.xrSubmitted;else ++stats.xrSkipped;}locatedOwner={};locatedFlip=0;return submitted;}
 // The held eye images may go out again in this frame's space (a recenter or space change makes their poses meaningless).
 bool heldPoses()const{return shownEyes&&shownGeneration==xrFrame.spaceGeneration;}
 HRESULT freeze(ID3D11Texture2D*source,nfs5material::TextureKey key,vr_dx11::packet::TextureInput&out){
  std::string k(reinterpret_cast<const char*>(&key),sizeof key);auto found=frozen.find(k);
  if(found!=frozen.end()){if(found->second.source.get()!=source)return E_INVALIDARG;out={source,key.revision,found->second.snapshot.get(),found->second.view.get()};return S_OK;}
  D3D11_TEXTURE2D_DESC desc{};source->GetDesc(&desc);std::uint64_t bytes=std::uint64_t(desc.Width)*desc.Height*8;
  if(frozen.size()>=512||bytes>256u*1024u*1024u-frozenBytes){materialCache.clear();frozen.clear();frozenBytes=0;}if(bytes>256u*1024u*1024u)return E_OUTOFMEMORY;
  FrozenTexture value;value.source.retain(source);desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;HRESULT hr=device->CreateTexture2D(&desc,nullptr,value.snapshot.put());if(FAILED(hr))return hr;
  if(FAILED(hr=device->CreateShaderResourceView(value.snapshot.get(),nullptr,value.view.put())))return hr;context->CopyResource(value.snapshot.get(),source);value.bytes=bytes;frozenBytes+=bytes;auto it=frozen.emplace(std::move(k),std::move(value)).first;
  out={source,key.revision,it->second.snapshot.get(),it->second.view.get()};++stats.textureClones;return S_OK;
 }
 HRESULT fastMaterial(Slot&s,std::size_t n,std::shared_ptr<nfs5material::MaterialSnapshot>&out){const auto*b=s.packet.batch(n);std::string key(reinterpret_cast<const char*>(b->state.data()+24),b->state.size()-24);key.append(reinterpret_cast<const char*>(&s.entries[n].attributes),4);auto it=materialCache.find(key);if(it!=materialCache.end()){out=it->second;return S_OK;}
  auto created=std::make_shared<nfs5material::MaterialSnapshot>();const HRESULT hr=nfs5material::buildStrictMaterial(*created,device.get(),s.packet,n,{s.entries[n].attributes,true});if(FAILED(hr))return hr;if(materialCache.size()>=1024)materialCache.clear();materialCache.emplace(std::move(key),created);out=std::move(created);return S_OK;
 }
 // The glass quads' shaders, constants and states, for the car mirror and the side mirrors (made only by the car mirror's
 // drawing before: the side mirrors of the 550, 928 and GT1, cars without a cockpit mirror, were never drawn).
 HRESULT ensureMirrorShader(){
  HRESULT hr=S_OK;if(!mirrorVS){using Compile=HRESULT(WINAPI*)(LPCVOID,SIZE_T,LPCSTR,const D3D_SHADER_MACRO*,ID3DInclude*,LPCSTR,LPCSTR,UINT,UINT,ID3DBlob**,ID3DBlob**);auto lib=GetModuleHandleW(L"d3dcompiler_47.dll");if(!lib)lib=GetModuleHandleW(L"d3dcompiler_43.dll");auto compile=lib?reinterpret_cast<Compile>(reinterpret_cast<void*>(GetProcAddress(lib,"D3DCompile"))):nullptr;if(!compile)return E_NOINTERFACE;
   // g/n: the glass outline (polygon glasses: 930, 996, GT3, Boxster) in the quad's (s, t); pixels outside it show the game's glass.
   // u: xy the picture's coordinates, zw the place (s, t) on the glass's rectangle.
   // n.y: one triangle of a glass, its (s, t) outside 0..1 left to the game's glass (the frame).
   // n.z: the glass's mask (t1, over its rectangle): the image where it is at half or above (the frame the game paints stays the game's).
   const char shader[]="cbuffer C:register(b0){float4 p[4];float4 u[4];float4 g[4];float4 n;};Texture2D tx:register(t0);Texture2D mk:register(t1);SamplerState sm:register(s0);struct O{float4 p:SV_Position;float4 u:TEXCOORD0;float2 s:TEXCOORD1;};"
    "O V(uint i:SV_VertexID){const uint k[6]={0,1,2,2,1,3};O o;o.p=p[k[i]];o.u=u[k[i]];o.s=float2(k[i]&1,k[i]>>1);return o;}"
    "float2 G(uint j){float4 q=g[j>>1];return (j&1)?q.zw:q.xy;}"
    "float4 P(O o):SV_Target{if(n.y>0&&(any(o.u.zw<0)||any(o.u.zw>1)))discard;if(n.z>0&&mk.Sample(sm,o.u.zw).r<.5)discard;uint c=(uint)n.x;if(c>=3){float sg=0;bool outside=false;for(uint j=0;j<8;++j){if(j>=c)break;float2 a=G(j),b=G((j+1)%c);float cr=(b.x-a.x)*(o.s.y-a.y)-(b.y-a.y)*(o.s.x-a.x);"
    "if(abs(cr)<1e-7)continue;if(sg==0)sg=sign(cr);else if(sign(cr)!=sg)outside=true;}if(outside)discard;}return float4(tx.Sample(sm,o.u.xy).rgb,1);}";
   ComPtr<ID3DBlob>vs,ps,error;if(FAILED(hr=compile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,"V","vs_4_0",D3DCOMPILE_ENABLE_STRICTNESS,0,vs.put(),error.put()))||FAILED(hr=compile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,"P","ps_4_0",D3DCOMPILE_ENABLE_STRICTNESS,0,ps.put(),error.put())))return hr;
   if(FAILED(hr=device->CreateVertexShader(vs->GetBufferPointer(),vs->GetBufferSize(),nullptr,mirrorVS.put()))||FAILED(hr=device->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,mirrorPS.put())))return hr;
   D3D11_BUFFER_DESC bd{};bd.ByteWidth=208;bd.Usage=D3D11_USAGE_DEFAULT;bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;if(FAILED(hr=device->CreateBuffer(&bd,nullptr,mirrorConstants.put())))return hr;
   // Either winding (eye projections differ per runtime), depth tested against the frame.
   D3D11_RASTERIZER_DESC rd{};rd.FillMode=D3D11_FILL_SOLID;rd.CullMode=D3D11_CULL_NONE;rd.DepthClipEnable=TRUE;if(FAILED(hr=device->CreateRasterizerState(&rd,mirrorRaster.put())))return hr;
   D3D11_DEPTH_STENCIL_DESC dd{};dd.DepthEnable=TRUE;dd.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;dd.DepthFunc=reversed?D3D11_COMPARISON_GREATER_EQUAL:D3D11_COMPARISON_LESS_EQUAL;if(FAILED(hr=device->CreateDepthStencilState(&dd,mirrorDepth.put())))return hr;} // writes depth: panels behind the glass stay hidden // TL eyes
  return hr;}
 // Rear-view mirror on the car's mirror glass: corners projected per eye exactly as the TL eye
 // shader does (eye = eyeFromSource * src, clip = (P0 x + P2 z, P5 y + P6 z, P10 z + P11, z)),
 // textured with the desktop's finished mirror (UV = mirror rect / logical screen), depth tested.
 HRESULT drawMirrorQuad(ID3D11Texture2D*desktop,const nfs5_live::Eye&e,PreviewTarget&target,unsigned eyeIndex){
  HRESULT hr;if(FAILED(hr=ensureMirrorShader()))return hr;
  // The desktop copy (menuView) and sampler are prepared by menuQuad's setup; run it once into nothing if needed.
  if(!menuView||!quadSampler){const D3D11_VIEWPORT none{0,0,1,1,0,1};const D3D11_RECT empty{0,0,0,0};if(FAILED(hr=menuQuad(desktop,target.rtv.get(),target.width,target.height,&none,&empty)))return hr;}
  else if(mirrorRefreshPending){D3D11_TEXTURE2D_DESC td{};desktop->GetDesc(&td);if(td.SampleDesc.Count>1)context->ResolveSubresource(menuResolved.get(),0,desktop,0,td.Format);else context->CopyResource(menuResolved.get(),desktop);}
  mirrorRefreshPending=false;
  // Stereo: this eye's own reflection rendered through the glass (whole texture); else the desktop inset.
  const float W=mirrorLogical[0],H=mirrorLogical[1];const bool stereo=mirrorStereoUse&&eyeIndex<2&&mirrorTargets[eyeIndex].view;
  const float inset[4][2]{{mirrorRect[0]/W,mirrorRect[1]/H},{(mirrorRect[0]+mirrorRect[2])/W,mirrorRect[1]/H},{mirrorRect[0]/W,(mirrorRect[1]+mirrorRect[3])/H},{(mirrorRect[0]+mirrorRect[2])/W,(mirrorRect[1]+mirrorRect[3])/H}};
  const float whole[4][2]{{0,0},{1,0},{0,1},{1,1}};
  ID3D11ShaderResourceView*image=stereo?mirrorTargets[eyeIndex].view.get():menuView.get();const auto&area=stereo?whole:inset;
  if(!mirrorMeshCount)return glassQuad(image,mirrorQuad,area,mirrorShape,mirrorShapeCount,e,target);
  // On the glass's own triangles (the 993's is not flat), cut by its mask, as the door mirrors.
  const float*st=mirrorMesh+9*mirrorMeshCount;ID3D11ShaderResourceView*mask=sideMasked[2]?sideMaskSRV(2):nullptr;hr=S_FALSE;
  for(unsigned t=0;t<mirrorMeshCount;++t){float quad[12],uv[4][2],on[8];std::memcpy(quad,mirrorMesh+9*t,36);std::memcpy(quad+9,mirrorMesh+9*t+6,12);
   for(unsigned k=0;k<4;++k){const float*p=st+6*t+2*(k<3?k:2);on[2*k]=p[0];on[2*k+1]=p[1];uv[k][0]=area[0][0]+p[0]*(area[1][0]-area[0][0]);uv[k][1]=area[0][1]+p[1]*(area[2][1]-area[0][1]);}
   if(glassQuad(image,quad,uv,mirrorShape,0,e,target,true,mask,on)==S_OK)hr=S_OK;}
  return hr;}
 // A side mirror's eye image on its glass (only once its pass has drawn one).
 HRESULT drawSideQuad(unsigned side,const nfs5_live::Eye&e,PreviewTarget&target,unsigned eyeIndex){
  if(side>1||eyeIndex>1||!sideHeld[side]||!sideQuadValid[side]||!sideTargets[side][eyeIndex].view)return S_FALSE;
  if(FAILED(ensureMirrorShader())||FAILED(ensureQuadShader())||!quadSampler)return S_FALSE;
  const float whole[4][2]{{0,0},{1,0},{0,1},{1,1}};const unsigned n=sideMeshCount[side];
  ID3D11ShaderResourceView*mask=sideMasked[side]?sideMaskSRV(side):nullptr;
  if(!n)return glassQuad(sideTargets[side][eyeIndex].view.get(),sideQuad[side],whole,sideShape[side],sideShapeCount[side],e,target,false,mask);
  // On the glass triangles themselves: the glasses are neither flat nor convex (a fold of the 944's housing below its glass).
  HRESULT hr=S_FALSE;const float*m=sideMesh[side],*st=m+9*n;
  for(unsigned t=0;t<n;++t){float quad[12];std::memcpy(quad,m+9*t,36);std::memcpy(quad+9,m+9*t+6,12);const float uv[4][2]{{st[6*t],st[6*t+1]},{st[6*t+2],st[6*t+3]},{st[6*t+4],st[6*t+5]},{st[6*t+4],st[6*t+5]}};
   if(glassQuad(sideTargets[side][eyeIndex].view.get(),quad,uv,sideShape[side],0,e,target,true,mask)==S_OK)hr=S_OK;}
  return hr;}
 // A mirror's mask (door mirror 0, 1; 2: the car mirror) as an R8 texture, uploaded when it changed; null when it cannot be made (then uncut).
 ID3D11ShaderResourceView*sideMaskSRV(unsigned side){
  if(!sideMaskTex[side]){D3D11_TEXTURE2D_DESC td{};td.Width=td.Height=Consumer::SideMaskSize;td.MipLevels=td.ArraySize=1;td.Format=DXGI_FORMAT_R8_UNORM;td.SampleDesc.Count=1;td.Usage=D3D11_USAGE_DEFAULT;td.BindFlags=D3D11_BIND_SHADER_RESOURCE;
   if(FAILED(device->CreateTexture2D(&td,nullptr,sideMaskTex[side].put()))||FAILED(device->CreateShaderResourceView(sideMaskTex[side].get(),nullptr,sideMaskView[side].put()))){sideMaskTex[side].reset();sideMaskView[side].reset();return nullptr;}sideMaskDirty[side]=true;}
  if(sideMaskDirty[side]){context->UpdateSubresource(sideMaskTex[side].get(),0,nullptr,sideMask[side],Consumer::SideMaskSize,0);sideMaskDirty[side]=false;}
  return sideMaskView[side].get();}
 // A textured quad on a glass (corners TL, TR, BL, BR in source space), cut to its outline, depth tested: shaders from drawMirrorQuad.
 HRESULT glassQuad(ID3D11ShaderResourceView*view,const float quad[12],const float uv[4][2],const float shape[16],unsigned shapeCount,const nfs5_live::Eye&e,PreviewTarget&target,bool triangle=false,ID3D11ShaderResourceView*mask=nullptr,const float*st=nullptr){ // st: the corners' (s, t) on the mask (4 pairs), else uv
  const float*m=e.eyeFromSource,*c=e.clipFromEye;float cb[52]{};std::memcpy(cb+32,shape,16*sizeof(float));cb[48]=float(shapeCount);cb[49]=triangle?1.f:0.f;cb[50]=mask?1.f:0.f;
  for(unsigned v=0;v<4;++v){const float*s=quad+v*3;float eye[3];for(unsigned r=0;r<3;++r)eye[r]=m[r*4]*s[0]+m[r*4+1]*s[1]+m[r*4+2]*s[2]+m[r*4+3];
   if(!(eye[2]>1e-4f))return S_FALSE; // behind this eye: skip
   cb[v*4]=eye[0]*c[0]+eye[2]*c[2];cb[v*4+1]=eye[1]*c[5]+eye[2]*c[6];cb[v*4+2]=reversed?eye[2]*(1-c[10])-c[11]:eye[2]*c[10]+c[11];cb[v*4+3]=eye[2];cb[16+v*4]=uv[v][0];cb[16+v*4+1]=uv[v][1];cb[16+v*4+2]=st?st[2*v]:uv[v][0];cb[16+v*4+3]=st?st[2*v+1]:uv[v][1];}
  context->UpdateSubresource(mirrorConstants.get(),0,nullptr,cb,0,0);
  context->ClearState();ID3D11RenderTargetView*rt=target.rtv.get();context->OMSetRenderTargets(1,&rt,target.dsv.get());const D3D11_VIEWPORT vp{0,0,float(target.width),float(target.height),0,1};context->RSSetViewports(1,&vp);context->RSSetState(mirrorRaster.get());context->OMSetDepthStencilState(mirrorDepth.get(),0);
  context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);context->VSSetShader(mirrorVS.get(),nullptr,0);auto*cbuf=mirrorConstants.get();context->VSSetConstantBuffers(0,1,&cbuf);context->PSSetConstantBuffers(0,1,&cbuf);context->PSSetShader(mirrorPS.get(),nullptr,0);
  auto*sampler=quadSampler.get();ID3D11ShaderResourceView*views[2]{view,mask};context->PSSetShaderResources(0,2,views);context->PSSetSamplers(0,1,&sampler);context->Draw(triangle?3:6,0);context->OMSetRenderTargets(0,nullptr,nullptr);return S_OK;}
 HRESULT drawFast(Slot&s,bool toXR,ID3D11Texture2D*desktop=nullptr){
  if(!tlEyes&&(!s.packet.sealed()||s.entries.empty()))return E_INVALIDARG;
  if(toXR&&(!xr.frameActive()||!xrFrame.shouldRender||s.owner.xr.frameSerial!=xrFrame.token||!rigSame(s.owner,locatedOwner)))return E_INVALIDARG;
  std::vector<std::shared_ptr<nfs5material::MaterialSnapshot>>materials(s.entries.size());for(std::size_t n=0;!tlEyes&&n<s.entries.size();++n){const auto hr=fastMaterial(s,n,materials[n]);if(FAILED(hr))return hr;}
  const float bg[]{0,0,0,1};HRESULT hr=S_OK;
  for(unsigned eye=0;eye<2;++eye){const auto&image=xrFrame.eyes[eye];const auto format=toXR&&image.format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB?DXGI_FORMAT_B8G8R8A8_UNORM:DXGI_FORMAT_R8G8B8A8_UNORM;
   auto&target=targets[eye];if(FAILED(hr=target.ensure(device.get(),toXR?image.width:config.width,toXR?image.height:config.height,config.samples,format)))return hr;
   ID3D11RenderTargetView*rt=target.rtv.get();context->OMSetRenderTargets(1,&rt,target.dsv.get());D3D11_VIEWPORT vp{0,0,float(target.width),float(target.height),0,1};D3D11_RECT sc{0,0,LONG(target.width),LONG(target.height)};context->RSSetViewports(1,&vp);context->RSSetScissorRects(1,&sc);if(!tlEyes){context->ClearRenderTargetView(rt,bg);context->ClearDepthStencilView(target.dsv.get(),D3D11_CLEAR_DEPTH|D3D11_CLEAR_STENCIL,1,0);}
   for(std::size_t n=0;!tlEyes&&n<s.entries.size();++n){const auto&b=*s.packet.batch(n);auto t=s.entries[n].transforms;std::memcpy(t.eyeFromWorld.m,s.owner.eyes[eye].eyeFromSource,64);std::memcpy(t.clipFromEye.m,s.owner.eyes[eye].clipFromEye,64);t.sourceClipStage[0]=s.owner.eyes[eye].nearZ;t.sourceClipStage[1]=s.owner.eyes[eye].farZ;
    DrawInput input{s.flip,reinterpret_cast<const NativeVertex*>(b.vertices.data()),b.vertexCount,b.indices.data(),b.indices.size(),IndexFormat::U16,b.primitiveSize};auto material=materials[n]->materialForFrame(s.flip);if(FAILED(hr=native.draw(input,t,material)))return hr;
   }
   context->OMSetRenderTargets(0,nullptr,nullptr);
   if(tlEyes&&desktop&&mirrorQuadValid&&mirrorValid){if(SUCCEEDED(drawMirrorQuad(desktop,s.owner.eyes[eye],target,eye))&&eye==1)++mirrorQuadFrames;context->OMSetRenderTargets(0,nullptr,nullptr);}
   if(tlEyes)for(unsigned side=0;side<2;++side)if(drawSideQuad(side,s.owner.eyes[eye],target,eye)==S_OK)context->OMSetRenderTargets(0,nullptr,nullptr);
   if(tlEyes&&dash.any()){(void)dash.draw(device.get(),context.get(),s.owner.eyes[eye],target.rtv.get(),target.dsv.get(),target.width,target.height,reversed,eye);context->OMSetRenderTargets(0,nullptr,nullptr);}
   if(panels.active(tlEyes,mainSeen)){float t[3][4];if(panelEye(eye,s.owner.eyes[eye],t))(void)panels.draw(device.get(),context.get(),t,s.owner.eyes[eye].clipFromEye,config.positionUnitsPerMeter,target.rtv.get(),target.dsv.get(),target.width,target.height,reversed,dash.any()?1u<<HudPanelLayer::Gauges:0u);context->OMSetRenderTargets(0,nullptr,nullptr);}
   if(toXR)target.copy(context.get(),image.texture);
  }return S_OK;
 }
 // Red frame catcher (the user's rare full-view red/magenta flashes in the cockpit, near opponents): every flip that sends
 // eyes or the 2D panel samples both eyes and the panel at 32 x 32 each (one small draw, read back ProbeLag flips later
 // without waiting). A sample is warm when it is bright red, magenta or pink (r >= 96, g at most 5/8 of r). Each flip goes
 // to <run folder>probe.bin (ProbeLog per flip, the whole session). A flash (the one caught, flip 99659 of a 901 race, an
 // opponent 2.7 m away: both eyes' mean red 44 -> 90 for one flip, green and blue unchanged): a flip whose eyes' mean red
 // is 20/255 above the median of the eight flips before it and 15/255 above both of the two after it, green rising at most
 // half as much. It writes the last ProbeRing flips: redframe_<flip>.txt (per flip: what went out, warm share and mean
 // colour of each part) and .rgba (per flip, oldest first, 96 x 32 RGBA: left eye, right eye, panel), and queues the flip
 // for the driver's batch log (takeFlash). The red share alone caught the 901's dark red interior crossing r 96 (four false
 // dumps, mean unchanged). redFrames: those dumps.
 static constexpr UINT ProbeSize=32,ProbeParts=3;static constexpr unsigned ProbeRing=32,ProbeLag=4;
 struct ProbeRecord{std::uint64_t flip=0,tick=0;std::uint32_t flags=0,eyeGap=0,owners=0,quadSource=0;float warm[ProbeParts]{-1,-1,-1},mean[ProbeParts][3]{};std::uint8_t px[ProbeSize*ProbeSize*ProbeParts*4]{};};
 // probe.bin, 24 bytes a flip: flip, tick (ms, low 32 bits), flags, owners drawn, warm share x 254 (left, right, panel; 255 none), mean r g b x 255 of each.
 struct ProbeLog{std::uint32_t flip,tick;std::uint8_t flags,owners,warm[ProbeParts],mean[ProbeParts][3];std::uint8_t pad[2];};static_assert(sizeof(ProbeLog)==24);
 ComPtr<ID3D11Texture2D>probeTarget,probeStaging[ProbeLag];ComPtr<ID3D11RenderTargetView>probeRtv;ComPtr<ID3D11ShaderResourceView>probeQuadView;ComPtr<ID3D11Texture2D>probeQuadSource;
 std::uint64_t probeStagingFlip[ProbeLag]{};unsigned probeNext=0;std::array<ProbeRecord,ProbeRing>probeRecords{};std::uint64_t redFrames=0,lastRedDump=0,probeLogged=0,flashQueue[4]{};FILE*probeFile=nullptr,*tilesFile=nullptr;int probeTiles=-1;
 static bool warmPixel(const std::uint8_t*p){const int r=p[0],g=p[1];return r>=96&&g*8<=r*5;}
 // flags: 1 eyes drawn this flip, 2 eyes held, 4 held with their own views, 8 panel sent, 16 a Main was seen
 void probeSubmit(std::uint64_t flip,std::uint32_t flags,std::uint32_t owners){
  if(!device||!context||!(flags&(1|2|8)))return;auto&r=probeRecords[flip%ProbeRing];r=ProbeRecord{};r.flip=flip;r.tick=GetTickCount64();r.flags=flags;r.eyeGap=eyeGap;r.owners=owners;r.quadSource=std::uint32_t(quadSource);
  if(FAILED(ensureQuadShader()))return;
  if(!probeTarget){D3D11_TEXTURE2D_DESC td{ProbeSize*ProbeParts,ProbeSize,1,1,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},D3D11_USAGE_DEFAULT,D3D11_BIND_RENDER_TARGET,0,0};
   if(FAILED(device->CreateTexture2D(&td,nullptr,probeTarget.put()))||FAILED(device->CreateRenderTargetView(probeTarget.get(),nullptr,probeRtv.put())))return;
   td.Usage=D3D11_USAGE_STAGING;td.BindFlags=0;td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;for(auto&t:probeStaging)if(FAILED(device->CreateTexture2D(&td,nullptr,t.put())))return;}
  const float none[4]{};context->ClearRenderTargetView(probeRtv.get(),none);
  context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);context->IASetInputLayout(nullptr);context->VSSetShader(quadVS.get(),nullptr,0);context->PSSetShader(quadPS.get(),nullptr,0);
  auto*sampler=quadSampler.get();context->PSSetSamplers(0,1,&sampler);auto*rtv=probeRtv.get();context->OMSetRenderTargets(1,&rtv,nullptr);context->OMSetBlendState(nullptr,nullptr,~0u);context->OMSetDepthStencilState(nullptr,0);context->RSSetState(nullptr);
  const auto draw=[&](ID3D11ShaderResourceView*view,unsigned part){if(!view)return;const D3D11_VIEWPORT vp{float(part*ProbeSize),0,float(ProbeSize),float(ProbeSize),0,1};context->RSSetViewports(1,&vp);context->PSSetShaderResources(0,1,&view);context->Draw(3,0);ID3D11ShaderResourceView*clear=nullptr;context->PSSetShaderResources(0,1,&clear);};
  if(flags&(1|2))for(unsigned e=0;e<2;++e){auto&eye=targets[e];if(!eye.resolved)continue;
   if(config.mode!=ModePreviewXR){if(eye.samples>1)context->ResolveSubresource(eye.resolved.get(),0,eye.color.get(),0,eye.format);else context->CopyResource(eye.resolved.get(),eye.color.get());}
   if(!eye.view)device->CreateShaderResourceView(eye.resolved.get(),nullptr,eye.view.put());draw(eye.view.get(),e);}
  if(flags&8&&quadTarget.resolved){if(config.mode!=ModePreviewXR)context->CopyResource(quadTarget.resolved.get(),quadTarget.color.get());
   if(probeQuadSource.get()!=quadTarget.resolved.get()){probeQuadView.reset();probeQuadSource.reset();if(SUCCEEDED(device->CreateShaderResourceView(quadTarget.resolved.get(),nullptr,probeQuadView.put())))probeQuadSource.retain(quadTarget.resolved.get());}
   draw(probeQuadView.get(),2);}
  context->OMSetRenderTargets(0,nullptr,nullptr);
  const unsigned slot=probeNext++%ProbeLag;if(probeStagingFlip[slot])probeCollect(slot,true);context->CopyResource(probeStaging[slot].get(),probeTarget.get());probeStagingFlip[slot]=flip;}
 // Reads the samples of one staging slot (blocking only when the slot is needed again), logs the flip, checks for a flash.
 void probeCollect(unsigned slot,bool wait){
  const std::uint64_t flip=probeStagingFlip[slot];if(!flip)return;D3D11_MAPPED_SUBRESOURCE m{};
  if(context->Map(probeStaging[slot].get(),0,D3D11_MAP_READ,wait?0:D3D11_MAP_FLAG_DO_NOT_WAIT,&m)!=S_OK)return;
  auto&r=probeRecords[flip%ProbeRing];const bool mine=r.flip==flip;constexpr UINT row=ProbeSize*ProbeParts*4;
  if(mine)for(UINT y=0;y<ProbeSize;++y)std::memcpy(r.px+y*row,static_cast<const std::uint8_t*>(m.pData)+y*m.RowPitch,row);
  context->Unmap(probeStaging[slot].get(),0);probeStagingFlip[slot]=0;if(!mine)return;
  const bool sent[ProbeParts]{(r.flags&3)!=0,(r.flags&3)!=0,(r.flags&8)!=0};
  for(unsigned part=0;part<ProbeParts;++part){if(!sent[part])continue;unsigned warm=0;double sum[3]{};
   for(UINT y=0;y<ProbeSize;++y)for(UINT x=0;x<ProbeSize;++x){const auto*q=r.px+y*row+(part*ProbeSize+x)*4;warm+=warmPixel(q);for(int c=0;c<3;++c)sum[c]+=q[c];}
   r.warm[part]=float(warm)/float(ProbeSize*ProbeSize);for(int c=0;c<3;++c)r.mean[part][c]=float(sum[c]/(ProbeSize*ProbeSize*255.0));}
  if(config.outputDirectory[0]&&probeLogged<2000000){
   if(!probeFile)probeFile=_wfopen((std::filesystem::path(reinterpret_cast<const wchar_t*>(config.outputDirectory))/L"probe.bin").c_str(),L"wb");
   if(probeFile){ProbeLog l{};l.flip=std::uint32_t(flip);l.tick=std::uint32_t(r.tick);l.flags=std::uint8_t(r.flags);l.owners=std::uint8_t(std::min<std::uint32_t>(r.owners,255));
    for(unsigned part=0;part<ProbeParts;++part){l.warm[part]=r.warm[part]<0?255:std::uint8_t(r.warm[part]*254+.5f);for(int c=0;c<3;++c)l.mean[part][c]=std::uint8_t(std::clamp(r.mean[part][c],0.f,1.f)*255+.5f);}
    std::fwrite(&l,sizeof l,1,probeFile);if(++probeLogged%512==0)std::fflush(probeFile);}
   // Tests (environment NFS5_PROBE_TILES=1, tools/track_check.py): the samples themselves, flip and flags, then 32 rows of left, right, panel.
   if(probeTiles<0){wchar_t v[8]{};probeTiles=GetEnvironmentVariableW(L"NFS5_PROBE_TILES",v,8)&&v[0]==L'1'?1:0;if(probeTiles)tilesFile=_wfopen((std::filesystem::path(reinterpret_cast<const wchar_t*>(config.outputDirectory))/L"tiles.bin").c_str(),L"wb");}
   if(tilesFile){const std::uint32_t head[2]{std::uint32_t(flip),std::uint32_t(r.flags)};std::fwrite(head,4,2,tilesFile);std::fwrite(r.px,1,sizeof r.px,tilesFile);}}
  // The flip two before this one, now that both after it are in: it and the eight before it (median) need eyes sampled.
  const std::uint64_t at=flip-2;if(flip<12)return;const auto&x=probeRecords[at%ProbeRing];if(x.flip!=at||!(x.flags&3))return;
  bool flash=true;
  for(unsigned part=0;part<2&&flash;++part){float br[8],bg[8];unsigned n=0;
   for(std::uint64_t f=at-8;f<at;++f){const auto&b=probeRecords[f%ProbeRing];if(b.flip==f&&(b.flags&3)&&b.warm[part]>=0){br[n]=b.mean[part][0];bg[n]=b.mean[part][1];++n;}}
   if(n<5){flash=false;break;}std::sort(br,br+n);std::sort(bg,bg+n);const float dr=x.mean[part][0]-br[n/2],dg=x.mean[part][1]-bg[n/2];
   flash=dr>=20/255.f&&dg<=.5f*dr;
   for(std::uint64_t f=at+1;f<=flip&&flash;++f){const auto&b=probeRecords[f%ProbeRing];flash=b.flip==f&&x.mean[part][0]-b.mean[part][0]>=15/255.f;}}
  if(!flash||(lastRedDump&&at<lastRedDump+300))return;
  lastRedDump=at;++redFrames;for(auto&q:flashQueue)if(!q){q=at;break;}if(!config.outputDirectory[0])return;
  const std::uint64_t mark=flip; // the dump runs to the newest flip read
  const auto folder=std::filesystem::path(reinterpret_cast<const wchar_t*>(config.outputDirectory));
  if(FILE*t=_wfopen((folder/(L"redframe_"+std::to_wstring(at)+L".txt")).c_str(),L"w")){
   std::fprintf(t,"flip,tick,eyesDrawn,eyesHeld,heldOwnViews,panelSent,mainSeen,eyeGap,ownersDrawn,panelSource,leftWarm,leftR,leftG,leftB,rightWarm,rightR,rightG,rightB,panelWarm,panelR,panelG,panelB\n");
   for(unsigned k=1;k<=ProbeRing;++k){const auto&b=probeRecords[(mark+k)%ProbeRing];if(!b.flip||b.flip>mark)continue;
    std::fprintf(t,"%llu,%llu,%u,%u,%u,%u,%u,%u,%u,%u",(unsigned long long)b.flip,(unsigned long long)b.tick,b.flags&1,(b.flags>>1)&1,(b.flags>>2)&1,(b.flags>>3)&1,(b.flags>>4)&1,b.eyeGap,b.owners,b.quadSource);
    for(unsigned part=0;part<ProbeParts;++part)std::fprintf(t,",%.3f,%.3f,%.3f,%.3f",b.warm[part],b.mean[part][0],b.mean[part][1],b.mean[part][2]);std::fprintf(t,"\n");}
   std::fclose(t);}
  if(FILE*f=_wfopen((folder/(L"redframe_"+std::to_wstring(at)+L".rgba")).c_str(),L"wb")){for(unsigned k=1;k<=ProbeRing;++k){const auto&b=probeRecords[(mark+k)%ProbeRing];if(b.flip&&b.flip<=mark)std::fwrite(b.px,1,sizeof b.px,f);}std::fclose(f);}}
 HRESULT ensureQuadShader(){HRESULT hr=S_OK;if(!quadVS){using Compile=HRESULT(WINAPI*)(LPCVOID,SIZE_T,LPCSTR,const D3D_SHADER_MACRO*,ID3DInclude*,LPCSTR,LPCSTR,UINT,UINT,ID3DBlob**,ID3DBlob**);auto lib=GetModuleHandleW(L"d3dcompiler_47.dll");if(!lib)lib=GetModuleHandleW(L"d3dcompiler_43.dll");auto compile=lib?reinterpret_cast<Compile>(reinterpret_cast<void*>(GetProcAddress(lib,"D3DCompile"))):nullptr;if(!compile)return E_NOINTERFACE;
   const char shader[]="Texture2D tx:register(t0);SamplerState sm:register(s0);struct O{float4 p:SV_Position;float2 u:TEXCOORD0;};O V(uint i:SV_VertexID){O o;o.u=float2((i<<1)&2,i&2);o.p=float4(o.u*float2(2,-2)+float2(-1,1),0,1);return o;}float4 P(O o):SV_Target{return float4(tx.Sample(sm,o.u).rgb,1);}";
   ComPtr<ID3DBlob>vs,ps,error;if(FAILED(hr=compile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,"V","vs_4_0",D3DCOMPILE_ENABLE_STRICTNESS,0,vs.put(),error.put()))||FAILED(hr=compile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,"P","ps_4_0",D3DCOMPILE_ENABLE_STRICTNESS,0,ps.put(),error.put())))return hr;
   if(FAILED(hr=device->CreateVertexShader(vs->GetBufferPointer(),vs->GetBufferSize(),nullptr,quadVS.put()))||FAILED(hr=device->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,quadPS.put())))return hr;D3D11_SAMPLER_DESC sd{};sd.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;sd.MaxLOD=FLT_MAX;sd.MaxAnisotropy=1;sd.ComparisonFunc=D3D11_COMPARISON_NEVER;if(FAILED(hr=device->CreateSamplerState(&sd,quadSampler.put())))return hr;
  }return hr;}
 // viewport/scissor overrides draw only a sub-rectangle of the desktop (rear-view mirror inset).
 HRESULT menuQuad(ID3D11Texture2D*desktop,ID3D11RenderTargetView*target,UINT width,UINT height,const D3D11_VIEWPORT*viewportOverride=nullptr,const D3D11_RECT*scissor=nullptr){
  HRESULT hr;if(FAILED(hr=ensureQuadShader()))return hr;
  D3D11_TEXTURE2D_DESC td{};desktop->GetDesc(&td);D3D11_TEXTURE2D_DESC old{};if(menuResolved)menuResolved->GetDesc(&old);
  if(!menuResolved||old.Width!=td.Width||old.Height!=td.Height||old.Format!=td.Format){auto desc=td;desc.SampleDesc={1,0};desc.Usage=D3D11_USAGE_DEFAULT;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;desc.CPUAccessFlags=desc.MiscFlags=0;menuView.reset();if(FAILED(hr=device->CreateTexture2D(&desc,nullptr,menuResolved.put()))||FAILED(hr=device->CreateShaderResourceView(menuResolved.get(),nullptr,menuView.put())))return hr;}
  if(td.SampleDesc.Count>1)context->ResolveSubresource(menuResolved.get(),0,desktop,0,td.Format);else context->CopyResource(menuResolved.get(),desktop);
  context->ClearState();context->OMSetRenderTargets(1,&target,nullptr);D3D11_VIEWPORT vp{0,0,float(width),float(height),0,1};if(viewportOverride)vp=*viewportOverride;context->RSSetViewports(1,&vp);
  if(scissor){if(!scissorRaster){D3D11_RASTERIZER_DESC rd{};rd.FillMode=D3D11_FILL_SOLID;rd.CullMode=D3D11_CULL_NONE;rd.DepthClipEnable=TRUE;rd.ScissorEnable=TRUE;if(FAILED(hr=device->CreateRasterizerState(&rd,scissorRaster.put())))return hr;}context->RSSetState(scissorRaster.get());context->RSSetScissorRects(1,scissor);}
  context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);context->VSSetShader(quadVS.get(),nullptr,0);context->PSSetShader(quadPS.get(),nullptr,0);auto*view=menuView.get();auto*sampler=quadSampler.get();context->PSSetShaderResources(0,1,&view);context->PSSetSamplers(0,1,&sampler);context->Draw(3,0);context->OMSetRenderTargets(0,nullptr,nullptr);return S_OK;
 }
 HRESULT snapshot(Slot&s,ID3D11Texture2D*desktop,std::uint64_t flip,const Image&before){
  const auto folder=std::filesystem::path(reinterpret_cast<const wchar_t*>(config.outputDirectory))/(L"preview_owner_"+std::to_wstring(s.owner.identity.ownerSerial)+L"_flip_"+std::to_wstring(flip));if(!std::filesystem::create_directories(folder))return E_FAIL;
  Image after;HRESULT hr=read(device.get(),context.get(),desktop,after);if(FAILED(hr)||before.bytes!=after.bytes)return E_FAIL;
  if(!write(folder/L"owner.bin",&s.owner,sizeof s.owner)||!write(folder/L"desktop_before.rgba",before.bytes.data(),before.bytes.size())||!write(folder/L"desktop_after.rgba",after.bytes.data(),after.bytes.size()))return E_FAIL;
  std::ostringstream json;json<<"{\"version\":1,\"explicitSnapshot\":true,\"fastPath\":true,\"mode\":"<<config.mode<<",\"ownerSerial\":"<<s.owner.identity.ownerSerial<<",\"gameFrame\":"<<s.owner.identity.gameFrame<<",\"packetFrame\":"<<s.flip<<",\"renderFlip\":"<<flip<<",\"commands\":"<<s.entries.size()<<",\"unknownCommands\":"<<s.owner.unknownCommands<<",\"sceneComplete\":false,\"physicalScaleKnown\":false,\"desktopByteExact\":true,\"desktopWidth\":"<<after.width<<",\"desktopHeight\":"<<after.height<<",\"desktopFormat\":"<<after.format<<",\"eyes\":[";
  for(unsigned eye=0;eye<2;++eye){Image image;if(FAILED(hr=read(device.get(),context.get(),targets[eye].color.get(),image)))return hr;if(!write(folder/(L"eye_"+std::to_wstring(eye)+L".rgba"),image.bytes.data(),image.bytes.size()))return E_FAIL;if(eye)json<<',';json<<"{\"width\":"<<image.width<<",\"height\":"<<image.height<<",\"format\":"<<image.format<<"}";}
  // The mirrors' eye images as they are (diagnostics): mirror_<m>_<eye>_<w>x<h>.rgba, m 0 the car's, 1/2 the side mirrors.
  for(unsigned m=0;m<3;++m)for(unsigned eye=0;eye<2;++eye){auto&t=m?sideTargets[m-1][eye]:mirrorTargets[eye];Image image;if(!t.color||FAILED(read(device.get(),context.get(),t.color.get(),image)))continue;
   (void)write(folder/(L"mirror_"+std::to_wstring(m)+L"_"+std::to_wstring(eye)+L"_"+std::to_wstring(image.width)+L"x"+std::to_wstring(image.height)+L".rgba"),image.bytes.data(),image.bytes.size());}
  for(std::size_t n=0;n<s.entries.size();++n){const auto*b=s.packet.batch(n);const auto prefix=folder/(L"command_"+std::to_wstring(n));if(!write(prefix.wstring()+L".bin",&s.entries[n].command,sizeof(Command))||!write(prefix.wstring()+L".vertices",b->vertices.data(),b->vertices.size())||!write(prefix.wstring()+L".indices",b->indices.data(),b->indices.size()*2)||!write(prefix.wstring()+L".state",b->state.data(),b->state.size()))return E_FAIL;}
  json<<"],\"hudRendered\":"<<(lastHudRendered?"true":"false");if(lastHudRendered&&quadTarget.color){Image image;if(FAILED(hr=read(device.get(),context.get(),quadTarget.color.get(),image)))return hr;if(!write(folder/L"hud.rgba",image.bytes.data(),image.bytes.size()))return E_FAIL;json<<",\"hudWidth\":"<<image.width<<",\"hudHeight\":"<<image.height;}json<<",\"textures\":[";for(std::size_t n=0;n<s.packet.textureCount();++n){std::uint64_t identity=0;for(std::size_t k=0;k<s.entries.size();++k){const auto*b=s.packet.batch(k);PipelineState state;std::memcpy(&state,b->state.data(),sizeof state);for(unsigned stage=0;stage<2;++stage)if(b->textures[stage]==n)identity=state.textures[stage].identity;}if(!identity)return E_FAIL;nfs5material::TextureAsset asset;if(FAILED(hr=nfs5material::readbackTexture(context.get(),s.packet,n,identity,asset))||FAILED(hr=nfs5material::writeTexture(folder/("texture_"+std::to_string(n)+".nfmt"),asset)))return hr;if(n)json<<',';json<<"{\"slot\":"<<n<<",\"identity\":"<<identity<<",\"revision\":"<<asset.key.revision<<"}";}
  json<<"]}\n";const auto text=json.str();return write(folder/L"snapshot.json",text.data(),text.size())?S_OK:E_FAIL;
 }
 std::uint32_t status(std::uint32_t code){stats.status=code;if(code!=Ok&&code!=Disabled)++stats.rejected;return code;}
 bool onThread(){return thread&&thread==GetCurrentThreadId();}
 bool waitGPU(){if(!device||!context)return true;D3D11_QUERY_DESC desc{D3D11_QUERY_EVENT,0};ComPtr<ID3D11Query>q;HRESULT result=device->CreateQuery(&desc,q.put());if(FAILED(result))return retirement(result,device->GetDeviceRemovedReason())!=Retirement::Deferred;context->End(q.get());context->Flush();const auto deadline=GetTickCount64()+1500;do{result=context->GetData(q.get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH);const auto state=retirement(result,device->GetDeviceRemovedReason());if(state!=Retirement::Deferred)return true;if(result!=S_FALSE)return false;Sleep(1);}while(GetTickCount64()<deadline);return false;}
 bool clear(){if(xrPrepared&&!waitGPU()){xrPaused=true;retirementDeferred=true;return false;}if(probeFile){std::fclose(probeFile);probeFile=nullptr;}for(auto&s:slots)s.clear();recording=-1;retireXR();hud.reset();materialCache.clear();frozen.clear();frozenBytes=0;for(auto&t:targets)t.reset();quadTarget.reset();dash.reset();quadVS.reset();quadPS.reset();quadSampler.reset();menuView.reset();menuResolved.reset();xr.shutdown();xrPrepared=false;anchor.invalidate();anchorSpace=0;native.shutdown();scratch.reset();context1.reset();device1.reset();context.reset();device.reset();thread=0;lastOwner=0;return true;}
 HRESULT initialize(ID3D11Device*d,ID3D11DeviceContext*c){
  if(device.get()==d&&context.get()==c&&scratch)return S_OK;
  if(device||!d||!c||c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)return E_INVALIDARG;
  HRESULT hr=d->QueryInterface(__uuidof(ID3D11Device1),reinterpret_cast<void**>(device1.put()));if(FAILED(hr))return hr;
  if(FAILED(hr=c->QueryInterface(__uuidof(ID3D11DeviceContext1),reinterpret_cast<void**>(context1.put()))))return hr;
  auto level=d->GetFeatureLevel();D3D_FEATURE_LEVEL selected{};
  if(FAILED(hr=device1->CreateDeviceContextState(0,&level,1,D3D11_SDK_VERSION,__uuidof(ID3D11Device),&selected,scratch.put())))return hr;
  if(FAILED(hr=native.initialize(d,c)))return hr;device.retain(d);context.retain(c);return S_OK;
 }
 HRESULT render(Slot&s,ID3D11Texture2D*desktop,std::uint64_t atFlip){
  if(!s.packet.sealed()||s.entries.empty()||s.entries.size()!=s.packet.batchCount())return E_INVALIDARG;
  const auto folder=std::filesystem::path(reinterpret_cast<const wchar_t*>(config.outputDirectory))/ (L"owner_"+std::to_wstring(s.owner.identity.ownerSerial)+L"_flip_"+std::to_wstring(atFlip));
  if(!std::filesystem::create_directories(folder))return E_FAIL;
  StateProof stateBefore(context.get());Image before,after;HRESULT hr=read(device.get(),context.get(),desktop,before);if(FAILED(hr))return hr;
  if(!write(folder/L"desktop_before.rgba",before.bytes.data(),before.bytes.size())||!write(folder/L"owner.bin",&s.owner,sizeof(s.owner)))return E_FAIL;
  std::vector<nfs5material::MaterialSnapshot> materials(s.entries.size());
  for(std::size_t n=0;n<s.entries.size();++n)if(FAILED(hr=nfs5material::buildStrictMaterial(materials[n],device.get(),s.packet,n,{s.entries[n].attributes,true})))return hr;
  ComPtr<ID3D11Texture2D>color,depth;ComPtr<ID3D11RenderTargetView>rtv;ComPtr<ID3D11DepthStencilView>dsv;
  D3D11_TEXTURE2D_DESC td{config.width,config.height,1,1,DXGI_FORMAT_R8G8B8A8_UNORM,{config.samples,0},D3D11_USAGE_DEFAULT,D3D11_BIND_RENDER_TARGET,0,0};
  if(FAILED(hr=device->CreateTexture2D(&td,nullptr,color.put()))||FAILED(hr=device->CreateRenderTargetView(color.get(),nullptr,rtv.put())))return hr;
  td.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;td.BindFlags=D3D11_BIND_DEPTH_STENCIL;if(FAILED(hr=device->CreateTexture2D(&td,nullptr,depth.put()))||FAILED(hr=device->CreateDepthStencilView(depth.get(),nullptr,dsv.put())))return hr;
  ComPtr<ID3D11InfoQueue>debug;device->QueryInterface(__uuidof(ID3D11InfoQueue),reinterpret_cast<void**>(debug.put()));const auto messageStart=debug?debug->GetNumStoredMessagesAllowedByRetrievalFilter():0;
  std::array<Image,2>eyes;unsigned errors=0,warnings=0;
  {Swap swap(context1.get(),scratch.get());if(!swap.active)return E_FAIL;
   context->ClearState();
   const float bg[]{0,0,0,1};D3D11_VIEWPORT vp{0,0,float(config.width),float(config.height),0,1};D3D11_RECT sc{0,0,LONG(config.width),LONG(config.height)};
   for(unsigned eye=0;eye<2;++eye){ID3D11RenderTargetView*target=rtv.get();context->OMSetRenderTargets(1,&target,dsv.get());context->RSSetViewports(1,&vp);context->RSSetScissorRects(1,&sc);context->ClearRenderTargetView(target,bg);context->ClearDepthStencilView(dsv.get(),D3D11_CLEAR_DEPTH|D3D11_CLEAR_STENCIL,1,0);
    for(std::size_t n=0;n<s.entries.size();++n){const auto&b=*s.packet.batch(n);auto t=s.entries[n].transforms;std::memcpy(t.eyeFromWorld.m,s.owner.eyes[eye].eyeFromSource,64);std::memcpy(t.clipFromEye.m,s.owner.eyes[eye].clipFromEye,64);t.sourceClipStage[0]=s.owner.eyes[eye].nearZ;t.sourceClipStage[1]=s.owner.eyes[eye].farZ;
     DrawInput in{s.flip,reinterpret_cast<const NativeVertex*>(b.vertices.data()),b.vertexCount,b.indices.data(),b.indices.size(),IndexFormat::U16,b.primitiveSize};if(FAILED(hr=native.draw(in,t,materials[n].material())))return hr;
    }
    if(FAILED(hr=read(device.get(),context.get(),color.get(),eyes[eye])))return hr;
   }
   context->ClearState(); // Release native-only bindings while the private state is active.
   swap.restore();++stats.restored;
  }
  StateProof stateAfter(context.get());if(!(stateBefore==stateAfter))return E_FAIL;
  if(FAILED(hr=read(device.get(),context.get(),desktop,after)))return hr;
  if(before.bytes!=after.bytes)return E_FAIL;
  if(!write(folder/L"desktop_after.rgba",after.bytes.data(),after.bytes.size()))return E_FAIL;
  for(unsigned eye=0;eye<2;++eye)if(!write(folder/(L"eye_"+std::to_wstring(eye)+L".rgba"),eyes[eye].bytes.data(),eyes[eye].bytes.size()))return E_FAIL;
  if(debug){for(UINT64 n=messageStart;n<debug->GetNumStoredMessagesAllowedByRetrievalFilter();++n){SIZE_T bytes=0;debug->GetMessage(n,nullptr,&bytes);std::vector<std::uint8_t>b(bytes);auto*m=reinterpret_cast<D3D11_MESSAGE*>(b.data());if(SUCCEEDED(debug->GetMessage(n,m,&bytes))){warnings+=m->Severity==D3D11_MESSAGE_SEVERITY_WARNING;errors+=m->Severity==D3D11_MESSAGE_SEVERITY_ERROR||m->Severity==D3D11_MESSAGE_SEVERITY_CORRUPTION;}}}
  std::ostringstream json;json<<"{\"version\":1,\"ownerSerial\":"<<s.owner.identity.ownerSerial<<",\"session\":"<<s.owner.identity.session<<",\"gameFrame\":"<<s.owner.identity.gameFrame<<",\"backendPacketFrame\":"<<s.flip<<",\"renderAtFlip\":"<<atFlip<<",\"commands\":"<<s.entries.size()<<",\"unknownCommands\":"<<s.owner.unknownCommands<<",\"backendRejectedCommands\":"<<s.rejected<<",\"sceneComplete\":false,\"XReligible\":false,\"desktopByteExact\":true,\"contextStateRestored\":true,\"width\":"<<config.width<<",\"height\":"<<config.height<<",\"samples\":"<<config.samples<<",\"desktopWidth\":"<<before.width<<",\"desktopHeight\":"<<before.height<<",\"desktopFormat\":"<<before.format<<",\"debugAvailable\":"<<(debug?"true":"false")<<",\"debugWarnings\":"<<warnings<<",\"debugErrors\":"<<errors<<",\"textureGenerations\":[";
  for(std::size_t n=0;n<s.packet.textureCount();++n){std::uint64_t identity=0;for(std::size_t k=0;k<s.entries.size();++k){const auto*b=s.packet.batch(k);PipelineState ps;std::memcpy(&ps,b->state.data(),sizeof ps);for(unsigned st=0;st<2;++st)if(b->textures[st]==n){if(identity&&identity!=ps.textures[st].identity)return E_FAIL;identity=ps.textures[st].identity;}}if(!identity)return E_FAIL;
   nfs5material::TextureAsset asset;if(FAILED(hr=nfs5material::readbackTexture(context.get(),s.packet,n,identity,asset)))return hr;auto name="texture_"+std::to_string(n)+".nfmt";if(FAILED(hr=nfs5material::writeTexture(folder/name,asset)))return hr;if(n)json<<',';json<<"{\"slot\":"<<n<<",\"identity\":"<<identity<<",\"revision\":"<<asset.key.revision<<",\"file\":\""<<name<<"\"}";
  }
  json<<"],\"draws\":[";
  for(std::size_t n=0;n<s.entries.size();++n){const auto&cmd=s.entries[n].command;const auto*b=s.packet.batch(n);if(n)json<<',';json<<"{\"index\":"<<n<<",\"drawEvidence\":"<<cmd.drawEvidence<<",\"programSerial\":"<<cmd.programSerial<<",\"producerSerial\":"<<cmd.producerSerial<<",\"tableProofId\":"<<cmd.tableProofId<<",\"attributeNode\":"<<cmd.attributeNode<<",\"rawEffects\":"<<cmd.rawEffects<<",\"vertices\":"<<cmd.vertexCount<<",\"indices\":"<<cmd.indexCount<<"}";
   const auto prefix=folder/(L"command_"+std::to_wstring(n));if(!write(prefix.wstring()+L".bin",&cmd,sizeof cmd)||!write(prefix.wstring()+L".vertices",b->vertices.data(),b->vertices.size())||!write(prefix.wstring()+L".indices",b->indices.data(),b->indices.size()*2)||!write(prefix.wstring()+L".state",b->state.data(),b->state.size()))return E_FAIL;
  }
  json<<"]}\n";const auto text=json.str();if(!write(folder/L"result.json",text.data(),text.size()))return E_FAIL;
  return errors||warnings?E_FAIL:S_OK;
 }
};
Consumer::Consumer(std::uintptr_t proc):impl_(std::make_unique<Impl>(proc)){}Consumer::~Consumer(){if(impl_&&!impl_->clear()){(void)impl_.release();}}
std::uint32_t Consumer::locate(Owner&out,ID3D11Device*d,ID3D11DeviceContext*c,const nfw_backend::Snapshot&cpu){auto&p=*impl_;if(!p.config.enabled||p.config.mode==ModeDiagnostic)return Disabled;
 if(!identity(out.identity)||out.identity.session!=p.config.session||(out.known&CameraKnown)==0||!nfs5_material::validBackend(cpu)||cpu.thread!=out.identity.thread||cpu.thread!=GetCurrentThreadId())return WrongOwner;
 if(p.thread&&!p.onThread())return WrongThread;p.mainSeen=true;if(p.retirementDeferred)return NotReady;p.xrPaused=false;
 if(p.config.mode==ModePreviewDesktop){out.known=CameraKnown|Diagnostic;out.rigSerial=out.identity.ownerSerial;out.rigSource=1;out.physicalScaleKnown=0;out.worldUnitsPerMeter=0;out.xr={};for(unsigned eye=0;eye<2;++eye){auto&e=out.eyes[eye];std::fill(std::begin(e.eyeFromSource),std::end(e.eyeFromSource),0);for(unsigned k=0;k<4;++k)e.eyeFromSource[k*4+k]=1;e.eyeFromSource[3]=eye?-.032f:.032f;Matrix4 projection;projectionPositiveZ(eye?1.1f:1.2f,eye?1.2f:1.1f,1,1,p.config.eyeNear,p.config.eyeFar,projection);std::memcpy(e.clipFromEye,projection.m,64);e.nearZ=p.config.eyeNear;e.farZ=p.config.eyeFar;}return Ok;}
 if(p.recording>=0)return Busy;if(FAILED(p.initialize(d,c)))return Device;p.thread=GetCurrentThreadId();Swap swap(p.context1.get(),p.scratch.get());if(!swap.active)return Device;
 if(!p.ensureXR())return NotReady;const bool early=p.xr.frameActive()&&p.earlyFrame;p.earlyFrame=false;
 if(p.xr.frameActive()&&!early){if(baseSame(out.identity,p.locatedOwner.identity)){out=p.locatedOwner;return Ok;}return Busy;}
 if(!early){const auto result=p.xr.beginFrame(p.xrFrame);p.stats.xrLastResult=result;p.stats.xrSessionState=p.xr.sessionState();if(p.xrFrame.token){++p.stats.xrWaited;++p.stats.xrBegun;}if(XR_FAILED(result)){++p.stats.xrErrors;return NotReady;}}
 if(!p.xrFrame.shouldRender||(p.xr.sessionState()!=XR_SESSION_STATE_FOCUSED&&!nfs5xr::XrD3D11Bridge::forceRender()))return NotReady;
 p.syncAnchorSpace();
 const auto&head=p.xrFrame.headPose;vr_dx11::pose::Pose hp{{head.orientation.x,head.orientation.y,head.orientation.z,head.orientation.w},{head.position.x,head.position.y,head.position.z}};
 if(p.recenterPending||!p.anchor.valid()){if(!p.anchor.recenter(hp,true,true))return NotReady;p.recenterPending=false;}
 {const auto&v=p.xrFrame.views[0].fov;const float deg=57.29578f;const float all[11]={head.orientation.x,head.orientation.y,head.orientation.z,head.orientation.w,head.position.x,head.position.y,head.position.z,v.angleLeft*deg,v.angleRight*deg,v.angleUp*deg,v.angleDown*deg};std::copy(all,all+11,p.shownView);}
 p.lastHead=hp;p.lastHeadValid=true;const bool follow=p.cameraFollow&&p.appliedValid&&p.cameraAnchor.setFull(p.appliedCamera);const auto&eyeAnchor=follow?p.cameraAnchor:p.anchor;
 for(unsigned eye=0;eye<2;++eye){const auto&v=p.xrFrame.views[eye];vr_dx11::pose::Pose pose{{v.pose.orientation.x,v.pose.orientation.y,v.pose.orientation.z,v.pose.orientation.w},{v.pose.position.x,v.pose.position.y,v.pose.position.z}};float transform[3][4];if(!eyeAnchor.eyeFromSource(pose,true,true,1.0/p.config.positionUnitsPerMeter,transform))return NotReady;auto&e=out.eyes[eye];std::fill(std::begin(e.eyeFromSource),std::end(e.eyeFromSource),0);for(unsigned r=0;r<3;++r)for(unsigned col=0;col<4;++col)e.eyeFromSource[r*4+col]=transform[r][col];e.eyeFromSource[15]=1;Matrix4 projection;if(FAILED(projectionPositiveZ(-std::tan(v.fov.angleLeft),std::tan(v.fov.angleRight),-std::tan(v.fov.angleDown),std::tan(v.fov.angleUp),p.config.eyeNear,p.config.eyeFar,projection)))return NotReady;std::memcpy(e.clipFromEye,projection.m,64);e.nearZ=p.config.eyeNear;e.farZ=p.config.eyeFar;}
 out.known=CameraKnown|XRLocated;out.rigSerial=p.xrFrame.token;out.rigSource=2;out.physicalScaleKnown=0;out.worldUnitsPerMeter=p.config.positionUnitsPerMeter;out.xr={p.xrFrame.token,p.xrFrame.predictedDisplayTime,p.xrFrame.spaceGeneration,FrameBegun|ShouldRender|OrientationValid|PositionValid|Focused,0};p.locatedOwner=out;p.locatedFlip=cpu.flip;++p.stats.xrLocated;return Ok;
}
// Wait for and begin the next XR frame before the game builds it (render hook): the frame
// interpolation time and the camera-follow head pose then belong to this display frame.
std::uint32_t Consumer::xrBegin(ID3D11Device*d,ID3D11DeviceContext*c){auto&p=*impl_;if(!p.config.enabled||p.config.mode!=ModePreviewXR)return Disabled;if(p.thread&&!p.onThread())return WrongThread;
 if(p.retirementDeferred||p.xrPaused)return NotReady;if(p.recording>=0)return Busy;if(FAILED(p.initialize(d,c)))return Device;p.thread=GetCurrentThreadId();Swap swap(p.context1.get(),p.scratch.get());if(!swap.active)return Device;
 if(!p.ensureXR())return NotReady;if(p.xr.frameActive())return Busy;const auto result=p.xr.beginFrame(p.xrFrame);p.stats.xrLastResult=result;p.stats.xrSessionState=p.xr.sessionState();if(p.xrFrame.token){++p.stats.xrWaited;++p.stats.xrBegun;}if(XR_FAILED(result)){++p.stats.xrErrors;return NotReady;}
 p.earlyFrame=true;if(!p.xrFrame.shouldRender||(p.xr.sessionState()!=XR_SESSION_STATE_FOCUSED&&!nfs5xr::XrD3D11Bridge::forceRender()))return NotReady;p.syncAnchorSpace();
 const auto&head=p.xrFrame.headPose;p.lastHead={{head.orientation.x,head.orientation.y,head.orientation.z,head.orientation.w},{head.position.x,head.position.y,head.position.z}};p.lastHeadValid=true;return Ok;}
bool Consumer::controller(float out[ControllerValues],char*profile,unsigned profileBytes)const{auto&p=*impl_;std::fill(out,out+ControllerValues,0.f);if(profile&&profileBytes)profile[0]=0;if(p.config.mode!=ModePreviewXR||(p.thread&&!p.onThread()))return false;
 const auto&c=p.xr.controller();if(profile&&profileBytes){std::strncpy(profile,c.profile,profileBytes-1);profile[profileBytes-1]=0;}if(!c.valid)return false;
 out[0]=1;out[1]=c.leftStick[0];out[2]=c.leftStick[1];out[3]=c.rightStick[0];out[4]=c.rightStick[1];out[5]=c.leftTrigger;out[6]=c.rightTrigger;out[7]=c.leftGrip;out[8]=c.rightGrip;out[9]=float(c.buttons);
 // Menu pointer: the right-hand aim ray against the room-fixed 2D screen (anchor + hudDistance ahead,
 // hudWidth wide, the quad image's aspect), as u,v across the screen image.
 vr_dx11::pose::Pose screen;if(c.aimValid&&p.quadTarget.width&&p.quadTarget.height&&p.anchor.ahead(p.config.hudDistanceMeters,screen)){
  auto rotate=[](double x,double y,double z,double w,const double v[3],double o[3]){const double tx=2*(y*v[2]-z*v[1]),ty=2*(z*v[0]-x*v[2]),tz=2*(x*v[1]-y*v[0]);o[0]=v[0]+w*tx+(y*tz-z*ty);o[1]=v[1]+w*ty+(z*tx-x*tz);o[2]=v[2]+w*tz+(x*ty-y*tx);};
  const auto&sq=screen.orientation;const double ex[3]{1,0,0},ey[3]{0,1,0},ez[3]{0,0,1},fwd[3]{0,0,-1};double right[3],up[3],normal[3],dir[3];
  rotate(sq.x,sq.y,sq.z,sq.w,ex,right);rotate(sq.x,sq.y,sq.z,sq.w,ey,up);rotate(sq.x,sq.y,sq.z,sq.w,ez,normal);rotate(c.aim.orientation.x,c.aim.orientation.y,c.aim.orientation.z,c.aim.orientation.w,fwd,dir);
  const double org[3]{c.aim.position.x,c.aim.position.y,c.aim.position.z},ctr[3]{screen.position.x,screen.position.y,screen.position.z};
  const double denom=dir[0]*normal[0]+dir[1]*normal[1]+dir[2]*normal[2];
  if(std::abs(denom)>1e-6){const double t=((ctr[0]-org[0])*normal[0]+(ctr[1]-org[1])*normal[1]+(ctr[2]-org[2])*normal[2])/denom;
   if(t>0){double d[3];for(int i=0;i<3;++i)d[i]=org[i]+dir[i]*t-ctr[i];const double width=p.config.hudWidthMeters,height=width*double(p.quadTarget.height)/double(p.quadTarget.width);
    const double u=(d[0]*right[0]+d[1]*right[1]+d[2]*right[2])/width+.5,v=.5-(d[0]*up[0]+d[1]*up[1]+d[2]*up[2])/height;
    out[13]=float(u);out[14]=float(v);for(int i=0;i<4;++i)out[15+i]=p.quadMap[i];out[19]=p.quadSource; // pointer trace
    const double gx=(u-p.quadMap[0])/p.quadMap[2],gy=(v-p.quadMap[1])/p.quadMap[3]; // quad image -> game screen
    // A ray up to 15% of the screen past its edge holds the cursor on that edge: controls along the border (the
    // replay bar at the bottom) are reached by overshooting instead of a pixel-exact aim that slips off the screen.
    // The bottom edge stops 6 of 480 lines short: the game's arrow hangs below its tip and on the last line it was
    // all off the screen (the cursor seemed to leave the screen).
    constexpr double margin=.15,bottom=1-6.0/480;
    if(gx>=-margin&&gx<=1+margin&&gy>=-margin&&gy<=1+margin&&p.quadMap[2]>0&&p.quadMap[3]>0){out[10]=1;out[11]=float(std::clamp(gx,0.0,1.0));out[12]=float(std::clamp(gy,0.0,bottom));}}}}
 return true;}
std::uint32_t Consumer::recenter(){auto&p=*impl_;if(p.thread&&!p.onThread())return WrongThread;p.recenterPending=true;return Ok;}
std::uint32_t Consumer::requestSnapshot(){auto&p=*impl_;if(p.thread&&!p.onThread())return WrongThread;if(!p.config.outputDirectory[0])return Invalid;p.snapshotPending=true;return Ok;}
std::uint32_t Consumer::presentationDomain(std::uint32_t domain,std::uint64_t scope){auto&p=*impl_;if(p.thread&&!p.onThread())return WrongThread;if(domain>2||(domain&&!scope))return Invalid;if(domain==2){if(scope!=p.hudScope)return WrongOwner;p.hud.discard();p.hudInvalid=true;}else{if(!p.hud.setDomain(domain,scope))return Invalid;if(domain)p.hudScope=scope;}++p.stats.hudDomainCalls;return Ok;}
bool Consumer::hudActive()const{return impl_->config.enabled&&impl_->config.mode!=ModeDiagnostic&&!impl_->hudInvalid&&impl_->hud.active();}
void Consumer::captureHud(const void*v,const nfw_backend::Snapshot&s,ID3D11Device*d,ID3D11DeviceContext*c,ID3D11Texture2D*const textures[2]){auto&p=*impl_;if(!hudActive())return;if(p.thread&&!p.onThread())return;if(SUCCEEDED(p.initialize(d,c))){p.thread=GetCurrentThreadId();if(SUCCEEDED(p.hud.captureTriangle(v,s,d,c,textures)))++p.stats.hudTriangles;else ++p.stats.hudRejected;}}
std::uint32_t Consumer::stopXR(){auto&p=*impl_;if(p.thread&&!p.onThread())return WrongThread;if(p.recording>=0)return Busy;for(auto&s:p.slots)if(s.state==Slot::Ready)return Busy;
 if(p.context1&&p.scratch){Swap swap(p.context1.get(),p.scratch.get());p.retireXR();p.context->ClearState();if(!p.waitGPU()){p.xrPaused=true;p.retirementDeferred=true;return Busy;}}p.xr.shutdown();p.xrPrepared=false;p.retirementDeferred=false;p.anchor.invalidate();p.anchorSpace=0;p.hud.discard();p.xrPaused=true;return Ok;
}
std::uint32_t Consumer::configure(const Config&c){auto&p=*impl_;if(p.thread&&!p.onThread())return WrongThread;if(c.version!=Version||c.bytes!=sizeof c||c.width<16||c.height<16||c.width>4096||c.height>4096||(c.samples!=1&&c.samples!=2&&c.samples!=4)||(c.mode==ModeDiagnostic&&(!c.maxRenderedOwners||c.maxRenderedOwners>32))||!c.maxCommands||c.maxCommands>MaxCommands||!c.session||(c.mode==ModeDiagnostic&&!c.outputDirectory[0])||c.outputDirectory[259]||c.mode>ModePreviewDesktop||!std::isfinite(c.positionUnitsPerMeter)||c.positionUnitsPerMeter<=0||!std::isfinite(c.eyeNear)||!std::isfinite(c.eyeFar)||c.eyeNear<=0||c.eyeFar<=c.eyeNear||!std::isfinite(c.renderScale)||c.renderScale<.25f||c.renderScale>1.5f||!std::isfinite(c.hudWidthMeters)||!std::isfinite(c.hudDistanceMeters)||c.hudWidthMeters<.2f||c.hudWidthMeters>5||c.hudDistanceMeters<.3f||c.hudDistanceMeters>10)return p.status(BadAbi);if(p.recording>=0||p.xr.frameActive())return p.status(Busy);for(auto&s:p.slots)if(s.state!=Slot::Empty)return p.status(Busy);if(p.config.session!=c.session)p.lastOwner=0;p.config=c;p.xrPaused=false;p.stats={};return p.status(c.enabled?Ok:Disabled);}
std::uint32_t Consumer::begin(const Owner&o,ID3D11Device*d,ID3D11DeviceContext*c,const nfw_backend::Snapshot&cpu){auto&p=*impl_;if(!p.config.enabled||(p.config.mode==ModeDiagnostic&&p.stats.rendered>=p.config.maxRenderedOwners))return p.status(Disabled);if(!owner(o,false)||o.identity.session!=p.config.session||o.rigSource!=(p.config.mode==ModePreviewXR?2u:1u))return p.status(BadAbi);if(p.config.mode==ModePreviewXR&&(!p.xr.frameActive()||o.xr.frameSerial!=p.xrFrame.token||!baseSame(o.identity,p.locatedOwner.identity)||!rigSame(o,p.locatedOwner)))return p.status(WrongOwner);if(o.identity.thread!=GetCurrentThreadId()||!nfs5_material::validBackend(cpu)||cpu.thread!=o.identity.thread)return p.status(WrongThread);if(p.thread&&!p.onThread())return WrongThread;p.mainSeen=true;if(p.recording>=0)return p.status(Busy);if(o.identity.ownerSerial<=p.lastOwner)return p.status(WrongOwner);int slot=-1;for(unsigned n=0;n<MaxOwners;++n)if(p.slots[n].state==Slot::Empty){slot=int(n);break;}if(slot<0){++p.stats.overflow;return p.status(Budget);}if(FAILED(p.initialize(d,c)))return p.status(Device);p.thread=GetCurrentThreadId();auto&s=p.slots[slot];s.owner=o;s.flip=cpu.flip;if(FAILED(s.packet.initialize(d,c))||FAILED(s.packet.begin(cpu.flip,{32u*1024u*1024u,128u*1024u*1024u,p.config.maxCommands,512})))return p.status(Device);s.entries.reserve(p.config.maxCommands);s.state=Slot::Recording;p.recording=slot;p.tlCleared=false;p.lastOwner=o.identity.ownerSerial;++p.stats.begun;return p.status(Ok);}
std::uint32_t Consumer::bind(const Owner&o){auto&p=*impl_;if(!p.onThread())return WrongThread;if(p.recording<0)return p.status(NotReady);auto&s=p.slots[p.recording];if(!owner(o,true)||!baseSame(s.owner.identity,o.identity)||!rigSame(s.owner,o)||(s.state==Slot::Bound&&!same(s.owner.identity,o.identity)))return p.status(WrongOwner);s.owner=o;s.state=Slot::Bound;++p.stats.bound;return p.status(Ok);}
std::uint32_t Consumer::append(const Command&cmd,const nfw_backend::Snapshot&cpu,ID3D11Texture2D*const textures[2]){auto&p=*impl_;if(!p.onThread())return WrongThread;if(p.recording<0)return p.status(NotReady);auto&s=p.slots[p.recording];const auto fail=[&](unsigned code){++s.rejected;return p.status(code);};if(cmd.version!=Version||cmd.bytes!=sizeof cmd)return fail(BadAbi);if(s.state!=Slot::Bound||!same(cmd.owner,s.owner.identity)||!nfs5_material::validBackend(cpu)||cpu.flip!=s.flip||cpu.thread!=cmd.owner.thread||std::memcmp(cmd.rawA,s.owner.rawA,64))return fail(WrongOwner);
 if(!cmd.programSerial||!cmd.producerSerial||!cmd.drawEvidence||cmd.drawEvidence<=s.lastDraw||!cmd.tableProofId||!cmd.program||!cmd.argumentTable||!cmd.producerNode||!cmd.attributeNode||cmd.vertexCount<3||cmd.vertexCount>MaxVertices||!cmd.indexCount||cmd.indexCount>MaxIndices||cmd.indexCount%3||cmd.primitiveSize!=3||!cmd.verticesAddress||!cmd.indicesAddress||cmd.knownAttributes&~15u||cmd.normalization<1||cmd.normalization>3)return fail(Invalid);
 if((cmd.rawEffects!=0&&!(cmd.rawEffects==8&&cmd.effectProof==Mode2AA0AF0MaterialOnly))||(cmd.rawEffects==0&&cmd.effectProof!=NoEffects)||cpu.twoUV||cpu.fogTableActive||cpu.whiteDiffuse>1)return fail(Unknown);
 // Original whole-pool direct strips bypass PushVertex. Its per-vertex bias
 // and white-diffuse treatment is not the list/partial-strip treatment above.
 // Until that separate path is implemented, keep these cases unknown.
 if(cmd.normalization==StripDirectEven012Odd102&&(cpu.whiteDiffuse||cpu.depthBias!=0))return fail(Unknown);
 if(cmd.rawEffects==8&&(cmd.passOrdinal>1||cpu.render[dx11z::rs::ZWRITEENABLE]!=cmd.passOrdinal))return fail(Unknown);
 if(s.entries.size()>=p.config.maxCommands)return fail(Budget);PipelineState state;if(!nfs5_material::buildPipeline(cpu,cmd.drawEvidence,state)||!nfs5material::knownFogMode(state))return fail(Unknown);const unsigned known=attrs(cmd.knownAttributes)|(cpu.whiteDiffuse?2:0);if(nfs5material::requiredAttributes(state)&~known)return fail(Unknown);
 if constexpr(sizeof(void*)==4)if(cmd.verticesAddress>>32||cmd.indicesAddress>>32)return fail(Invalid);
 std::array<Vertex36,MaxVertices> vertexCopy{};std::array<std::uint32_t,MaxIndices> indexCopy{};SIZE_T copied=0;
 const auto vertexBytes=std::size_t(cmd.vertexCount)*sizeof(Vertex36),indexBytes=std::size_t(cmd.indexCount)*sizeof(std::uint32_t);
 if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(static_cast<std::uintptr_t>(cmd.verticesAddress)),vertexCopy.data(),vertexBytes,&copied)||copied!=vertexBytes)return fail(Invalid);
 copied=0;if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(static_cast<std::uintptr_t>(cmd.indicesAddress)),indexCopy.data(),indexBytes,&copied)||copied!=indexBytes)return fail(Invalid);
 const auto*vertices=vertexCopy.data();const auto*indices=indexCopy.data();
 std::vector<std::uint16_t>ix(cmd.indexCount);for(unsigned n=0;n<cmd.indexCount;++n){if(indices[n]>=cmd.vertexCount)return fail(Invalid);ix[n]=static_cast<std::uint16_t>(indices[n]);}for(unsigned n=0;n<cmd.vertexCount;++n){for(float v:vertices[n].xyz)if(!std::isfinite(v))return fail(Invalid);if(cmd.knownAttributes&1)for(float v:vertices[n].uv0)if(!std::isfinite(v))return fail(Invalid);if(cmd.knownAttributes&2)for(float v:vertices[n].uv1)if(!std::isfinite(v))return fail(Invalid);}
 Entry entry;entry.command=cmd;entry.command.verticesAddress=entry.command.indicesAddress=0;entry.attributes=known;auto&t=entry.transforms;
 for(unsigned row=0;row<4;++row)for(unsigned col=0;col<4;++col){double value=0;for(unsigned k=0;k<4;++k)value+=double(f(cmd.rawA[row+4*k]))*double(f(cmd.rawB[k+4*col]));t.worldFromLocal.m[row*4+col]=float(value*(row==2?-1:1));}if(!matrix(t.worldFromLocal.m))return fail(Invalid);
 const float nearZ=f(cmd.sourceNearBits),farZ=f(cmd.sourceFarBits),dc=f(cmd.depthScaleBits),e0=f(cmd.depthOffsetBits),bias=f(cmd.engineBiasBits);if(!std::isfinite(nearZ)||!std::isfinite(farZ)||!std::isfinite(dc)||!std::isfinite(e0)||!std::isfinite(bias)||nearZ<=0||farZ<=nearZ)return fail(Invalid);
 t.sourceClipStage[0]=nearZ;t.sourceClipStage[1]=farZ;t.sourceClipStage[2]=bias+cpu.depthBias;t.sourceClipStage[3]=1;t.legacyDepth[0]=dc;t.legacyDepth[1]=e0;t.legacyDepth[2]=bias;t.legacyDepth[3]=cpu.depthBias;t.vertexTreatment[0]=float(cpu.whiteDiffuse);
 vr_dx11::packet::BatchInput b;b.frame=s.flip;b.primitiveSize=3;b.vertices=vertices;b.vertexCount=cmd.vertexCount;b.vertexStride=36;b.indices=ix.data();b.indexCount=ix.size();b.state=&state;b.stateSize=sizeof state;b.source=&entry.command;b.sourceSize=sizeof cmd;
 for(unsigned st=0;st<2;++st)if(state.textureMask&(1u<<st)){if(!textures[st])return fail(Unknown);b.textures[st]={textures[st],state.textures[st].revision};if(p.config.mode!=ModeDiagnostic&&FAILED(p.freeze(textures[st],state.textures[st],b.textures[st])))return fail(Budget);}const auto before=s.packet.textureCount();if(FAILED(s.packet.append(b)))return fail(Budget);if(p.config.mode==ModeDiagnostic)p.stats.textureClones+=s.packet.textureCount()-before;s.entries.push_back(entry);s.lastDraw=cmd.drawEvidence;++p.stats.appended;return p.status(Ok);
}
std::uint32_t Consumer::end(const Owner&o){auto&p=*impl_;if(o.version==Version){std::memcpy(p.lastEyes,o.eyes,sizeof p.lastEyes);p.lastEyesValid=true;}if(!p.onThread())return WrongThread;if(p.recording<0)return p.status(NotReady);auto&s=p.slots[p.recording];if(!owner(o,true)||(o.known&Closed)==0||!same(o.identity,s.owner.identity)||!rigSame(o,s.owner))return p.status(WrongOwner);s.owner=o;if(s.rejected)s.owner.known|=Partial;
 if(p.tlEyes&&s.entries.empty()){s.state=Slot::Ready;p.recording=-1;++p.stats.ended;return p.status(Ok);} // TL eyes were drawn during Main
 if(s.entries.empty()||FAILED(s.packet.seal())){s.clear();p.recording=-1;return p.status(Unknown);}s.state=Slot::Ready;p.recording=-1;++p.stats.ended;return p.status(Ok);}
std::uint32_t Consumer::abort(std::uint64_t session,std::uint64_t ownerSerial){auto&p=*impl_;if(!p.onThread())return WrongThread;for(unsigned n=0;n<MaxOwners;++n)if(p.slots[n].state!=Slot::Empty&&p.slots[n].owner.identity.session==session&&p.slots[n].owner.identity.ownerSerial==ownerSerial){p.slots[n].clear();if(p.recording==int(n))p.recording=-1;return p.status(Ok);}return p.status(NotReady);}
void Consumer::flip(ID3D11Device*d,ID3D11DeviceContext*c,ID3D11Texture2D*desktop,std::uint64_t flip,bool empty){
 auto&p=*impl_;if(!p.config.enabled)return;p.gpuEnd();try{if(p.xrPaused&&!p.mainSeen){p.hud.discard();return;}
 // The desktop test (Mode 2) starts at the first flip as the headset does, so its 2D panel is drawn in menus and movies too
 // (panelView: what the headset's screen shows, for the desktop window); before, nothing was drawn until a race.
 if(!p.thread&&!p.device){if(p.config.mode==ModePreviewXR||p.config.mode==ModePreviewDesktop){if(FAILED(p.initialize(d,c)))return;p.thread=GetCurrentThreadId();}else{bool active=false;for(const auto&s:p.slots)active|=s.state!=Slot::Empty;if(!active){p.hud.discard();p.hudInvalid=false;p.hudScope=0;p.mainSeen=false;return;}}}
 if(!p.onThread()||d!=p.device.get()||c!=p.context.get()||!empty){p.status(WrongThread);return;}
 if(p.recording>=0){p.slots[p.recording].clear();p.recording=-1;p.status(WrongOwner);}
 std::array<Slot*,MaxOwners>ready{};unsigned count=0;for(auto&s:p.slots)if(s.state==Slot::Ready)ready[count++]=&s;std::sort(ready.begin(),ready.begin()+count,[](const Slot*a,const Slot*b){return a->owner.identity.ownerSerial<b->owner.identity.ownerSerial;});
 if(p.config.mode==ModeDiagnostic){for(unsigned n=0;n<count;++n){auto&s=*ready[n];if(p.stats.rendered>=p.config.maxRenderedOwners){s.clear();continue;}p.stats.lastOwner=s.owner.identity.ownerSerial;p.stats.lastFlip=flip;p.stats.lastCommands=s.entries.size();try{if(SUCCEEDED(p.render(s,desktop,flip))){++p.stats.rendered;p.stats.status=Ok;}else{++p.stats.renderFailed;p.stats.status=Device;}}catch(...){++p.stats.renderFailed;p.stats.status=Device;}s.clear();}p.hud.discard();p.hudInvalid=false;p.hudScope=0;p.mainSeen=false;return;}
 Image before;std::unique_ptr<StateProof>proof;const bool snapshot=p.snapshotPending&&count;
 if(snapshot){proof=std::make_unique<StateProof>(c);if(FAILED(read(d,c,desktop,before)))p.snapshotPending=false;}
 bool worldRendered=false;p.lastHudRendered=false;std::uint64_t renderedThisFlip=0;
 {Swap swap(p.context1.get(),p.scratch.get());if(!swap.active){++p.stats.renderFailed;for(unsigned n=0;n<count;++n)ready[n]->clear();p.hud.discard();p.hudInvalid=false;p.hudScope=0;p.mainSeen=false;return;}c->ClearState();
  if(p.config.mode==ModePreviewXR&&!p.xr.frameActive()&&!p.mainSeen&&p.ensureXR()){const auto r=p.xr.beginFrame(p.xrFrame);p.stats.xrLastResult=r;p.stats.xrSessionState=p.xr.sessionState();if(p.xrFrame.token){++p.stats.xrWaited;++p.stats.xrBegun;}if(XR_FAILED(r))++p.stats.xrErrors;}
  if(p.mirrorValid){std::memcpy(p.heldMirrorRect,p.mirrorRect,16);p.mirrorHeld=true;p.mirrorHold=0;p.mirrorRefreshPending=true;}
  else if(p.tlEyes&&p.mainSeen&&p.mirrorHeld&&p.mirrorHold<Impl::HoldFrames){std::memcpy(p.mirrorRect,p.heldMirrorRect,16);p.mirrorValid=true;++p.mirrorHold;p.mirrorRefreshPending=false;}
  if(p.mirrorStereoDrawn){for(auto&t:p.mirrorTargets){if(!t.color)continue;c->CopyResource(t.resolved.get(),t.color.get());if(!t.view)d->CreateShaderResourceView(t.resolved.get(),nullptr,t.view.put());}p.mirrorStereoHeld=true;p.mirrorStereoHold=0;}
  else if(p.mirrorStereoHeld&&p.mirrorStereoHold<Impl::HoldFrames)++p.mirrorStereoHold;else p.mirrorStereoHeld=false;
  p.mirrorStereoUse=p.mirrorStereoHeld&&p.mirrorValid&&p.mirrorQuadValid;
  for(unsigned side=0;side<2;++side){ // each side's pass runs every other render: its image is held meanwhile
   if(p.sideDrawn[side]){for(auto&t:p.sideTargets[side]){if(!t.color)continue;c->CopyResource(t.resolved.get(),t.color.get());if(!t.view)d->CreateShaderResourceView(t.resolved.get(),nullptr,t.view.put());}p.sideHeld[side]=true;p.sideHold[side]=0;}
   else if(p.sideHeld[side]&&p.sideHold[side]<Impl::HoldFrames)++p.sideHold[side];else p.sideHeld[side]=false;}
  if(p.tlEyes&&p.mainSeen)p.dash.prepare(d,c,p.quadTarget.color.get(),p.tlHudDrawn,Impl::HoldFrames); // gauge copies before the HUD panel is cleared
  if(p.panels.active(p.tlEyes,p.mainSeen)){p.panels.setLogical(p.screenSize[0],p.screenSize[1]);p.panels.prepare(d,c,p.quadTarget.color.get(),p.tlHudDrawn,Impl::HoldFrames);
   // No mirror glass in this car: the desktop mirror goes into the copy and onto its own panel.
   const bool fallback=p.mirrorValid&&!p.mirrorQuadValid&&desktop&&p.panels.copyValid&&p.panels.copyTarget;p.panels.setMirror(p.mirrorRect,fallback);
   if(fallback&&FAILED(p.drawMirror(desktop,p.panels.copyTarget.get(),p.panels.copyWidth,p.panels.copyHeight)))p.panels.setMirror(nullptr,false);c->OMSetRenderTargets(0,nullptr,nullptr);}
  for(unsigned n=0;n<count;++n){auto&s=*ready[n];p.stats.lastOwner=s.owner.identity.ownerSerial;p.stats.lastFlip=flip;p.stats.lastCommands=s.entries.size();try{if(SUCCEEDED(p.drawFast(s,p.config.mode==ModePreviewXR,desktop))){++p.stats.rendered;++renderedThisFlip;p.stats.status=Ok;worldRendered=true;}else{++p.stats.renderFailed;p.stats.status=Device;}}catch(...){++p.stats.renderFailed;p.stats.status=Device;}}
  bool eyesHeld=false;
  if(worldRendered)p.eyeGap=0;
  else if(p.config.mode==ModePreviewXR&&p.eyeGap<Impl::HoldFrames&&p.xr.frameActive()&&p.xrFrame.shouldRender){ // a flip without a Main right after drawn ones (races, replays): the last eyes, not a frame of nothing round the quad
   bool ok=true;for(unsigned eye=0;eye<2;++eye){const auto&t=p.targets[eye];const auto&image=p.xrFrame.eyes[eye];ok&=t.color&&image.texture&&t.width==image.width&&t.height==image.height;}
   if(ok){for(unsigned eye=0;eye<2;++eye)p.targets[eye].copy(c,p.xrFrame.eyes[eye].texture);eyesHeld=true;++p.eyesHeldFlips;}
   ++p.eyeGap;}
  else if(p.eyeGap<~0u)++p.eyeGap;
  const bool quadAllowed=!eyesHeld&&(p.config.mode==ModePreviewDesktop||(p.xr.frameActive()&&p.xrFrame.shouldRender&&p.xrFrame.quad.texture));
  if(quadAllowed){const auto&q=p.xrFrame.quad;const UINT w=p.config.mode==ModePreviewDesktop?p.config.width:q.width,h=p.config.mode==ModePreviewDesktop?p.config.height:q.height;const auto format=p.config.mode==ModePreviewXR&&q.format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB?DXGI_FORMAT_B8G8R8A8_UNORM:DXGI_FORMAT_R8G8B8A8_UNORM;
   if(SUCCEEDED(p.quadTarget.ensure(d,w,h,1,format))){bool drawn=false,held=false;HRESULT hr=S_OK;if(p.tlHudDrawn){drawn=true;p.hudHeld=true;p.hudHold=0;}
    else if(p.tlEyes&&p.mainSeen&&p.hudHeld&&p.hudHold<Impl::HoldFrames){drawn=held=true;++p.hudHold;} // keep the last HUD image
    else if(p.mainSeen&&!p.hudInvalid)hr=p.hud.render(d,c,p.quadTarget.rtv.get(),w,h,drawn);else if(!p.mainSeen){ // the 4:3 game screen letterboxed into the 16:9 panel (stretched it read 33% too wide)
     D3D11_TEXTURE2D_DESC dd{};desktop->GetDesc(&dd);const double fit=std::min(double(w)/dd.Width,double(h)/dd.Height);const float vw=float(dd.Width*fit),vh=float(dd.Height*fit);const D3D11_VIEWPORT vp{(float(w)-vw)/2,(float(h)-vh)/2,vw,vh,0,1};
     const float none[4]{};c->ClearRenderTargetView(p.quadTarget.rtv.get(),none);hr=p.menuQuad(desktop,p.quadTarget.rtv.get(),w,h,&vp);drawn=SUCCEEDED(hr);
     p.menuMap[0]=vp.TopLeftX/float(w);p.menuMap[1]=vp.TopLeftY/float(h);p.menuMap[2]=vw/float(w);p.menuMap[3]=vh/float(h);}
   if(SUCCEEDED(hr)&&!held&&p.tlEyes&&p.mainSeen&&p.mirrorValid&&p.mirrorQuadValid&&p.tlHudDrawn&&p.context1){const double W=p.mirrorLogical[0],H=p.mirrorLogical[1],fit=std::min(double(w)/W,double(h)/H),ox=(double(w)-W*fit)/2,oy=(double(h)-H*fit)/2;
    // The game frames the inset with a border a few logical pixels wide: clear that too, or an empty frame floats where the mirror was.
    const LONG m=LONG(std::ceil(4*fit));const D3D11_RECT r{LONG(std::floor(ox+p.mirrorRect[0]*fit))-m,LONG(std::floor(oy+p.mirrorRect[1]*fit))-m,LONG(std::ceil(ox+(p.mirrorRect[0]+p.mirrorRect[2])*fit))+m,LONG(std::ceil(oy+(p.mirrorRect[1]+p.mirrorRect[3])*fit))+m};const float none[4]{};p.context1->ClearView(p.quadTarget.rtv.get(),none,&r,1);}
   if(SUCCEEDED(hr)&&!held&&p.tlEyes&&p.mainSeen&&p.tlHudDrawn&&p.context1)p.dash.clearHud(p.context1.get(),p.quadTarget.rtv.get(),w,h); // gauges now on the dials
   if(SUCCEEDED(hr)&&!held&&p.tlEyes&&p.mainSeen&&p.mirrorValid&&!p.mirrorQuadValid){ // over the TL HUD too: the desktop mirror is opaque where the game only clears
   if(!drawn){const float clear[4]{};c->ClearRenderTargetView(p.quadTarget.rtv.get(),clear);}if(SUCCEEDED(p.drawMirror(desktop,p.quadTarget.rtv.get(),w,h)))drawn=true;}if(SUCCEEDED(hr)&&drawn){
    if(p.tlHudDrawn&&p.screenSize[0]>0&&p.screenSize[1]>0){const double W=p.screenSize[0],H=p.screenSize[1],fit=std::min(double(w)/W,double(h)/H);p.quadMap[0]=float((w-W*fit)/2/w);p.quadMap[1]=float((h-H*fit)/2/h);p.quadMap[2]=float(W*fit/w);p.quadMap[3]=float(H*fit/h);p.quadSource=1;}
    else if(!p.mainSeen){std::memcpy(p.quadMap,p.menuMap,16);p.quadSource=2;}else p.quadSource=3;
    p.lastHudRendered=true;++p.stats.hudFrames;c->OMSetRenderTargets(0,nullptr,nullptr);if(p.config.mode==ModePreviewXR)p.quadTarget.copy(c,q.texture);}else if(FAILED(hr))++p.stats.hudRejected;}
  }
  {const bool panel=p.lastHudRendered&&!(worldRendered&&p.panels.active(p.tlEyes,p.mainSeen));for(unsigned k=0;k<Impl::ProbeLag;++k)p.probeCollect(k,false);
   p.probeSubmit(flip,(worldRendered?1u:0u)|(eyesHeld?2u:0u)|(eyesHeld&&p.heldPoses()?4u:0u)|(panel?8u:0u)|(p.mainSeen?16u:0u),std::uint32_t(renderedThisFlip));}
  c->ClearState();if(p.config.mode==ModePreviewXR){c->Flush();const bool quad=p.lastHudRendered&&!(worldRendered&&p.panels.active(p.tlEyes,p.mainSeen)),held=eyesHeld&&p.heldPoses();
   if(worldRendered&&p.xr.frameActive()){p.shownViews[0]=p.xrFrame.views[0];p.shownViews[1]=p.xrFrame.views[1];p.shownGeneration=p.xrFrame.spaceGeneration;}
   const bool eyesOut=p.retireXR(worldRendered||eyesHeld,quad,held?p.shownViews:nullptr);p.shownEyes=eyesOut&&(worldRendered||held);c->ClearState();} /* cockpit HUD panels replace the floating HUD */swap.restore();p.stats.restored+=renderedThisFlip;
 }
 if(snapshot&&p.snapshotPending){if(proof&&*proof==StateProof(c)){if(FAILED(p.snapshot(*ready[count-1],desktop,flip,before)))++p.stats.renderFailed;}else ++p.stats.renderFailed;p.snapshotPending=false;}
 for(unsigned n=0;n<count;++n)ready[n]->clear();p.eyesShown=worldRendered;p.mirrorStereoDrawn=false;p.mirrorCleared[0]=p.mirrorCleared[1]=false;for(unsigned side=0;side<2;++side){p.sideDrawn[side]=false;p.sideCleared[side][0]=p.sideCleared[side][1]=false;p.sideQuadValid[side]=false;}p.hud.discard();p.hudInvalid=false;p.hudScope=0;p.mainSeen=false;p.mirrorValid=false;p.mirrorQuadValid=false;p.tlHudDrawn=false;
 p.dash.endFrame();
 }catch(...){++p.stats.renderFailed;p.stats.status=Device;if(p.context1&&p.scratch){Swap swap(p.context1.get(),p.scratch.get());if(swap.active){p.context->ClearState();p.context->Flush();try{p.retireXR();}catch(...){}p.context->ClearState();}}for(auto&s:p.slots)s.clear();p.recording=-1;p.hud.discard();p.hudInvalid=false;p.hudScope=0;p.mainSeen=false;}
}
void Consumer::reset(){auto&p=*impl_;if(!p.clear()){p.config.enabled=0;p.stats.status=Device;return;}p.config.enabled=0;p.stats.status=Disabled;}
Counters Consumer::counters()const{if(impl_->thread&&!impl_->onThread()){Counters c;c.status=WrongThread;return c;}return impl_->stats;}
void Consumer::setTlEyes(bool enabled){impl_->tlEyes=enabled;}
bool Consumer::reversedDepth()const{return impl_->tlEyes&&impl_->reversed;}
bool Consumer::mirrorEye(unsigned index,UINT width,UINT height,TlEye&out){auto&p=*impl_;out={};if(!p.tlEyes||index>1||!p.device||!p.context||!p.onThread()||!p.lastEyesValid||width<16||height<16||width>2048||height>2048)return false;
 auto&t=p.mirrorTargets[index];if(FAILED(t.ensure(p.device.get(),width,height,1,DXGI_FORMAT_R8G8B8A8_UNORM)))return false;
 if(!p.mirrorCleared[index]){p.context->ClearRenderTargetView(t.rtv.get(),p.mirrorClear);p.context->ClearDepthStencilView(t.dsv.get(),D3D11_CLEAR_DEPTH,0.f,0);p.mirrorCleared[index]=true;p.mirrorStereoDrawn=true;}
 out={t.rtv.get(),t.dsv.get(),t.width,t.height,&p.lastEyes[index]};return true;}
void Consumer::xrEyeSizes(std::uint32_t out[4])const{impl_->xr.eyeSizes(out);}
void Consumer::dumpMirrorImages(){auto&p=*impl_;if(!p.device||!p.context||!p.config.outputDirectory[0])return;const auto folder=std::filesystem::path(reinterpret_cast<const wchar_t*>(p.config.outputDirectory));
 for(unsigned m=0;m<3;++m)for(unsigned eye=0;eye<2;++eye){auto&t=m?p.sideTargets[m-1][eye]:p.mirrorTargets[eye];Image image;if(!t.color||FAILED(read(p.device.get(),p.context.get(),t.color.get(),image)))continue;
  (void)write(folder/(L"mirrordump_"+std::to_wstring(m)+L"_"+std::to_wstring(eye)+L"_"+std::to_wstring(image.width)+L"x"+std::to_wstring(image.height)+L".rgba"),image.bytes.data(),image.bytes.size());}}
std::uint64_t Consumer::eyesHeld()const{return impl_->eyesHeldFlips;}
bool Consumer::xrView(float out[11])const{std::copy(impl_->shownView,impl_->shownView+11,out);return impl_->lastHeadValid;}
std::uint64_t Consumer::xrRestarts()const{return impl_->xrRestarts;}
std::uint64_t Consumer::redFrames()const{return impl_->redFrames;}
std::uint64_t Consumer::takeFlash(){auto&p=*impl_;for(auto&q:p.flashQueue)if(q){const auto f=q;q=0;return f;}return 0;}
bool Consumer::seatInSource(double out[3])const{auto&p=*impl_;if(!p.cameraFollow||p.config.mode!=ModePreviewXR||!p.appliedValid||!p.anchor.valid())return false;vr_dx11::pose::Pose rel;if(!p.anchor.relativePose(p.appliedCamera,rel))return false;
 const double x=rel.orientation.x,y=rel.orientation.y,z=rel.orientation.z,w=rel.orientation.w,n=x*x+y*y+z*z+w*w;if(!(n>1e-12))return false;const double k=2/n;
 const double r[3][3]{{1-k*(y*y+z*z),k*(x*y-z*w),k*(x*z+y*w)},{k*(x*y+z*w),1-k*(x*x+z*z),k*(y*z-x*w)},{k*(x*z-y*w),k*(y*z+x*w),1-k*(x*x+y*y)}};
 const double t[3]{rel.position.x,rel.position.y,rel.position.z};for(unsigned i=0;i<3;++i){double v=0;for(unsigned j=0;j<3;++j)v-=r[j][i]*t[j];out[i]=(i==2?-v:v)*p.config.positionUnitsPerMeter;}
 return std::isfinite(out[0])&&std::isfinite(out[1])&&std::isfinite(out[2]);}
void Consumer::setMirrorClear(const float rgba[4]){if(rgba)std::memcpy(impl_->mirrorClear,rgba,16);}
void Consumer::setSideMask(unsigned side,const unsigned char mask[SideMaskBytes]){auto&p=*impl_;if(side>2||!mask)return;if(std::memcmp(p.sideMask[side],mask,SideMaskBytes)){std::memcpy(p.sideMask[side],mask,SideMaskBytes);p.sideMaskDirty[side]=true;}}
void Consumer::setSideMirror(unsigned side,const float corners[12],const float outline[16],unsigned count,bool valid,const float*mesh,unsigned meshCount,bool masked){auto&p=*impl_;if(side>1)return;p.sideMasked[side]=masked;p.sideQuadValid[side]=valid&&corners;if(!p.sideQuadValid[side])return;
 p.sideMeshCount[side]=mesh&&meshCount<=16?meshCount:0;if(p.sideMeshCount[side])std::memcpy(p.sideMesh[side],mesh,p.sideMeshCount[side]*15*sizeof(float));
 std::memcpy(p.sideQuad[side],corners,48);p.sideShapeCount[side]=outline&&count>=3&&count<=8?count:0;if(p.sideShapeCount[side])std::memcpy(p.sideShape[side],outline,sizeof p.sideShape[side]);}
bool Consumer::sideMirrorEye(unsigned side,unsigned index,UINT width,UINT height,TlEye&out){auto&p=*impl_;out={};if(side>1||!p.tlEyes||index>1||!p.device||!p.context||!p.onThread()||!p.lastEyesValid||width<16||height<16||width>2048||height>2048)return false;
 auto&t=p.sideTargets[side][index];if(FAILED(t.ensure(p.device.get(),width,height,1,DXGI_FORMAT_R8G8B8A8_UNORM)))return false;
 if(!p.sideCleared[side][index]){p.context->ClearRenderTargetView(t.rtv.get(),p.mirrorClear);p.context->ClearDepthStencilView(t.dsv.get(),D3D11_CLEAR_DEPTH,0.f,0);p.sideCleared[side][index]=true;p.sideDrawn[side]=true;}
 out={t.rtv.get(),t.dsv.get(),t.width,t.height,&p.lastEyes[index]};return true;}
bool Consumer::previewXR()const{return impl_->config.enabled&&impl_->config.mode==ModePreviewXR;}
ID3D11ShaderResourceView*Consumer::eyeView(unsigned index,UINT&width,UINT&height){auto&p=*impl_;if(!p.eyesShown||index>1||!p.context||!p.onThread())return nullptr;auto&t=p.targets[index];if(!t.color||!t.resolved)return nullptr;
 if(!t.view&&FAILED(p.device->CreateShaderResourceView(t.resolved.get(),nullptr,t.view.put())))return nullptr;
 if(t.samples>1)p.context->ResolveSubresource(t.resolved.get(),0,t.color.get(),0,t.format);else p.context->CopyResource(t.resolved.get(),t.color.get());width=t.width;height=t.height;return t.view.get();}
ID3D11ShaderResourceView*Consumer::panelView(UINT&width,UINT&height){auto&p=*impl_;auto&t=p.quadTarget;if(!p.lastHudRendered||!p.context||!p.onThread()||!t.color||!t.resolved)return nullptr;
 if(!t.view&&FAILED(p.device->CreateShaderResourceView(t.resolved.get(),nullptr,t.view.put())))return nullptr;
 if(t.samples>1)p.context->ResolveSubresource(t.resolved.get(),0,t.color.get(),0,t.format);else p.context->CopyResource(t.resolved.get(),t.color.get());width=t.width;height=t.height;return t.view.get();}
void Consumer::setReversedDepth(bool enabled){impl_->reversed=enabled;}
void Consumer::setHudPanels(bool enabled){impl_->panels.enabled=enabled;}
void Consumer::setHudPanel(unsigned index,const float centerWidth[4],bool on){impl_->panels.setPanel(index,centerWidth,on);}
void Consumer::setHudRacing(bool racing){impl_->panels.racing=racing;}
void Consumer::setHudObstacles(const float*rects,unsigned count,bool interiorFirst){impl_->panels.setObstacles(rects,count,interiorFirst);}
void Consumer::setHudAvoid(bool on){impl_->panels.avoid=on;impl_->panels.arrange();}
void Consumer::setMirrorMesh(const float*mesh,unsigned count,bool masked){auto&p=*impl_;p.sideMasked[2]=masked;p.mirrorMeshCount=mesh&&count<=MirrorMeshMax?count:0;if(p.mirrorMeshCount)std::memcpy(p.mirrorMesh,mesh,p.mirrorMeshCount*15*sizeof(float));}
void Consumer::setMirrorShape(const float outline[16],unsigned count){auto&p=*impl_;p.mirrorShapeCount=outline&&count>=3&&count<=8?count:0;if(p.mirrorShapeCount)std::memcpy(p.mirrorShape,outline,sizeof p.mirrorShape);}
void Consumer::setHudRightSeat(bool right){auto&p=impl_->panels;if(p.rightSeat==right)return;p.rightSeat=right;p.arrange();}
void Consumer::setPreviewHead(const float head[7]){auto&p=*impl_;const float none[7]{0,0,0,1,0,0,0};if(!head)head=none;for(unsigned i=0;i<7;++i)if(!std::isfinite(head[i]))return;std::memcpy(p.previewHead,head,sizeof p.previewHead);}
void Consumer::setHudLayout(const float rects[][4],bool valid){impl_->panels.setLayout(rects,valid);}
double Consumer::xrWaitMs(unsigned&frames,double*inputMs,double*endMs){return impl_->xr.takeWaitMs(frames,inputMs,endMs);}
unsigned long long Consumer::xrWaitedFrames()const{return impl_?impl_->stats.xrWaited:0;}
void Consumer::xrFrameStats(double out[11]){nfs5xr::XrD3D11Bridge::FrameStats f;impl_->xr.takeFrameStats(f);const double v[11]{double(f.frames),double(f.late),f.periodMs,f.p50,f.p90,f.p99,f.maxMs,f.runMs,f.blockedMs,f.lateRunMs,f.lateBlockedMs};std::memcpy(out,v,sizeof v);}
double Consumer::gpuFrameMs(unsigned&frames){auto&p=*impl_;if(p.context)p.gpuCollect();frames=p.gpuFrames;const double ms=p.gpuFrames?p.gpuSum/p.gpuFrames:0;p.gpuSum=0;p.gpuFrames=0;return ms;}
void Consumer::setCameraFollow(bool enabled){impl_->cameraFollow=enabled;}
bool Consumer::tlHud(TlEye&out){auto&p=*impl_;out={};if(!p.tlEyes||!p.mainSeen||!p.device||!p.onThread())return false;const bool toXR=p.config.mode==ModePreviewXR;
 if(toXR&&(!p.xr.frameActive()||!p.xrFrame.shouldRender||!p.xrFrame.quad.texture))return false;const auto&q=p.xrFrame.quad;const UINT w=toXR?q.width:p.config.width,h=toXR?q.height:p.config.height;
 const auto format=toXR&&q.format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB?DXGI_FORMAT_B8G8R8A8_UNORM:DXGI_FORMAT_R8G8B8A8_UNORM;if(FAILED(p.quadTarget.ensure(p.device.get(),w,h,1,format)))return false;
 if(!p.tlHudDrawn){const float clear[4]{};p.context->ClearRenderTargetView(p.quadTarget.rtv.get(),clear);p.context->ClearDepthStencilView(p.quadTarget.dsv.get(),D3D11_CLEAR_DEPTH|D3D11_CLEAR_STENCIL,1,0);p.tlHudDrawn=true;}
 out={p.quadTarget.rtv.get(),p.quadTarget.dsv.get(),w,h,nullptr};return true;}
void Consumer::setScreenSize(float width,float height){auto&p=*impl_;p.screenSize[0]=width;p.screenSize[1]=height;}
void Consumer::setDashDial(unsigned gauge,const float corners[12],const float clip[4],bool valid){impl_->dash.setDial(gauge,corners,clip,valid);}
void Consumer::setDashHud(unsigned gauge,const float rect[4],bool valid,float logicalWidth,float logicalHeight){impl_->dash.setHud(gauge,rect,valid,logicalWidth,logicalHeight);}
std::uint64_t Consumer::dashFrames(unsigned gauge)const{return gauge<DashGaugeLayer::Gauges?impl_->dash.frames[gauge]:0;}
bool Consumer::dashOnDial(unsigned gauge)const{return gauge<DashGaugeLayer::Gauges&&impl_->dash.lastDrawn[gauge];}
void Consumer::setMirrorQuad(const float corners[12],bool valid){auto&p=*impl_;p.mirrorQuadValid=valid&&corners;if(p.mirrorQuadValid)std::memcpy(p.mirrorQuad,corners,48);}
void Consumer::setMirror(const float rect[4],bool valid,float logicalWidth,float logicalHeight){auto&p=*impl_;p.mirrorValid=valid&&rect&&logicalWidth>0&&logicalHeight>0;if(p.mirrorValid){std::memcpy(p.mirrorRect,rect,16);p.mirrorLogical[0]=logicalWidth;p.mirrorLogical[1]=logicalHeight;}}
bool Consumer::cameraHead(float out[7]){auto&p=*impl_;if(!p.cameraFollow||p.config.mode!=ModePreviewXR||!p.lastHeadValid||!p.anchor.valid())return false;vr_dx11::pose::Pose rel;if(!p.anchor.relativePose(p.lastHead,rel))return false;
 const double v[7]={rel.orientation.x,rel.orientation.y,rel.orientation.z,rel.orientation.w,rel.position.x,rel.position.y,rel.position.z};for(unsigned i=0;i<7;++i)out[i]=float(v[i]);p.pendingCamera=p.lastHead;p.pendingValid=true;return true;}
std::uint32_t Consumer::cameraCommit(){auto&p=*impl_;if(!p.pendingValid)return 0;p.appliedCamera=p.pendingCamera;p.appliedValid=true;p.pendingValid=false;
 if(!++p.commitSerial)++p.commitSerial;p.commits[p.commitSerial%p.commits.size()]={p.commitSerial,p.pendingCamera};return p.commitSerial;}
bool Consumer::cameraUsed(std::uint32_t serial){auto&p=*impl_;if(!serial)return false;const auto&c=p.commits[serial%p.commits.size()];if(c.serial==serial)p.held=c;else if(p.held.serial!=serial)return false;p.appliedCamera=p.held.pose;p.appliedValid=true;return true;}
bool Consumer::tlEye(unsigned index,TlEye&out){auto&p=*impl_;out={};if(!p.tlEyes||index>1||p.recording<0||!p.device||!p.onThread())return false;
 auto&s=p.slots[p.recording];if(s.state!=Slot::Recording&&s.state!=Slot::Bound)return false;
 const bool toXR=p.config.mode==ModePreviewXR;if(toXR&&(!p.xr.frameActive()||!p.xrFrame.shouldRender))return false;
 if(!p.tlCleared){p.gpuBegin();const float bg[]{0,0,0,1};for(unsigned e=0;e<2;++e){if(FAILED(p.ensureEyeTarget(e,toXR)))return false;
   p.context->ClearRenderTargetView(p.targets[e].rtv.get(),bg);p.context->ClearDepthStencilView(p.targets[e].dsv.get(),D3D11_CLEAR_DEPTH|D3D11_CLEAR_STENCIL,p.reversed?0.f:1.f,0);}p.tlCleared=true;}
 auto&t=p.targets[index];out={t.rtv.get(),t.dsv.get(),t.width,t.height,&s.owner.eyes[index]};return true;}
}
