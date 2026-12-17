#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
// Dashboard gauges in the eyes (driver: [Dx11] VrDashGauges, driver/src/dash_gauges.hpp): the game's 2D
// HUD speedometer and tachometer (128x128 art plus the animated needle, drawn into the TL HUD layer) are
// cropped from that layer and drawn onto the car's own dials in both eyes, depth tested like the car
// mirror (reversed depth), then cleared from the floating HUD panel.
//
// Per frame the driver reports each dial's square (corners of the dial image (s, t) = (0,0), (1,0),
// (0,1), (1,1) in source-camera coordinates, the part clip = s0, t0, s1, t1 that lies on the face) and
// each HUD gauge rectangle it saw drawn (x, y, w, h on the logical screen). At flip, before the eyes are
// finished, the rectangles are copied out of the HUD layer (the panel is cleared afterwards); frames
// without a HUD (uncapped renders between sim steps) keep the last copy for a few frames.
#include "include/live_protocol.hpp"
#include "stereo/stereo_targets.hpp"
#include <d3d11_1.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace nfs5_live {

struct DashGaugeLayer {
 static constexpr unsigned Gauges=2;
 // This frame (reset by endFrame).
 bool dialValid[Gauges]{},hudValid[Gauges]{},drawn[Gauges]{};float dial[Gauges][12]{},clip[Gauges][4]{},hudRect[Gauges][4]{},logical[2]{};
 // Copy of the HUD layer's gauge rectangles and where they are in it.
 vr_dx11::ComPtr<ID3D11Texture2D>copy;vr_dx11::ComPtr<ID3D11ShaderResourceView>view;UINT copyWidth=0,copyHeight=0;DXGI_FORMAT copyFormat=DXGI_FORMAT_UNKNOWN;
 bool copyValid[Gauges]{};float copyUV[Gauges][4]{};unsigned hold=0;
 std::uint64_t frames[Gauges]{},copies=0,held=0;
 vr_dx11::ComPtr<ID3D11VertexShader>vs;vr_dx11::ComPtr<ID3D11PixelShader>ps;vr_dx11::ComPtr<ID3D11Buffer>constants;vr_dx11::ComPtr<ID3D11RasterizerState>raster;
 vr_dx11::ComPtr<ID3D11DepthStencilState>depth;vr_dx11::ComPtr<ID3D11BlendState>blend;vr_dx11::ComPtr<ID3D11SamplerState>sampler;bool depthReversed=false;

 void setDial(unsigned g,const float corners[12],const float c[4],bool valid){if(g>=Gauges)return;dialValid[g]=valid&&corners&&c;if(dialValid[g]){std::memcpy(dial[g],corners,48);std::memcpy(clip[g],c,16);}}
 void setHud(unsigned g,const float rect[4],bool valid,float width,float height){if(g>=Gauges)return;hudValid[g]=valid&&rect&&width>0&&height>0&&rect[2]>0&&rect[3]>0;if(hudValid[g]){std::memcpy(hudRect[g],rect,16);logical[0]=width;logical[1]=height;}}
 bool any()const{return dialValid[0]||dialValid[1];}
 // After prepare: will gauge g be drawn on its dial this frame (rect: its HUD rectangle, logical pixels,
 // valid while the HUD layer was drawn this frame)? Other users of the HUD layer can leave it out.
 bool onDial(unsigned g,float rect[4])const{if(g>=Gauges||!dialValid[g]||!copyValid[g]||!hudValid[g])return false;if(rect)std::memcpy(rect,hudRect[g],16);return true;}

 // HUD layer pixel rectangle of a logical-screen rectangle: the logical screen is fitted uniformly
 // and centred into the HUD target (Driver::DrawTlHud).
 static void toTarget(const float r[4],const float logicalSize[2],UINT w,UINT h,double out[4]){const double W=logicalSize[0],H=logicalSize[1],fit=std::min(double(w)/W,double(h)/H),ox=(double(w)-W*fit)/2,oy=(double(h)-H*fit)/2;
  out[0]=ox+r[0]*fit;out[1]=oy+r[1]*fit;out[2]=r[2]*fit;out[3]=r[3]*fit;}

