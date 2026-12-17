#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
// HUD panels in the cockpit ([Dx11] VrHudPanels, driver config VrHud*): while racing in the cockpit the
// game's 2D HUD is not shown as one floating panel (farther than the cockpit yet always drawn over it)
// but cut into pieces that sit in the car at their own depth: minimap by the left door, lap times and
// positions top right, gauges and gear on the dash, transient messages ahead through the windscreen.
// Each piece is a quad in the seated frame (+X right, +Y up, +Z forward, metres from the recentred
// head), drawn into both eyes depth tested against the cockpit (reversed depth like the car mirror).
// Menus, pause, results and chase views keep the floating panel (Consumer::setHudRacing).
#include "include/live_protocol.hpp"
#include <d3d11_1.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace nfs5_live {

struct HudPanelLayer {
 // Mirror: the desktop mirror inset for cars without interior mirror glass (550, 928, GT1); the layout
 // (driver hud_layout.hpp) provides the first LayoutPieces rectangles, the mirror's comes from setMirror.
 enum Index:unsigned {Map,Info,Gauges,Gear,Center,Damage,Mirror,Count};static constexpr unsigned LayoutPieces=Mirror;
 // Logical-screen rectangles (x0, y0, x1, y1 on the game's 640x480 HUD) of each piece.
 static constexpr float Rects[Count][4]{{0,378,102,480},{466,0,640,82},{432,338,640,452},{570,452,640,480},{106,128,534,338},{0,0,108,88},{185,0,425,84}};
 // The game's HUD layout (driver hud_layout.hpp: element positions/sizes of the chosen layout record, logical pixels)
 // replaces Rects while it can be read. A piece larger than its Rects entry gets a panel wider by the same factor
 // (same text size in the cockpit), anchored on the side of the screen the piece sits on (left/right, top/bottom).
 float layout[LayoutPieces][4]{};bool layoutValid=false;float mirror[4]{};bool mirrorOn=false;
 vr_dx11::ComPtr<ID3D11RenderTargetView>copyTarget; // the mirror fallback is drawn into the copy (Consumer::drawMirror)
 struct Panel{float center[3];float width;bool on;};
 // Defaults placed on the 356 cockpit: map at the left end of the dash above the left hand, times/positions top right beside the
 // mirror, gear low on the dash right of the wheel, gauges off (the dials layer takes them; floating in front of the
 // real dials they hid them), damage off, mirror panel above the windscreen when the car has no mirror glass.
 Panel panels[Count]{{{-.25f,-.105f,.42f},.08f,true},{{.56f,.095f,.62f},.22f,true},{{.06f,-.16f,.56f},.20f,false},{{.39f,-.21f,.52f},.07f,true},{{0,.06f,1.6f},1.1f,true},{{-.50f,.14f,.62f},.14f,false},{{0,.20f,.80f},.32f,true}};
 // rightSeat: the driver sits on the right (GT1, 935; any car on a mirrored track): the panels change sides, each
 // keeping its outer edge (the places above are for a left-hand drive cockpit).
 bool enabled=true,racing=false,rightSeat=false;
 double side()const{return rightSeat?-1:1;}
 // The car's mirrors as the seated eye sees them (observer, from the mirror tables: azimuth from..to, right positive, and
 // elevation from..to, degrees). The places above were chosen in the 356; in other cars the map lay over the left door
 // mirror (930 41 % of the glass, 901 24 %) or the positions over the interior one (Boxster 58 %, 993 20 %) or the GT1's
 // left one (92 %). A panel that does moves the shortest way off the mirrors, as a whole, seen from the seat: the way
 // toward the middle of the view and upward counts half as long again, and above the interior mirror it never goes: the
 // mirror hangs from the windscreen's header, which hides what stands there (the Boxster's positions). Panels with a place of their own in the
 // settings stay there, and so do those that cover no mirror.
 static constexpr unsigned MaxObstacles=3;float obstacles[MaxObstacles][4]{};unsigned obstacleCount=0;bool avoid=true,interiorFirst=false;bool placed[Count]{};double shift[Count][2]{};
 void setObstacles(const float*v,unsigned n,bool interior){obstacleCount=0;interiorFirst=interior&&n;if(v)for(unsigned i=0;i<std::min(n,MaxObstacles);++i){const float*q=v+i*4;if(!std::isfinite(q[0]+q[1]+q[2]+q[3])||!(q[1]>q[0])||!(q[3]>q[2])||q[1]-q[0]>60)continue;std::memcpy(obstacles[obstacleCount++],q,16);}arrange();}
 void arrange(){constexpr double deg=57.29577951308232;std::memset(shift,0,sizeof shift);if(!avoid||!obstacleCount)return;
  const double ceiling=interiorFirst?obstacles[0][3]:90;
  for(unsigned i:{unsigned(Map),unsigned(Info)}){if(placed[i]||!panels[i].on)continue;const auto&pn=panels[i];const double s=side(),x=s*pn.center[0],d=std::hypot(x,double(pn.center[2])),dist=std::hypot(d,double(pn.center[1]));if(!(d>.05))continue;
   const double az=std::atan2(x,double(pn.center[2]))*deg,el=std::atan2(double(pn.center[1]),d)*deg,hw=std::atan(pn.width/2/dist)*deg,hh=hw*(Rects[i][3]-Rects[i][1])/(Rects[i][2]-Rects[i][0]);
   const auto hits=[&](double a,double e){for(unsigned o=0;o<obstacleCount;++o){const float*q=obstacles[o];constexpr double m=.8;if(a+hw+m>q[0]&&a-hw-m<q[1]&&e+hh+m>q[2]&&e-hh-m<q[3])return true;}return false;};
   if(!hits(az,el))continue;double best=1e9;
   for(unsigned way=0;way<4;++way){const double da=way==0?1:way==1?-1:0,de=way==2?-1:way==3?1:0;const bool inward=da*az<0&&i==Info;const double cost=inward||way==3||(i==Map&&da*az>0)?1.5:1;
    for(double t=.1;t<=12&&t*cost<best&&!(way==3&&el+t+hh>std::max(ceiling,el+hh));t+=.1)if(!hits(az+da*t,el+de*t)){best=t*cost;shift[i][0]=da*t;shift[i][1]=de*t;break;}}
   // Beside the interior mirror: no higher than the header it hangs from, about a degree above its glass.
   if(shift[i][0]!=0&&interiorFirst&&obstacles[0][2]<el+hh&&obstacles[0][3]>el-hh&&i==Info)shift[i][1]=std::min(0.0,ceiling+1.2-(el+hh));}}
 // Where panel i stands: its place, on the driver's side, moved off the mirrors (turned round the eye, the distance kept).
 void stand(unsigned i,double c[3])const{constexpr double rad=.017453292519943295;const auto&pn=panels[i];c[0]=side()*pn.center[0];c[1]=pn.center[1];c[2]=pn.center[2];if(shift[i][0]==0&&shift[i][1]==0)return;
  const double d=std::hypot(c[0],c[2]),r=std::hypot(d,c[1]),a=std::atan2(c[0],c[2])+shift[i][0]*rad,e=std::atan2(c[1],d)+shift[i][1]*rad;c[0]=r*std::cos(e)*std::sin(a);c[1]=r*std::sin(e);c[2]=r*std::cos(e)*std::cos(a);}
 // Copy of the HUD layer (the panel source), kept a few frames when a render draws no HUD.
 vr_dx11::ComPtr<ID3D11Texture2D>copy;vr_dx11::ComPtr<ID3D11ShaderResourceView>view;UINT copyWidth=0,copyHeight=0;DXGI_FORMAT copyFormat=DXGI_FORMAT_UNKNOWN;bool copyValid=false;unsigned hold=0;
 float logical[2]{640,480};std::uint64_t frames=0,copies=0;
 vr_dx11::ComPtr<ID3D11VertexShader>vs;vr_dx11::ComPtr<ID3D11PixelShader>ps;vr_dx11::ComPtr<ID3D11Buffer>constants;vr_dx11::ComPtr<ID3D11RasterizerState>raster;
 vr_dx11::ComPtr<ID3D11DepthStencilState>depth;vr_dx11::ComPtr<ID3D11BlendState>blend;vr_dx11::ComPtr<ID3D11SamplerState>sampler;bool depthReversed=false;

