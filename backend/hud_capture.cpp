// SPDX-License-Identifier: GPL-3.0-or-later
#include "hud_capture.hpp"
#include "frame_packet/frame_packet.hpp"
#include "material_gpu/pipeline_builder.hpp"
#include "driver/src/shaders.h"
#include <d3dcompiler.h>
#include <windows.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <new>
#include <string>
#include <vector>
namespace nfs5_live {
namespace {
using vr_dx11::ComPtr;using Pipeline=nfs5material::PipelineState;
constexpr std::size_t MaxTriangles=4096,MaxMaterialCache=128;
struct TL40 {float xyzw[4];std::uint32_t diffuse,specular;float uv0[2],uv1[2];};
static_assert(sizeof(TL40)==40&&offsetof(TL40,diffuse)==16&&offsetof(TL40,uv0)==24);
bool sameDevice(ID3D11DeviceChild*x,ID3D11Device*d){if(!x)return false;ComPtr<ID3D11Device> owned;x->GetDevice(owned.put());return owned.get()==d;}
// HUD output RGB retains the original operation. Alpha expresses coverage for
// a premultiplied XR quad. Additive draws add RGB while retaining prior alpha.
// Multiplicative/destination-colour effects require the world destination and
// cannot be represented by a standalone UI quad; those draws are rejected.
bool adaptBlend(const D3D11_BLEND_DESC&source,D3D11_BLEND_DESC&out,bool&opaque){
 if(source.AlphaToCoverageEnable||source.IndependentBlendEnable)return false;
 out=source;auto&b=out.RenderTarget[0];const auto&s=source.RenderTarget[0];
 if(s.RenderTargetWriteMask!=D3D11_COLOR_WRITE_ENABLE_ALL||s.BlendOp!=D3D11_BLEND_OP_ADD)return false;
 opaque=!s.BlendEnable;
 if(opaque){b.BlendEnable=TRUE;b.SrcBlend=D3D11_BLEND_ONE;b.DestBlend=D3D11_BLEND_ZERO;b.SrcBlendAlpha=D3D11_BLEND_ONE;b.DestBlendAlpha=D3D11_BLEND_ZERO;}
 else if((s.SrcBlend==D3D11_BLEND_SRC_ALPHA||s.SrcBlend==D3D11_BLEND_ONE||s.SrcBlend==D3D11_BLEND_ZERO)&&s.DestBlend==D3D11_BLEND_INV_SRC_ALPHA){b.SrcBlendAlpha=D3D11_BLEND_ONE;b.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;}
 else if((s.SrcBlend==D3D11_BLEND_SRC_ALPHA||s.SrcBlend==D3D11_BLEND_ONE)&&s.DestBlend==D3D11_BLEND_ONE){b.SrcBlendAlpha=D3D11_BLEND_ZERO;b.DestBlendAlpha=D3D11_BLEND_ONE;}
 else return false;
 b.BlendOpAlpha=D3D11_BLEND_OP_ADD;for(unsigned i=1;i<8;++i)out.RenderTarget[i]=b;return true;
}
// This is a screen-space VS only. The source fixed-function PS is retained;
// the source's legacy reconstruction branch is never an executable entry.
const char*HudEntries=R"hlsl(
cbuffer HudPolicy : register(b1) { float4 g_HudPolicy; };
PixelIn HudVS(VertexIn input) {
 PixelIn o; float rhw=(input.m_Position.w>0 && input.m_Position.w<1e30)?input.m_Position.w:1;
 o.m_Position=float4((input.m_Position.x+.5)*g_Target.z*2-1,1-(input.m_Position.y+.5)*g_Target.w*2,saturate(input.m_Position.z),1);
 o.m_Diffuse=input.m_Diffuse.zyxw;o.m_Specular=input.m_Specular.zyxw;
 o.m_Uv=float4(input.m_Uv0,input.m_Uv1)*rhw;o.m_Depth=input.m_Position.z;o.m_Rhw=rhw;o.m_Fog=float4(0,0,0,rhw);return o;
}
float4 HudPS(PixelIn input):SV_Target {float4 c=HudSourcePS(input);if(g_HudPolicy.x!=0)c.a=1;return c;}
)hlsl";
}
struct HudCapture::Impl {
 std::uint32_t domain=0;std::uint64_t scope=0;DWORD thread=0;
 ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> context;
 vr_dx11::packet::FramePacket packet;bool recording=false,failed=false;
 ComPtr<ID3D11VertexShader>vs;ComPtr<ID3D11PixelShader>ps;ComPtr<ID3D11InputLayout>layout;
 ComPtr<ID3D11Buffer>vertices,constants,policy;ComPtr<ID3D11DepthStencilState>noDepth;
 HMODULE compiler=nullptr;
 ~Impl(){if(compiler)FreeLibrary(compiler);}
 bool owned(ID3D11Device*d,ID3D11DeviceContext*c)const{return d&&c&&device.get()==d&&context.get()==c&&thread==GetCurrentThreadId()&&c->GetType()==D3D11_DEVICE_CONTEXT_IMMEDIATE;}
 HRESULT initialize(ID3D11Device*d,ID3D11DeviceContext*c){
  if(device)return owned(d,c)?S_OK:E_INVALIDARG;if(!d||!c||c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE||!sameDevice(c,d))return E_INVALIDARG;
  HRESULT hr=packet.initialize(d,c);if(FAILED(hr))return hr;device.retain(d);context.retain(c);thread=GetCurrentThreadId();return S_OK;
 }
 HRESULT shaders(){
  if(vs)return S_OK;compiler=LoadLibraryW(L"d3dcompiler_47.dll");if(!compiler)compiler=LoadLibraryW(L"d3dcompiler_43.dll");if(!compiler)return E_NOINTERFACE;
  using Compile=HRESULT(WINAPI*)(LPCVOID,SIZE_T,LPCSTR,const D3D_SHADER_MACRO*,ID3DInclude*,LPCSTR,LPCSTR,UINT,UINT,ID3DBlob**,ID3DBlob**);
  auto compile=reinterpret_cast<Compile>(GetProcAddress(compiler,"D3DCompile"));if(!compile)return E_NOINTERFACE;
  std::string source="#define MainVS LegacyUnusedVS\n#define MainPS HudSourcePS\n";source+=dx11z::shaders::SCENE;source+="\n#undef MainVS\n#undef MainPS\n";source+=HudEntries;
  ComPtr<ID3DBlob>v,p,error;HRESULT hr=compile(source.data(),source.size(),nullptr,nullptr,nullptr,"HudVS","vs_4_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,v.put(),error.put());if(FAILED(hr))return hr;
  if(FAILED(hr=compile(source.data(),source.size(),nullptr,nullptr,nullptr,"HudPS","ps_4_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,p.put(),error.put())))return hr;
  ComPtr<ID3D11VertexShader>newVS;ComPtr<ID3D11PixelShader>newPS;ComPtr<ID3D11InputLayout>newLayout;ComPtr<ID3D11Buffer>newVertices,newConstants,newPolicy;ComPtr<ID3D11DepthStencilState>newDepth;
  if(FAILED(hr=device->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,newVS.put()))||FAILED(hr=device->CreatePixelShader(p->GetBufferPointer(),p->GetBufferSize(),nullptr,newPS.put())))return hr;
  D3D11_INPUT_ELEMENT_DESC elements[]{{"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},{"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,16,D3D11_INPUT_PER_VERTEX_DATA,0},{"COLOR",1,DXGI_FORMAT_R8G8B8A8_UNORM,0,20,D3D11_INPUT_PER_VERTEX_DATA,0},{"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,24,D3D11_INPUT_PER_VERTEX_DATA,0},{"TEXCOORD",1,DXGI_FORMAT_R32G32_FLOAT,0,32,D3D11_INPUT_PER_VERTEX_DATA,0}};
  if(FAILED(hr=device->CreateInputLayout(elements,5,v->GetBufferPointer(),v->GetBufferSize(),newLayout.put())))return hr;
  D3D11_BUFFER_DESC b{};b.ByteWidth=static_cast<UINT>(MaxTriangles*3*sizeof(TL40));b.Usage=D3D11_USAGE_DYNAMIC;b.BindFlags=D3D11_BIND_VERTEX_BUFFER;b.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;if(FAILED(hr=device->CreateBuffer(&b,nullptr,newVertices.put())))return hr;
  b={};b.ByteWidth=160;b.Usage=D3D11_USAGE_DEFAULT;b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;if(FAILED(hr=device->CreateBuffer(&b,nullptr,newConstants.put())))return hr;b.ByteWidth=16;if(FAILED(hr=device->CreateBuffer(&b,nullptr,newPolicy.put())))return hr;
  D3D11_DEPTH_STENCIL_DESC depth{};depth.DepthFunc=D3D11_COMPARISON_ALWAYS;if(FAILED(hr=device->CreateDepthStencilState(&depth,newDepth.put())))return hr;
  vs=std::move(newVS);ps=std::move(newPS);layout=std::move(newLayout);vertices=std::move(newVertices);constants=std::move(newConstants);policy=std::move(newPolicy);noDepth=std::move(newDepth);return S_OK;
 }
 void discard(){packet.reset();recording=failed=false;domain=0;scope=0;}
};
HudCapture::HudCapture():impl_(std::make_unique<Impl>()){}HudCapture::~HudCapture()=default;
bool HudCapture::setDomain(std::uint32_t domain,std::uint64_t scope){auto&i=*impl_;if(domain>1||(domain==1&&!scope)||(domain==0&&scope)||(i.thread&&i.thread!=GetCurrentThreadId()))return false;i.domain=domain;i.scope=scope;return true;}
bool HudCapture::active()const{return impl_->domain==1&&impl_->scope&&(!impl_->thread||impl_->thread==GetCurrentThreadId());}
HRESULT HudCapture::captureTriangle(const void*input,const nfw_backend::Snapshot&cpu,ID3D11Device*d,ID3D11DeviceContext*c,ID3D11Texture2D*const textures[2]){
 if(!active())return S_FALSE;if(!input||!textures||cpu.thread!=GetCurrentThreadId())return E_INVALIDARG;auto&i=*impl_;HRESULT hr=i.initialize(d,c);if(FAILED(hr))return hr;
 auto*v=static_cast<const TL40*>(input);for(unsigned n=0;n<3;++n){for(float f:v[n].xyzw)if(!std::isfinite(f))return E_INVALIDARG;for(float f:v[n].uv0)if(!std::isfinite(f))return E_INVALIDARG;for(float f:v[n].uv1)if(!std::isfinite(f))return E_INVALIDARG;}
 Pipeline pipeline;if(!nfs5_material::buildPipeline(cpu,i.scope,pipeline))return E_INVALIDARG;D3D11_BLEND_DESC blend;bool opaque;if(!adaptBlend(pipeline.blend,blend,opaque))return DXGI_ERROR_UNSUPPORTED;
 if(!i.recording||i.packet.frame()!=cpu.flip){i.packet.reset();i.failed=false;vr_dx11::packet::Limits limits;limits.cpuBytes=32u*1024u*1024u;limits.textureBytes=256u*1024u*1024u;limits.batches=MaxTriangles;limits.textureVersions=2048;if(FAILED(hr=i.packet.begin(cpu.flip,limits)))return hr;i.recording=true;}
 if(i.failed)return E_FAIL;const std::uint16_t indices[]{0,1,2};vr_dx11::packet::BatchInput batch;batch.frame=cpu.flip;batch.vertices=input;batch.vertexCount=3;batch.vertexStride=40;batch.indices=indices;batch.indexCount=3;batch.state=&pipeline;batch.stateSize=sizeof pipeline;
 for(unsigned n=0;n<2;++n){if(pipeline.textureMask&(1u<<n)){if(!textures[n]||!sameDevice(textures[n],d))return E_INVALIDARG;D3D11_TEXTURE2D_DESC desc{};textures[n]->GetDesc(&desc);if(std::memcmp(&desc,cpu.bound[n].resourceDesc,sizeof desc))return E_INVALIDARG;batch.textures[n]={textures[n],pipeline.textures[n].revision};}else if(textures[n])return E_INVALIDARG;}
 hr=i.packet.append(batch);if(FAILED(hr))i.failed=true;return hr;
}
HRESULT HudCapture::render(ID3D11Device*d,ID3D11DeviceContext*c,ID3D11RenderTargetView*target,UINT width,UINT height,bool&drawn){
 drawn=false;auto&i=*impl_;if(!i.recording)return S_FALSE;if(!i.owned(d,c)||!target||!width||!height||width>8192||height>8192||!sameDevice(target,d))return E_INVALIDARG;
 if(i.failed)return E_FAIL;HRESULT hr=i.packet.seal();if(FAILED(hr))return hr;if(FAILED(hr=i.shaders()))return hr;
 struct Cached {Pipeline key{};nfs5material::MaterialSnapshot material;ComPtr<ID3D11BlendState>blend;bool opaque=false;};std::vector<Cached>cache;
 try{cache.reserve(MaxMaterialCache);std::vector<TL40>all(i.packet.batchCount()*3);for(std::size_t n=0;n<i.packet.batchCount();++n){const auto*b=i.packet.batch(n);if(!b||b->vertexStride!=40||b->vertexCount!=3||b->vertices.size()!=120||b->indices!=std::vector<std::uint16_t>{0,1,2}||b->state.size()!=sizeof(Pipeline))return E_INVALIDARG;std::memcpy(all.data()+n*3,b->vertices.data(),120);}
  D3D11_MAPPED_SUBRESOURCE mapped{};if(FAILED(hr=c->Map(i.vertices.get(),0,D3D11_MAP_WRITE_DISCARD,0,&mapped)))return hr;std::memcpy(mapped.pData,all.data(),all.size()*40);c->Unmap(i.vertices.get(),0);
  const float clear[4]{};c->ClearRenderTargetView(target,clear);c->OMSetRenderTargets(1,&target,nullptr);D3D11_VIEWPORT viewport{0,0,float(width),float(height),0,1};c->RSSetViewports(1,&viewport);
  c->IASetInputLayout(i.layout.get());UINT stride=40,offset=0;auto*vb=i.vertices.get();c->IASetVertexBuffers(0,1,&vb,&stride,&offset);c->IASetIndexBuffer(nullptr,DXGI_FORMAT_UNKNOWN,0);c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);c->VSSetShader(i.vs.get(),nullptr,0);c->PSSetShader(i.ps.get(),nullptr,0);c->GSSetShader(nullptr,nullptr,0);c->HSSetShader(nullptr,nullptr,0);c->DSSetShader(nullptr,nullptr,0);c->SetPredication(nullptr,FALSE);c->SOSetTargets(0,nullptr,nullptr);
  ID3D11Buffer*cb=i.constants.get(),*policy=i.policy.get();c->VSSetConstantBuffers(0,1,&cb);c->PSSetConstantBuffers(0,1,&cb);c->PSSetConstantBuffers(1,1,&policy);c->OMSetDepthStencilState(i.noDepth.get(),0);
  for(std::size_t n=0;n<i.packet.batchCount();++n){const auto*b=i.packet.batch(n);Pipeline p;std::memcpy(&p,b->state.data(),sizeof p);Pipeline key=p;key.flushSerial=0;Cached*found=nullptr;for(auto&v:cache)if(!std::memcmp(&v.key,&key,sizeof key)){found=&v;break;}
   Cached uncached;if(!found){Cached next;next.key=key;if(FAILED(hr=next.material.build(d,i.packet,n,{31,true})))return hr;D3D11_BLEND_DESC blend;if(!adaptBlend(p.blend,blend,next.opaque))return DXGI_ERROR_UNSUPPORTED;if(FAILED(hr=d->CreateBlendState(&blend,next.blend.put())))return hr;if(cache.size()<MaxMaterialCache){cache.push_back(std::move(next));found=&cache.back();}else{uncached=std::move(next);found=&uncached;}}
   const auto&m=found->material.material();c->UpdateSubresource(cb,0,nullptr,&p.constants,0,0);float opaque[4]{found->opaque?1.f:0.f,0,0,0};c->UpdateSubresource(policy,0,nullptr,opaque,0,0);
   ID3D11ShaderResourceView*views[]{m.textures[0].view,m.textures[1].view};ID3D11SamplerState*samplers[]{m.samplers[0],m.samplers[1]};c->PSSetShaderResources(0,2,views);c->PSSetSamplers(0,2,samplers);c->OMSetBlendState(found->blend.get(),m.blendFactor,m.sampleMask);c->RSSetState(m.rasterizer);
   // Keep the logical UI aspect used by HudVS. The physical source
   // viewport can differ because the desktop driver scales its render target.
   // Only this private HUD target is letterboxed; native eye views are untouched.
   const double logicalW=p.constants.target[0],logicalH=p.constants.target[1];if(logicalW<=0||logicalH<=0)return E_INVALIDARG;
   const double fit=std::min(double(width)/logicalW,double(height)/logicalH),fitW=logicalW*fit,fitH=logicalH*fit,ox=(double(width)-fitW)/2,oy=(double(height)-fitH)/2;
   D3D11_VIEWPORT hudViewport{float(ox),float(oy),float(fitW),float(fitH),0,1};c->RSSetViewports(1,&hudViewport);
   const double sx=fitW/p.viewport.Width,sy=fitH/p.viewport.Height;
   D3D11_RECT scissor{LONG(std::clamp(std::floor(ox+(p.scissor.left-p.viewport.TopLeftX)*sx),0.,double(width))),LONG(std::clamp(std::floor(oy+(p.scissor.top-p.viewport.TopLeftY)*sy),0.,double(height))),LONG(std::clamp(std::ceil(ox+(p.scissor.right-p.viewport.TopLeftX)*sx),0.,double(width))),LONG(std::clamp(std::ceil(oy+(p.scissor.bottom-p.viewport.TopLeftY)*sy),0.,double(height)))};c->RSSetScissorRects(1,&scissor);c->Draw(3,static_cast<UINT>(n*3));drawn=true;
  }ID3D11ShaderResourceView*none[2]{};c->PSSetShaderResources(0,2,none);return S_OK;
 }catch(const std::bad_alloc&){return E_OUTOFMEMORY;}
}
void HudCapture::discard(){impl_->discard();}void HudCapture::reset(){impl_=std::make_unique<Impl>();}
}