 // Before the eyes are finished at flip: copy the gauge rectangles out of the HUD layer drawn this
 // frame, or keep the last copy (holdFrames) when this frame drew no HUD.
 void prepare(ID3D11Device*d,ID3D11DeviceContext*c,ID3D11Texture2D*hud,bool hudDrawn,unsigned holdFrames){
  if(!hudDrawn||!hud){if(hold<holdFrames&&(copyValid[0]||copyValid[1])){++hold;++held;}else copyValid[0]=copyValid[1]=false;return;}
  if(!any()){copyValid[0]=copyValid[1]=false;return;} // this frame's HUD is not copied: older copies are stale
  D3D11_TEXTURE2D_DESC td{};hud->GetDesc(&td);
  if(td.SampleDesc.Count!=1){copyValid[0]=copyValid[1]=false;return;}
  if(!copy||copyWidth!=td.Width||copyHeight!=td.Height||copyFormat!=td.Format){view.reset();copy.reset();copyValid[0]=copyValid[1]=false;auto desc=td;desc.MipLevels=1;desc.ArraySize=1;desc.Usage=D3D11_USAGE_DEFAULT;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;desc.CPUAccessFlags=desc.MiscFlags=0;
   if(FAILED(d->CreateTexture2D(&desc,nullptr,copy.put()))||FAILED(d->CreateShaderResourceView(copy.get(),nullptr,view.put()))){copy.reset();view.reset();return;}copyWidth=td.Width;copyHeight=td.Height;copyFormat=td.Format;}
  hold=0;
  for(unsigned g=0;g<Gauges;++g){copyValid[g]=false;if(!hudValid[g])continue;double r[4];toTarget(hudRect[g],logical,td.Width,td.Height,r);
   const LONG x0=std::max(0L,LONG(std::floor(r[0]))-2),y0=std::max(0L,LONG(std::floor(r[1]))-2),x1=std::min(LONG(td.Width),LONG(std::ceil(r[0]+r[2]))+2),y1=std::min(LONG(td.Height),LONG(std::ceil(r[1]+r[3]))+2);
   if(x1<=x0||y1<=y0)continue;const D3D11_BOX box{UINT(x0),UINT(y0),0,UINT(x1),UINT(y1),1};c->CopySubresourceRegion(copy.get(),0,UINT(x0),UINT(y0),0,hud,0,&box);
   copyUV[g][0]=float(r[0]/td.Width);copyUV[g][1]=float(r[1]/td.Height);copyUV[g][2]=float(r[2]/td.Width);copyUV[g][3]=float(r[3]/td.Height);copyValid[g]=true;++copies;}
 }