 void setPanel(unsigned i,const float v[4],bool on){if(i>=Count)return;panels[i].on=on;if(!v)return; /* v null: default place */placed[i]=true;for(float x:{v[0],v[1],v[2],v[3]})if(!std::isfinite(x))return;
  std::memcpy(panels[i].center,v,12);panels[i].width=std::clamp(v[3],.01f,3.f);}
 void setLogical(float w,float h){if(w>0&&h>0){logical[0]=w;logical[1]=h;}}
 void setLayout(const float rects[][4],bool valid){layoutValid=false;if(!valid||!rects)return;
  for(unsigned i=0;i<LayoutPieces;++i){const float*r=rects[i];if(!std::isfinite(r[0]+r[1]+r[2]+r[3])||!(r[2]-r[0]>=4)||!(r[3]-r[1]>=4))return;}
  std::memcpy(layout,rects,sizeof layout);layoutValid=true;}
 // Rectangle of piece i and where its panel goes: width/height (metres) and centre moved so the anchored edges stay.
 const float*rect(unsigned i)const{return i==Mirror?mirror:layoutValid&&i<LayoutPieces?layout[i]:Rects[i];}
 // This frame's mirror inset (logical x, y, w, h) when it is not on the car's glass; off otherwise.
 void setMirror(const float r[4],bool on){mirrorOn=on&&r&&r[2]>4&&r[3]>4;if(mirrorOn){mirror[0]=r[0];mirror[1]=r[1];mirror[2]=r[0]+r[2];mirror[3]=r[1]+r[3];}}
 // Same metres per HUD pixel of a 480 line screen as the configured panel on its Rects entry (the HUD is sized by the
 // screen height: at 1920x1080 a piece has 2.25 times the pixels of 640x480, and the panels grew with them); the edge
 // on the piece's screen side stays (rt/up: the panel's right and up directions, unit, seated frame).
 void place(unsigned i,const double rt[3],const double up[3],double center[3],double&hw,double&hh)const{const auto&pn=panels[i];const float*r=rect(i),*ref=Rects[i];const double s=side();
  const double lines=i!=Mirror&&!(layoutValid&&i<LayoutPieces)?1.0:480.0/logical[1]; // the fixed Rects are 640x480 already
  const double rhw=pn.width/2.0,rhh=rhw*(ref[3]-ref[1])/(ref[2]-ref[0]);hw=rhw*(r[2]-r[0])*lines/(ref[2]-ref[0]);hh=hw*(r[3]-r[1])/(r[2]-r[0]);
  const double cx=(r[0]+r[2])/2/logical[0],cy=(r[1]+r[3])/2/logical[1],ax=(cx<.4?-1:cx>.6?1:0)*s,ay=cy<.4?1:cy>.6?-1:0;
  double at[3];stand(i,at);for(int j=0;j<3;++j)center[j]=at[j]-ax*rt[j]*(hw-rhw)-ay*up[j]*(hh-rhh);}
 bool active(bool tlEyes,bool mainSeen)const{return enabled&&racing&&tlEyes&&mainSeen;}

