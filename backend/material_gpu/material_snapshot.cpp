// SPDX-License-Identifier: GPL-3.0-or-later
#include "material_snapshot.hpp"
#include <algorithm>
#include <cstring>
#include <cmath>
#include <fstream>
#include <new>

namespace nfs5material {
namespace {
bool sameDevice(ID3D11DeviceChild*child,ID3D11Device*d){if(!child)return false;ComPtr<ID3D11Device> p;child->GetDevice(p.put());return p.get()==d;}
bool finite(const SceneConstants&c){
    for(float x:c.target)if(!std::isfinite(x))return false;
    for(float x:c.factor)if(!std::isfinite(x))return false;
    for(float x:c.fogColor)if(!std::isfinite(x))return false;
    for(float x:c.fogParams)if(!std::isfinite(x))return false;
    for(float x:c.alphaRef)if(!std::isfinite(x))return false;
    return true;
}
HRESULT layout(DXGI_FORMAT format,UINT w,UINT h,UINT&pitch,UINT&rows){
    if(!w||!h||w>8192||h>8192)return E_INVALIDARG;
    switch(format){
      case DXGI_FORMAT_B8G8R8A8_UNORM:case DXGI_FORMAT_R8G8B8A8_UNORM:pitch=w*4;rows=h;break;
      case DXGI_FORMAT_BC1_UNORM:pitch=((w+3)/4)*8;rows=(h+3)/4;break;
      case DXGI_FORMAT_BC2_UNORM:pitch=((w+3)/4)*16;rows=(h+3)/4;break;
      default:return DXGI_ERROR_UNSUPPORTED;
    }return S_OK;
}
HRESULT validateAsset(const TextureAsset&a,std::uint64_t&bytes){
    if(!a.key.identity||!a.key.revision||a.mips.empty()||a.mips.size()>14)return E_INVALIDARG;
    UINT w=a.mips[0].width,h=a.mips[0].height,maxMips=1;
    for(UINT n=std::max(w,h);n>1;n>>=1)++maxMips;
    if(a.mips.size()>maxMips)return E_INVALIDARG;
    bytes=0;for(const auto&m:a.mips){UINT pitch=0,rows=0;HRESULT hr=layout(a.format,w,h,pitch,rows);if(FAILED(hr))return hr;
        if(m.width!=w||m.height!=h||m.pitch!=pitch||m.data.size()!=static_cast<std::uint64_t>(pitch)*rows)return E_INVALIDARG;
        bytes+=m.data.size();if(bytes>256u*1024u*1024u)return E_OUTOFMEMORY;
        w=std::max(1u,w/2);h=std::max(1u,h/2);
    }return S_OK;
}
HRESULT validateState(const PipelineState&s){
    if(s.version!=1||s.bytes!=sizeof(s)||!s.frame||!s.flushSerial||s.reserved||s.textureMask>3||!finite(s.constants)||
       static_cast<unsigned>(s.constants.flags[3])!=s.textureMask||
       (s.constants.flags[0]!=0&&s.constants.flags[0]!=1)||(s.constants.flags[1]!=0&&s.constants.flags[1]!=1)||
       s.constants.flags[2]<1||s.constants.flags[2]>8)return E_INVALIDARG;
    for(unsigned stage=0;stage<2;++stage){
        for(const auto*op:{s.constants.colorOp[stage],s.constants.alphaOp[stage]}){
            if(op[0]<1||op[0]>16)return DXGI_ERROR_UNSUPPORTED;
            for(unsigned n=1;n<3;++n)if(op[n]<0||(op[n]&~0x3f)||(op[n]&15)>4)return DXGI_ERROR_UNSUPPORTED;
        }
        if(s.textureMask&(1u<<stage)){
            if(!s.textures[stage].identity||!s.textures[stage].revision||s.views[stage].ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D)return E_INVALIDARG;
        }else if(s.textures[stage].identity||s.textures[stage].revision)return E_INVALIDARG;
        const auto&sampler=s.samplers[stage];
        if(!std::isfinite(sampler.MipLODBias)||!std::isfinite(sampler.MinLOD)||!std::isfinite(sampler.MaxLOD))return E_INVALIDARG;
        for(float v:sampler.BorderColor)if(!std::isfinite(v))return E_INVALIDARG;
    }
    for(float v:s.blendFactor)if(!std::isfinite(v))return E_INVALIDARG;
    if(!std::isfinite(s.viewport.TopLeftX)||!std::isfinite(s.viewport.TopLeftY)||!std::isfinite(s.viewport.Width)||!std::isfinite(s.viewport.Height)||
       !std::isfinite(s.viewport.MinDepth)||!std::isfinite(s.viewport.MaxDepth)||s.viewport.Width<=0||s.viewport.Height<=0)return E_INVALIDARG;
    return S_OK;
}
#pragma pack(push,1)
struct DiskHeader {char magic[8];std::uint32_t version,bytes,width,height,mips,format;std::uint64_t identity,revision,dataBytes;std::uint32_t mipEntryBytes,reserved;};
struct DiskMip {std::uint32_t width,height,pitch,bytes;};
#pragma pack(pop)
static_assert(sizeof(DiskHeader)==64&&sizeof(DiskMip)==16);
}
HRESULT capturePipelineWithConstants(ID3D11DeviceContext*c,const SceneConstants&constants,
        std::uint64_t frame,std::uint64_t serial,const std::array<TextureKey,2>&keys,PipelineState&out,Bindings&bindings){
    if(!c||c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE||!frame||!serial)return E_INVALIDARG;
    PipelineState s{};Bindings pending;s.frame=frame;s.flushSerial=serial;s.constants=constants;s.textures=keys;
    ComPtr<ID3D11BlendState> blend;ComPtr<ID3D11DepthStencilState> depth;ComPtr<ID3D11RasterizerState> raster;
    c->OMGetBlendState(blend.put(),s.blendFactor,&s.sampleMask);c->OMGetDepthStencilState(depth.put(),&s.stencilRef);c->RSGetState(raster.put());
    if(!blend||!depth||!raster)return E_UNEXPECTED;
    blend->GetDesc(&s.blend);depth->GetDesc(&s.depth);raster->GetDesc(&s.raster);
    UINT nv=1,ns=1;c->RSGetViewports(&nv,&s.viewport);c->RSGetScissorRects(&ns,&s.scissor);
    if(nv!=1||ns!=1)return DXGI_ERROR_UNSUPPORTED;
    ID3D11SamplerState*rawSampler[2]{};ID3D11ShaderResourceView*rawView[2]{};
    c->PSGetSamplers(0,2,rawSampler);c->PSGetShaderResources(0,2,rawView);
    std::array<ComPtr<ID3D11SamplerState>,2> samplers;std::array<ComPtr<ID3D11ShaderResourceView>,2> views;
    for(unsigned i=0;i<2;++i){*samplers[i].put()=rawSampler[i];*views[i].put()=rawView[i];}
    for(unsigned i=0;i<2;++i){if(!samplers[i])return E_UNEXPECTED;samplers[i]->GetDesc(&s.samplers[i]);
        if(views[i]){s.textureMask|=1u<<i;views[i]->GetDesc(&s.views[i]);ComPtr<ID3D11Resource> resource;views[i]->GetResource(resource.put());
            HRESULT hr=resource->QueryInterface(__uuidof(ID3D11Texture2D),reinterpret_cast<void**>(pending.textures[i].put()));if(FAILED(hr))return hr;
        }
    }
    HRESULT hr=validateState(s);if(FAILED(hr))return hr;
    out=s;bindings=std::move(pending);return S_OK;
}
HRESULT capturePipeline(ID3D11DeviceContext*c,std::uint64_t frame,std::uint64_t serial,
        const std::array<TextureKey,2>&keys,PipelineState&out,Bindings&bindings){
    if(!c||c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)return E_INVALIDARG;
    ComPtr<ID3D11Device>d;c->GetDevice(d.put());ComPtr<ID3D11Buffer> source;c->PSGetConstantBuffers(0,1,source.put());if(!source)return E_UNEXPECTED;
    D3D11_BUFFER_DESC desc{};source->GetDesc(&desc);if(desc.ByteWidth!=sizeof(SceneConstants))return DXGI_ERROR_UNSUPPORTED;
    desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;desc.MiscFlags=0;
    ComPtr<ID3D11Buffer> staging;HRESULT hr=d->CreateBuffer(&desc,nullptr,staging.put());if(FAILED(hr))return hr;
    c->CopyResource(staging.get(),source.get());D3D11_MAPPED_SUBRESOURCE map{};
    if(FAILED(hr=c->Map(staging.get(),0,D3D11_MAP_READ,0,&map)))return hr;
    SceneConstants constants;std::memcpy(&constants,map.pData,sizeof(constants));c->Unmap(staging.get(),0);
    return capturePipelineWithConstants(c,constants,frame,serial,keys,out,bindings);
}
HRESULT readbackTexture(ID3D11DeviceContext*c,const vr_dx11::packet::FramePacket&packet,
        std::size_t index,std::uint64_t identity,TextureAsset&out){
    const auto*v=packet.texture(index);if(!v||!c||!identity||c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)return E_INVALIDARG;
    ComPtr<ID3D11Device>d;c->GetDevice(d.put());if(!sameDevice(v->snapshot.get(),d.get()))return E_INVALIDARG;
    D3D11_TEXTURE2D_DESC desc{};v->snapshot->GetDesc(&desc);if(desc.ArraySize!=1||desc.SampleDesc.Count!=1||desc.SampleDesc.Quality||!desc.MipLevels||desc.MipLevels>14)return E_INVALIDARG;
    UINT pitch=0,rows=0;HRESULT hr=layout(desc.Format,desc.Width,desc.Height,pitch,rows);if(FAILED(hr))return hr;
    desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;desc.BindFlags=desc.MiscFlags=0;
    ComPtr<ID3D11Texture2D> staging;if(FAILED(hr=d->CreateTexture2D(&desc,nullptr,staging.put())))return hr;
    c->CopyResource(staging.get(),v->snapshot.get());
    try{TextureAsset a;a.key={identity,v->revision};a.format=desc.Format;UINT w=desc.Width,h=desc.Height;
        for(UINT level=0;level<desc.MipLevels;++level){if(FAILED(hr=layout(desc.Format,w,h,pitch,rows)))return hr;
            Mip m{w,h,pitch,std::vector<std::uint8_t>(static_cast<std::size_t>(pitch)*rows)};
            D3D11_MAPPED_SUBRESOURCE map{};if(FAILED(hr=c->Map(staging.get(),level,D3D11_MAP_READ,0,&map)))return hr;
            if(map.RowPitch<pitch){c->Unmap(staging.get(),level);return E_UNEXPECTED;}
            for(UINT row=0;row<rows;++row)std::memcpy(m.data.data()+row*pitch,static_cast<const unsigned char*>(map.pData)+row*map.RowPitch,pitch);
            c->Unmap(staging.get(),level);a.mips.push_back(std::move(m));w=std::max(1u,w/2);h=std::max(1u,h/2);
        }out=std::move(a);return S_OK;
    }catch(const std::bad_alloc&){return E_OUTOFMEMORY;}
}
HRESULT uploadTexture(ID3D11Device*d,const TextureAsset&a,ID3D11Texture2D**out){
    if(!d||!out)return E_INVALIDARG;std::uint64_t bytes=0;HRESULT hr=validateAsset(a,bytes);if(FAILED(hr))return hr;
    D3D11_TEXTURE2D_DESC desc{};desc.Width=a.mips[0].width;desc.Height=a.mips[0].height;desc.MipLevels=static_cast<UINT>(a.mips.size());desc.ArraySize=1;
    desc.Format=a.format;desc.SampleDesc.Count=1;desc.Usage=D3D11_USAGE_DEFAULT;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    std::array<D3D11_SUBRESOURCE_DATA,14> data{};for(unsigned n=0;n<a.mips.size();++n){data[n].pSysMem=a.mips[n].data.data();data[n].SysMemPitch=a.mips[n].pitch;}
    return d->CreateTexture2D(&desc,data.data(),out);
}
HRESULT writeTexture(const std::filesystem::path&path,const TextureAsset&a){
    std::uint64_t bytes=0;HRESULT hr=validateAsset(a,bytes);if(FAILED(hr))return hr;
    DiskHeader h{{'N','F','M','A','T','X','0','1'},1,64,a.mips[0].width,a.mips[0].height,static_cast<UINT>(a.mips.size()),static_cast<UINT>(a.format),a.key.identity,a.key.revision,bytes,16,0};
    std::ofstream f(path,std::ios::binary);if(!f)return E_FAIL;f.write(reinterpret_cast<const char*>(&h),sizeof(h));
    for(const auto&m:a.mips){DiskMip d{m.width,m.height,m.pitch,static_cast<UINT>(m.data.size())};f.write(reinterpret_cast<const char*>(&d),sizeof(d));}
    for(const auto&m:a.mips)f.write(reinterpret_cast<const char*>(m.data.data()),m.data.size());return f?S_OK:E_FAIL;
}
HRESULT readTexture(const std::filesystem::path&path,TextureAsset&out){
    std::ifstream f(path,std::ios::binary|std::ios::ate);if(!f)return E_FAIL;
    const auto size=f.tellg();if(size<64||size>256u*1024u*1024u+64+14*16)return E_INVALIDARG;f.seekg(0);
    DiskHeader h{};f.read(reinterpret_cast<char*>(&h),sizeof(h));
    if(std::memcmp(h.magic,"NFMATX01",8)||h.version!=1||h.bytes!=64||h.reserved||h.mipEntryBytes!=16||!h.mips||h.mips>14||!h.identity||!h.revision||
       h.dataBytes>256u*1024u*1024u||static_cast<std::uint64_t>(size)!=64+h.mips*16+h.dataBytes)return E_INVALIDARG;
    try{TextureAsset a;a.key={h.identity,h.revision};a.format=static_cast<DXGI_FORMAT>(h.format);std::array<DiskMip,14> entries{};
        f.read(reinterpret_cast<char*>(entries.data()),h.mips*16);UINT w=h.width,height=h.height;std::uint64_t sum=0;
        UINT maxMips=1;for(UINT n=std::max(w,height);n>1;n>>=1)++maxMips;if(h.mips>maxMips)return E_INVALIDARG;
        for(UINT n=0;n<h.mips;++n){UINT pitch=0,rows=0;HRESULT hr=layout(a.format,w,height,pitch,rows);if(FAILED(hr))return hr;
            const auto&e=entries[n];if(e.width!=w||e.height!=height||e.pitch!=pitch||e.bytes!=static_cast<std::uint64_t>(pitch)*rows)return E_INVALIDARG;
            sum+=e.bytes;if(sum>h.dataBytes)return E_INVALIDARG;Mip m{w,height,pitch,std::vector<std::uint8_t>(e.bytes)};
            f.read(reinterpret_cast<char*>(m.data.data()),m.data.size());if(!f)return E_FAIL;a.mips.push_back(std::move(m));w=std::max(1u,w/2);height=std::max(1u,height/2);
        }if(sum!=h.dataBytes)return E_INVALIDARG;out=std::move(a);return S_OK;
    }catch(const std::bad_alloc&){return E_OUTOFMEMORY;}
}
unsigned requiredAttributes(const PipelineState&s){
    unsigned current=Diffuse;const auto arg=[&](int a,unsigned now,unsigned uv){switch(a&15){case 0:return unsigned(Diffuse);case 1:return now;case 2:return uv;case 3:return 0u;default:return unsigned(Specular);}};
    const auto combine=[&](const int*op,unsigned now,unsigned uv){unsigned a=arg(op[1],now,uv),b=arg(op[2],now,uv);unsigned result=op[0]==2?a:op[0]==3?b:a|b;
        if(op[0]==12)result|=Diffuse;if(op[0]==13||op[0]==15)result|=uv;if(op[0]==16)result|=now;return result;};
    if(s.constants.colorOp[0][0]>1)for(unsigned stage=0;stage<2;++stage){if(s.constants.colorOp[stage][0]<=1)break;
        const unsigned uv=(s.textureMask&(1u<<stage))?(stage?Uv1:Uv0):0;
        const unsigned before=current;current=combine(s.constants.colorOp[stage],before,uv);
        current|=s.constants.alphaOp[stage][0]>1?combine(s.constants.alphaOp[stage],before,uv):before;
    }
    if(s.constants.flags[1]||(s.constants.flags[0]&&s.constants.fogParams[3]==0))current|=Specular;
    if(s.textureMask&1)current|=Uv0;if(s.textureMask&2)current|=Uv1;return current|Position;
}
HRESULT MaterialSnapshot::build(ID3D11Device*d,const vr_dx11::packet::FramePacket&p,std::size_t index,AttributeProof proof){
    const auto*b=p.batch(index);if(!d||!b||b->state.size()!=sizeof(PipelineState))return E_INVALIDARG;
    PipelineState s;std::memcpy(&s,b->state.data(),sizeof(s));HRESULT hr=validateState(s);if(FAILED(hr))return hr;
    if(s.frame!=p.frame()||!proof.desktopVertexTreatmentResolved||(proof.known&requiredAttributes(s))!=requiredAttributes(s))return E_INVALIDARG;
    MaterialSnapshot next;next.material_.constants=s.constants;next.material_.stencilRef=s.stencilRef;next.material_.sampleMask=s.sampleMask;
    std::memcpy(next.material_.blendFactor,s.blendFactor,sizeof(s.blendFactor));
    if(FAILED(hr=d->CreateBlendState(&s.blend,next.blend_.put()))||FAILED(hr=d->CreateDepthStencilState(&s.depth,next.depth_.put()))||FAILED(hr=d->CreateRasterizerState(&s.raster,next.raster_.put())))return hr;
    for(unsigned stage=0;stage<2;++stage){if(FAILED(hr=d->CreateSamplerState(&s.samplers[stage],next.samplers_[stage].put())))return hr;
        if(s.textureMask&(1u<<stage)){
            const auto*v=p.texture(b->textures[stage]);if(!v||v->revision!=s.textures[stage].revision||!sameDevice(v->snapshot.get(),d))return E_INVALIDARG;
            D3D11_TEXTURE2D_DESC td{};v->snapshot->GetDesc(&td);const auto&sd=s.views[stage];
            const UINT levels=sd.Texture2D.MipLevels==UINT(-1)?td.MipLevels-sd.Texture2D.MostDetailedMip:sd.Texture2D.MipLevels;
            if(sd.Format!=td.Format||sd.Texture2D.MostDetailedMip>=td.MipLevels||!levels||levels>td.MipLevels-sd.Texture2D.MostDetailedMip)return E_INVALIDARG;
            if(FAILED(hr=d->CreateShaderResourceView(v->snapshot.get(),&sd,next.views_[stage].put())))return hr;
            next.material_.textures[stage]={next.views_[stage].get(),p.frame(),v->revision};
        }else if(b->textures[stage]!=vr_dx11::packet::NoTexture)return E_INVALIDARG;
    }
    next.material_.blend=next.blend_.get();next.material_.depth=next.depth_.get();next.material_.rasterizer=next.raster_.get();
    for(unsigned n=0;n<2;++n)next.material_.samplers[n]=next.samplers_[n].get();
    *this=std::move(next);return S_OK;
}
} // namespace nfs5material