 HRESULT ensure(ID3D11Device*d,bool reversed){
  HRESULT hr;
  if(!vs){using Compile=HRESULT(WINAPI*)(LPCVOID,SIZE_T,LPCSTR,const D3D_SHADER_MACRO*,ID3DInclude*,LPCSTR,LPCSTR,UINT,UINT,ID3DBlob**,ID3DBlob**);auto lib=GetModuleHandleW(L"d3dcompiler_47.dll");if(!lib)lib=GetModuleHandleW(L"d3dcompiler_43.dll");auto compile=lib?reinterpret_cast<Compile>(reinterpret_cast<void*>(GetProcAddress(lib,"D3DCompile"))):nullptr;if(!compile)return E_NOINTERFACE;
   // HUD layer texels are the HUD batches blended over transparent black with SRCALPHA/INVSRCALPHA on
   // colour and alpha alike: colour c*a, alpha a*a, so the gauge goes over the dial as c*a + under*(1-a).
   // The HUD art's face is see-through (ticks, numbers and bezel opaque over a 53 % black disc): under it
   // an opaque dark disc (radius 0.47 of the image, inside the opaque bezel of every DashHud art) hides the
   // car's own dial art and 3D needle; the square's corners outside the bezel stay the car's dash.
   const char shader[]="cbuffer C:register(b0){float4 p[4];float4 u[4];};Texture2D tx:register(t0);SamplerState sm:register(s0);struct O{float4 p:SV_Position;float4 u:TEXCOORD0;};"
    "O V(uint i:SV_VertexID){const uint k[6]={0,1,2,2,1,3};O o;o.p=p[k[i]];o.u=u[k[i]];return o;}"
    "float4 P(O o):SV_Target{float4 c=tx.Sample(sm,o.u.xy);float a=sqrt(saturate(c.a));float r=length(o.u.zw-0.5);float disc=saturate((0.47-r)/max(fwidth(r),1e-5)+0.5);"
    "return float4(c.rgb+0.02*(1-a)*disc,a+(1-a)*disc);}";
   vr_dx11::ComPtr<ID3DBlob>vb,pb,error;if(FAILED(hr=compile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,"V","vs_4_0",0,0,vb.put(),error.put()))||FAILED(hr=compile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,"P","ps_4_0",0,0,pb.put(),error.put())))return hr;
   if(FAILED(hr=d->CreateVertexShader(vb->GetBufferPointer(),vb->GetBufferSize(),nullptr,vs.put()))||FAILED(hr=d->CreatePixelShader(pb->GetBufferPointer(),pb->GetBufferSize(),nullptr,ps.put()))){vs.reset();return hr;}
   D3D11_BUFFER_DESC bd{};bd.ByteWidth=128;bd.Usage=D3D11_USAGE_DEFAULT;bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;if(FAILED(hr=d->CreateBuffer(&bd,nullptr,constants.put()))){vs.reset();return hr;}
   D3D11_RASTERIZER_DESC rd{};rd.FillMode=D3D11_FILL_SOLID;rd.CullMode=D3D11_CULL_NONE;rd.DepthClipEnable=TRUE;if(FAILED(hr=d->CreateRasterizerState(&rd,raster.put()))){vs.reset();return hr;}
   D3D11_BLEND_DESC bl{};auto&t=bl.RenderTarget[0];t.BlendEnable=TRUE;t.SrcBlend=D3D11_BLEND_ONE;t.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;t.BlendOp=D3D11_BLEND_OP_ADD;t.SrcBlendAlpha=D3D11_BLEND_ZERO;t.DestBlendAlpha=D3D11_BLEND_ONE;t.BlendOpAlpha=D3D11_BLEND_OP_ADD;t.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
   if(FAILED(hr=d->CreateBlendState(&bl,blend.put()))){vs.reset();return hr;}
   D3D11_SAMPLER_DESC sd{};sd.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;sd.MaxLOD=3.402823466e+38f;sd.MaxAnisotropy=1;sd.ComparisonFunc=D3D11_COMPARISON_NEVER;if(FAILED(hr=d->CreateSamplerState(&sd,sampler.put()))){vs.reset();return hr;}}
  if(!depth||depthReversed!=reversed){D3D11_DEPTH_STENCIL_DESC dd{};dd.DepthEnable=TRUE;dd.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;dd.DepthFunc=reversed?D3D11_COMPARISON_GREATER_EQUAL:D3D11_COMPARISON_LESS_EQUAL;if(FAILED(hr=d->CreateDepthStencilState(&dd,depth.put())))return hr;depthReversed=reversed;}
  return S_OK;
 }

 // Both gauges into one eye target (after the frame's TL batches), projected as the TL eye shader does:
 // eye = eyeFromSource * src, clip = (P0 x + P2 z, P5 y + P6 z, depth, z), depth reversed z' = 1 - z.
 // S_FALSE: nothing to draw (no copy, a corner behind this eye).
 HRESULT draw(ID3D11Device*d,ID3D11DeviceContext*c,const Eye&e,ID3D11RenderTargetView*rtv,ID3D11DepthStencilView*dsv,UINT width,UINT height,bool reversed,unsigned eye){
  if(!any()||!view||!rtv)return S_FALSE;HRESULT hr=ensure(d,reversed);if(FAILED(hr))return hr;bool begun=false;HRESULT result=S_FALSE;
  for(unsigned g=0;g<Gauges;++g){if(!dialValid[g]||!copyValid[g])continue;
   const float*m=e.eyeFromSource,*cl=e.clipFromEye,*q=dial[g],*k=clip[g],*r=copyUV[g];float cb[32]{};bool ok=true;
   for(unsigned v=0;v<4&&ok;++v){const float s=(v&1)?k[2]:k[0],t=(v&2)?k[3]:k[1];float src[3];
    for(unsigned j=0;j<3;++j)src[j]=(1-s)*(1-t)*q[j]+s*(1-t)*q[3+j]+(1-s)*t*q[6+j]+s*t*q[9+j];
    float ey[3];for(unsigned row=0;row<3;++row)ey[row]=m[row*4]*src[0]+m[row*4+1]*src[1]+m[row*4+2]*src[2]+m[row*4+3];
    if(!(ey[2]>1e-4f)){ok=false;break;}
    cb[v*4]=ey[0]*cl[0]+ey[2]*cl[2];cb[v*4+1]=ey[1]*cl[5]+ey[2]*cl[6];cb[v*4+2]=reversed?ey[2]*(1-cl[10])-cl[11]:ey[2]*cl[10]+cl[11];cb[v*4+3]=ey[2];
    cb[16+v*4]=r[0]+s*r[2];cb[16+v*4+1]=r[1]+t*r[3];cb[16+v*4+2]=s;cb[16+v*4+3]=t;}
   if(!ok)continue;
   if(!begun){c->ClearState();c->OMSetRenderTargets(1,&rtv,dsv);const D3D11_VIEWPORT vp{0,0,float(width),float(height),0,1};c->RSSetViewports(1,&vp);c->RSSetState(raster.get());c->OMSetDepthStencilState(depth.get(),0);
    const float factor[4]{};c->OMSetBlendState(blend.get(),factor,0xFFFFFFFF);c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);c->VSSetShader(vs.get(),nullptr,0);auto*buffer=constants.get();c->VSSetConstantBuffers(0,1,&buffer);
    c->PSSetShader(ps.get(),nullptr,0);auto*v=view.get();auto*s=sampler.get();c->PSSetShaderResources(0,1,&v);c->PSSetSamplers(0,1,&s);begun=true;}
   c->UpdateSubresource(constants.get(),0,nullptr,cb,0,0);c->Draw(6,0);result=S_OK;if(eye==1){drawn[g]=true;++frames[g];}}
  if(begun){ID3D11ShaderResourceView*none=nullptr;c->PSSetShaderResources(0,1,&none);c->OMSetRenderTargets(0,nullptr,nullptr);}
  return result;
 }

 // After the eyes: the gauges now on the dials are removed from the floating HUD panel (only when the
 // HUD layer was drawn this frame; a held layer was cleared already).
 void clearHud(ID3D11DeviceContext1*c,ID3D11RenderTargetView*hud,UINT w,UINT h){
  if(!c||!hud)return;
  for(unsigned g=0;g<Gauges;++g){if(!drawn[g]||!hudValid[g])continue;double r[4];toTarget(hudRect[g],logical,w,h,r);const double m=std::ceil(std::min(double(w)/logical[0],double(h)/logical[1]));
   const D3D11_RECT rc{std::max(0L,LONG(std::floor(r[0]-m))),std::max(0L,LONG(std::floor(r[1]-m))),std::min(LONG(w),LONG(std::ceil(r[0]+r[2]+m))),std::min(LONG(h),LONG(std::ceil(r[1]+r[3]+m)))};
   if(rc.right>rc.left&&rc.bottom>rc.top){const float none[4]{};c->ClearView(hud,none,&rc,1);}}
 }
 // lastDrawn: the gauge was drawn on its dial at the last flip (the driver then hides the car's 3D needle).
 bool lastDrawn[Gauges]{};
 void endFrame(){for(unsigned g=0;g<Gauges;++g){lastDrawn[g]=drawn[g];dialValid[g]=hudValid[g]=drawn[g]=false;}}
 void reset(){endFrame();copy.reset();view.reset();copyWidth=copyHeight=0;copyFormat=DXGI_FORMAT_UNKNOWN;copyValid[0]=copyValid[1]=false;lastDrawn[0]=lastDrawn[1]=false;hold=0;vs.reset();ps.reset();constants.reset();raster.reset();depth.reset();blend.reset();sampler.reset();}
};

}