 void prepare(ID3D11Device*d,ID3D11DeviceContext*c,ID3D11Texture2D*hud,bool hudDrawn,unsigned holdFrames){
  if(!hudDrawn||!hud){if(copyValid&&hold<holdFrames)++hold;else copyValid=false;return;}
  D3D11_TEXTURE2D_DESC td{};hud->GetDesc(&td);if(td.SampleDesc.Count!=1){copyValid=false;return;}
  if(!copy||copyWidth!=td.Width||copyHeight!=td.Height||copyFormat!=td.Format){view.reset();copy.reset();copyValid=false;auto desc=td;desc.MipLevels=1;desc.ArraySize=1;desc.Usage=D3D11_USAGE_DEFAULT;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;desc.CPUAccessFlags=0;desc.MiscFlags=0;copyTarget.reset();
   if(FAILED(d->CreateTexture2D(&desc,nullptr,copy.put()))||FAILED(d->CreateShaderResourceView(copy.get(),nullptr,view.put()))||FAILED(d->CreateRenderTargetView(copy.get(),nullptr,copyTarget.put()))){copy.reset();view.reset();copyTarget.reset();return;}copyWidth=td.Width;copyHeight=td.Height;copyFormat=td.Format;}
  c->CopyResource(copy.get(),hud);copyValid=true;hold=0;++copies;}

