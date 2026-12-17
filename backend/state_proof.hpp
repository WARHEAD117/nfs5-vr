#pragma once
// Getter-only independent equality evidence in addition to the D3D11.1 state
// object isolation. Asynchronous queries are not state-swapped; this backend
// does not create/begin them. No engine scene/getter calls occur here.
#include <d3d11.h>
#include <array>
#include <bit>
#include <cstdint>
#include <vector>
namespace nfs5_live {
struct StateProof {
 std::vector<std::uint64_t> values;
 void add(std::uint64_t v){values.push_back(v);}
 template<class T>void ptr(T*p){add(reinterpret_cast<std::uintptr_t>(p));if(p)p->Release();}
 template<class T,std::size_t N>void ptrs(std::array<T*,N>&p){for(auto*x:p)ptr(x);}
 template<class T>void pod(const T&v){const auto*p=reinterpret_cast<const std::uint8_t*>(&v);for(unsigned n=0;n<sizeof v;++n)add(p[n]);}
 explicit StateProof(ID3D11DeviceContext*c){
  ID3D11InputLayout*layout=nullptr;c->IAGetInputLayout(&layout);ptr(layout);
  std::array<ID3D11Buffer*,32>vb{};UINT stride[32]{},offset[32]{};c->IAGetVertexBuffers(0,32,vb.data(),stride,offset);ptrs(vb);for(auto v:stride)add(v);for(auto v:offset)add(v);
  ID3D11Buffer*ib=nullptr;DXGI_FORMAT fmt{};UINT io=0;c->IAGetIndexBuffer(&ib,&fmt,&io);ptr(ib);add(fmt);add(io);D3D11_PRIMITIVE_TOPOLOGY top{};c->IAGetPrimitiveTopology(&top);add(top);
  std::array<ID3D11ClassInstance*,256>classes{};UINT count;
#define NFS5_STAGE(S,TYPE) {TYPE*shader=nullptr;count=256;c->S##GetShader(&shader,classes.data(),&count);ptr(shader);add(count);for(UINT n=0;n<count;++n)ptr(classes[n]);std::array<ID3D11Buffer*,14>cb{};c->S##GetConstantBuffers(0,14,cb.data());ptrs(cb);std::array<ID3D11ShaderResourceView*,128>srv{};c->S##GetShaderResources(0,128,srv.data());ptrs(srv);std::array<ID3D11SamplerState*,16>sam{};c->S##GetSamplers(0,16,sam.data());ptrs(sam);}
  NFS5_STAGE(VS,ID3D11VertexShader);NFS5_STAGE(PS,ID3D11PixelShader);NFS5_STAGE(GS,ID3D11GeometryShader);NFS5_STAGE(HS,ID3D11HullShader);NFS5_STAGE(DS,ID3D11DomainShader);NFS5_STAGE(CS,ID3D11ComputeShader);
#undef NFS5_STAGE
  std::array<ID3D11UnorderedAccessView*,8>cu{};c->CSGetUnorderedAccessViews(0,8,cu.data());ptrs(cu);
  std::array<ID3D11RenderTargetView*,8>rt{};ID3D11DepthStencilView*ds=nullptr;c->OMGetRenderTargets(8,rt.data(),&ds);ptrs(rt);ptr(ds);
  std::array<ID3D11UnorderedAccessView*,8>ou{};c->OMGetRenderTargetsAndUnorderedAccessViews(0,nullptr,nullptr,0,8,ou.data());ptrs(ou);
  ID3D11BlendState*b=nullptr;FLOAT blend[4]{};UINT mask=0;c->OMGetBlendState(&b,blend,&mask);ptr(b);for(float x:blend)add(std::bit_cast<std::uint32_t>(x));add(mask);
  ID3D11DepthStencilState*d=nullptr;UINT sr=0;c->OMGetDepthStencilState(&d,&sr);ptr(d);add(sr);
  ID3D11RasterizerState*r=nullptr;c->RSGetState(&r);ptr(r);std::array<D3D11_VIEWPORT,16>vp{};count=16;c->RSGetViewports(&count,vp.data());add(count);for(UINT n=0;n<count;++n)pod(vp[n]);std::array<D3D11_RECT,16>sc{};count=16;c->RSGetScissorRects(&count,sc.data());add(count);for(UINT n=0;n<count;++n)pod(sc[n]);
  std::array<ID3D11Buffer*,4>so{};c->SOGetTargets(4,so.data());ptrs(so);ID3D11Predicate*p=nullptr;BOOL pv=FALSE;c->GetPredication(&p,&pv);ptr(p);add(pv);
 }
 bool operator==(const StateProof&b)const{return values==b.values;}
};
}