 HRESULT ensure(ID3D11Device*d,bool reversed){
  HRESULT hr;
  if(!vs){using Compile=HRESULT(WINAPI*)(LPCVOID,SIZE_T,LPCSTR,const D3D_SHADER_MACRO*,ID3DInclude*,LPCSTR,LPCSTR,UINT,UINT,ID3DBlob**,ID3DBlob**);auto lib=GetModuleHandleW(L"d3dcompiler_47.dll");if(!lib)lib=GetModuleHandleW(L"d3dcompiler_43.dll");
   auto compile=lib?reinterpret_cast<Compile>(reinterpret_cast<void*>(GetProcAddress(lib,"D3DCompile"))):nullptr;if(!compile)return E_NOINTERFACE;
   // HUD texels are the HUD batches blended over transparent black (colour c*a, alpha a*a), as for the dials.
   const char shader[]="cbuffer C:register(b0){float4 p[4];float4 u[4];};Texture2D tx:register(t0);SamplerState sm:register(s0);struct O{float4 p:SV_Position;float2 u:TEXCOORD0;};"
    "O V(uint i:SV_VertexID){const uint k[6]={0,1,2,2,1,3};O o;o.p=p[k[i]];o.u=u[k[i]].xy;return o;}float4 P(O o):SV_Target{float4 c=tx.Sample(sm,o.u);return float4(c.rgb,sqrt(saturate(c.a)));}";
   vr_dx11::ComPtr<ID3DBlob>vb,pb,error;if(FAILED(hr=compile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,"V","vs_4_0",0,0,vb.put(),error.put()))||FAILED(hr=compile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,"P","ps_4_0",0,0,pb.put(),error.put())))return hr;
   if(FAILED(hr=d->CreateVertexShader(vb->GetBufferPointer(),vb->GetBufferSize(),nullptr,vs.put()))||FAILED(hr=d->CreatePixelShader(pb->GetBufferPointer(),pb->GetBufferSize(),nullptr,ps.put()))){vs.reset();return hr;}
   D3D11_BUFFER_DESC bd{};bd.ByteWidth=128;bd.Usage=D3D11_USAGE_DEFAULT;bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;if(FAILED(hr=d->CreateBuffer(&bd,nullptr,constants.put()))){vs.reset();return hr;}
   D3D11_RASTERIZER_DESC rd{};rd.FillMode=D3D11_FILL_SOLID;rd.CullMode=D3D11_CULL_NONE;rd.DepthClipEnable=TRUE;if(FAILED(hr=d->CreateRasterizerState(&rd,raster.put()))){vs.reset();return hr;}
   D3D11_BLEND_DESC bl{};auto&t=bl.RenderTarget[0];t.BlendEnable=TRUE;t.SrcBlend=D3D11_BLEND_ONE;t.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;t.BlendOp=D3D11_BLEND_OP_ADD;t.SrcBlendAlpha=D3D11_BLEND_ZERO;t.DestBlendAlpha=D3D11_BLEND_ONE;t.BlendOpAlpha=D3D11_BLEND_OP_ADD;t.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
   if(FAILED(hr=d->CreateBlendState(&bl,blend.put()))){vs.reset();return hr;}
   D3D11_SAMPLER_DESC sd{};sd.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;sd.MaxLOD=3.402823466e+38f;sd.MaxAnisotropy=1;sd.ComparisonFunc=D3D11_COMPARISON_NEVER;if(FAILED(hr=d->CreateSamplerState(&sd,sampler.put()))){vs.reset();return hr;}}
  if(!depth||depthReversed!=reversed){D3D11_DEPTH_STENCIL_DESC dd{};dd.DepthEnable=TRUE;dd.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;dd.DepthFunc=reversed?D3D11_COMPARISON_GREATER_EQUAL:D3D11_COMPARISON_LESS_EQUAL;
   if(FAILED(hr=d->CreateDepthStencilState(&dd,depth.put())))return hr;depthReversed=reversed;}
  return S_OK;
 }

 // All panels into one eye target. eyeFromSeated maps seated-frame game units into this eye (+Z
 // forward); clip as the TL eye shader: (P0 x + P2 z, P5 y + P6 z, depth, z), reversed z' = 1 - z.
 // skip: panels another layer already shows (the dials take the gauges).
 HRESULT draw(ID3D11Device*d,ID3D11DeviceContext*c,const float eyeFromSeated[3][4],const float clipFromEye[16],float unitsPerMeter,ID3D11RenderTargetView*rtv,ID3D11DepthStencilView*dsv,UINT width,UINT height,bool reversed,unsigned skip){
  if(!copyValid||!view)return S_FALSE;HRESULT hr;if(FAILED(hr=ensure(d,reversed)))return hr;
  const float*m=&eyeFromSeated[0][0],*k=clipFromEye;const float d10=reversed?1-k[10]:k[10],d11=reversed?-k[11]:k[11];
  const double W=logical[0],H=logical[1],fit=std::min(double(copyWidth)/W,double(copyHeight)/H),ox=(double(copyWidth)-W*fit)/2,oy=(double(copyHeight)-H*fit)/2;
  c->OMSetRenderTargets(1,&rtv,dsv);const D3D11_VIEWPORT vp{0,0,float(width),float(height),0,1};const D3D11_RECT sc{0,0,LONG(width),LONG(height)};c->RSSetViewports(1,&vp);c->RSSetScissorRects(1,&sc);
  c->IASetInputLayout(nullptr);c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);c->VSSetShader(vs.get(),nullptr,0);c->PSSetShader(ps.get(),nullptr,0);ID3D11Buffer*cb=constants.get();c->VSSetConstantBuffers(0,1,&cb);
  ID3D11ShaderResourceView*srv=view.get();c->PSSetShaderResources(0,1,&srv);ID3D11SamplerState*ss=sampler.get();c->PSSetSamplers(0,1,&ss);c->RSSetState(raster.get());c->OMSetDepthStencilState(depth.get(),0);const float bf[4]{};c->OMSetBlendState(blend.get(),bf,0xffffffffu);
  bool any=false;
  for(unsigned i=0;i<Count;++i){const auto&pn=panels[i];if(!pn.on||(skip>>i&1)||(i==Mirror&&!mirrorOn))continue;const float*r=rect(i);
   // Facing the head: right = up x forward, up' = forward x right (left-handed +Z forward frame).
   double f[3];stand(i,f);const double lf=std::sqrt(f[0]*f[0]+f[1]*f[1]+f[2]*f[2]);if(!(lf>1e-3))continue;for(double&v:f)v/=lf;
   double rt[3]{f[2],0,-f[0]};const double lr=std::hypot(rt[0],rt[2]);if(!(lr>1e-3))continue;rt[0]/=lr;rt[2]/=lr;const double up[3]{f[1]*rt[2]-f[2]*rt[1],f[2]*rt[0]-f[0]*rt[2],f[0]*rt[1]-f[1]*rt[0]};
   double center[3],hw,hh;place(i,rt,up,center,hw,hh);
   float cbuf[32]{};bool ok=true;
   const double u0=(ox+r[0]*fit)/copyWidth,v0=(oy+r[1]*fit)/copyHeight,u1=(ox+r[2]*fit)/copyWidth,v1=(oy+r[3]*fit)/copyHeight;
   for(unsigned v=0;v<4&&ok;++v){const double sx=v&1?hw:-hw,sy=v&2?-hh:hh;double p[3];for(int j=0;j<3;++j)p[j]=(center[j]+rt[j]*sx+up[j]*sy)*unitsPerMeter;
    double e[3];for(int row=0;row<3;++row)e[row]=m[row*4]*p[0]+m[row*4+1]*p[1]+m[row*4+2]*p[2]+m[row*4+3];if(!(e[2]>1e-4)){ok=false;break;}
    cbuf[v*4]=float(e[0]*k[0]+e[2]*k[2]);cbuf[v*4+1]=float(e[1]*k[5]+e[2]*k[6]);cbuf[v*4+2]=float(e[2]*d10+d11);cbuf[v*4+3]=float(e[2]);cbuf[16+v*4]=float(v&1?u1:u0);cbuf[16+v*4+1]=float(v&2?v1:v0);}
   if(!ok)continue;c->UpdateSubresource(constants.get(),0,nullptr,cbuf,0,0);c->Draw(6,0);any=true;}
  ID3D11ShaderResourceView*none=nullptr;c->PSSetShaderResources(0,1,&none);c->OMSetBlendState(nullptr,nullptr,0xffffffffu);c->OMSetDepthStencilState(nullptr,0);c->OMSetRenderTargets(0,nullptr,nullptr);
  if(any)++frames;return any?S_OK:S_FALSE;
 }
};

}
