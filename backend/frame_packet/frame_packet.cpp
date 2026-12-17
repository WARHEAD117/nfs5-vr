// SPDX-License-Identifier: GPL-3.0-or-later
#include "frame_packet.hpp"
#include <algorithm>
#include <cstring>
#include <new>

namespace vr_dx11::packet {
HRESULT FramePacket::initialize(ID3D11Device *device,ID3D11DeviceContext *context){
    if(!device||!context||context->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)return E_INVALIDARG;
    ComPtr<ID3D11Device> owner;context->GetDevice(owner.put());if(owner.get()!=device)return E_INVALIDARG;
    reset();device_.retain(device);context_.retain(context);return S_OK;
}
void FramePacket::reset(){
    batches_.clear();versions_.clear();frame_=cpuBytes_=textureBytes_=0;recording_=sealed_=invalid_=false;
}
HRESULT FramePacket::begin(std::uint64_t frame,Limits limits){
    if(!device_||!context_)return E_UNEXPECTED;
    if(!limits.cpuBytes||!limits.textureBytes||!limits.batches||!limits.textureVersions||
       limits.cpuBytes>64u*1024u*1024u||limits.textureBytes>256u*1024u*1024u||
       limits.batches>4096||limits.textureVersions>2048)return E_INVALIDARG;
    reset();limits_=limits;frame_=frame;recording_=true;return S_OK;
}
HRESULT FramePacket::validateTexture(TextureInput input,D3D11_TEXTURE2D_DESC &desc,std::uint64_t &bytes)const{
    if(!input.texture||!input.revision)return E_INVALIDARG;
    ComPtr<ID3D11Device> owner;input.texture->GetDevice(owner.put());if(owner.get()!=device_.get())return E_INVALIDARG;
    input.texture->GetDesc(&desc);
    if(!desc.Width||!desc.Height||desc.Width>8192||desc.Height>8192||desc.ArraySize!=1||
       desc.SampleDesc.Count!=1||desc.SampleDesc.Quality||!desc.MipLevels||desc.MiscFlags||
       !(desc.BindFlags&D3D11_BIND_SHADER_RESOURCE)||desc.CPUAccessFlags||desc.Usage!=D3D11_USAGE_DEFAULT)return E_INVALIDARG;
    unsigned block=0,texel=0;
    switch(desc.Format){
      case DXGI_FORMAT_R8G8B8A8_UNORM:case DXGI_FORMAT_B8G8R8A8_UNORM:texel=4;break;
      case DXGI_FORMAT_BC1_UNORM:block=8;break;
      case DXGI_FORMAT_BC2_UNORM:block=16;break;
      default:return DXGI_ERROR_UNSUPPORTED;
    }
    unsigned maxMips=1;for(UINT n=std::max(desc.Width,desc.Height);n>1;n>>=1)++maxMips;
    if(desc.MipLevels>maxMips)return E_INVALIDARG;
    bytes=0;UINT w=desc.Width,h=desc.Height;
    for(UINT i=0;i<desc.MipLevels;i++){
      bytes+=block?static_cast<std::uint64_t>((w+3)/4)*((h+3)/4)*block:static_cast<std::uint64_t>(w)*h*texel;
      w=std::max(1u,w/2);h=std::max(1u,h/2);
    }
    return S_OK;
}
HRESULT FramePacket::clone(TextureInput input,const D3D11_TEXTURE2D_DESC &source,std::uint64_t bytes,TextureVersion &out){
    if(input.immutableSnapshot){
        D3D11_TEXTURE2D_DESC d{};std::uint64_t n=0;HRESULT hr=validateTexture({input.immutableSnapshot,input.revision},d,n);
        if(FAILED(hr)||d.Width!=source.Width||d.Height!=source.Height||d.Format!=source.Format||d.MipLevels!=source.MipLevels||n!=bytes||!input.immutableView)return E_INVALIDARG;
        ComPtr<ID3D11Resource>r;input.immutableView->GetResource(r.put());if(r.get()!=input.immutableSnapshot)return E_INVALIDARG;
        out.identity.retain(input.texture);out.snapshot.retain(input.immutableSnapshot);out.view.retain(input.immutableView);out.revision=input.revision;out.bytes=bytes;return S_OK;
    }
    D3D11_TEXTURE2D_DESC desc=source;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    HRESULT hr=device_->CreateTexture2D(&desc,nullptr,out.snapshot.put());if(FAILED(hr))return hr;
    hr=device_->CreateShaderResourceView(out.snapshot.get(),nullptr,out.view.put());if(FAILED(hr))return hr;
    // Ordered before future producer UpdateSubresource/Copy writes on this
    // immediate context. No CPU readback/wait and no source binding changes.
    context_->CopyResource(out.snapshot.get(),input.texture);
    hr=device_->GetDeviceRemovedReason();if(FAILED(hr))return hr;
    out.identity.retain(input.texture);out.revision=input.revision;out.bytes=bytes;return S_OK;
}
HRESULT FramePacket::append(const BatchInput &input){
    if(!recording_||sealed_||invalid_)return E_UNEXPECTED;
    HRESULT hr=appendImpl(input);if(FAILED(hr))invalid_=true;return hr;
}
HRESULT FramePacket::retainTexture(TextureInput input,std::size_t&slot){
    slot=NoTexture;
    if(!recording_||sealed_||invalid_)return E_UNEXPECTED;
    D3D11_TEXTURE2D_DESC desc{};std::uint64_t bytes=0;
    HRESULT hr=validateTexture(input,desc,bytes);
    if(FAILED(hr)){invalid_=true;return hr;}
    for(std::size_t n=0;n<versions_.size();++n)
      if(versions_[n].identity.get()==input.texture&&versions_[n].revision==input.revision){slot=n;return S_OK;}
    if(versions_.size()>=limits_.textureVersions||bytes>limits_.textureBytes-textureBytes_){invalid_=true;return E_OUTOFMEMORY;}
    try{
      versions_.reserve(versions_.size()+1);TextureVersion created;
      hr=clone(input,desc,bytes,created);if(FAILED(hr)){invalid_=true;return hr;}
      slot=versions_.size();versions_.push_back(std::move(created));textureBytes_+=bytes;return S_OK;
    }catch(const std::bad_alloc&){invalid_=true;return E_OUTOFMEMORY;}
}
HRESULT FramePacket::appendImpl(const BatchInput &input){
    if(input.frame!=frame_||input.primitiveSize<1||input.primitiveSize>3||!input.vertices||!input.indices||
       !input.vertexCount||input.vertexCount>65536||input.vertexStride<16||input.vertexStride>64||
       !input.indexCount||input.indexCount>MaxIndexCount||input.indexCount%input.primitiveSize||
       input.stateSize>4096||input.sourceSize>4096||(!input.state&&input.stateSize)||(!input.source&&input.sourceSize))return E_INVALIDARG;
    const std::uint64_t vertexBytes=static_cast<std::uint64_t>(input.vertexCount)*input.vertexStride;
    const std::uint64_t addedCpu=vertexBytes+input.indexCount*sizeof(std::uint16_t)+input.stateSize+input.sourceSize;
    if(batches_.size()>=limits_.batches||addedCpu>limits_.cpuBytes-cpuBytes_)return E_OUTOFMEMORY;
    for(std::size_t n=0;n<input.indexCount;n++)if(input.indices[n]>=input.vertexCount)return E_INVALIDARG;
    std::array<std::size_t,2> slots{NoTexture,NoTexture};
    std::array<D3D11_TEXTURE2D_DESC,2> descriptions{};std::array<std::uint64_t,2> sizes{};
    unsigned newCount=0;std::uint64_t addedGpu=0;
    for(unsigned stage=0;stage<2;stage++){
      const auto &t=input.textures[stage];if(!t.texture){if(t.revision)return E_INVALIDARG;continue;}
      HRESULT hr=validateTexture(t,descriptions[stage],sizes[stage]);if(FAILED(hr))return hr;
      for(std::size_t n=0;n<versions_.size();n++)if(versions_[n].identity.get()==t.texture&&versions_[n].revision==t.revision){slots[stage]=n;break;}
      if(slots[stage]!=NoTexture)continue;
      if(stage&&t.texture==input.textures[0].texture&&t.revision==input.textures[0].revision){slots[stage]=slots[0];sizes[stage]=0;continue;}
      slots[stage]=versions_.size()+newCount++;addedGpu+=sizes[stage];
    }
    if(newCount>limits_.textureVersions-versions_.size()||addedGpu>limits_.textureBytes-textureBytes_)return E_OUTOFMEMORY;
    try{
      Batch pending;pending.primitiveSize=input.primitiveSize;pending.vertexCount=input.vertexCount;pending.vertexStride=input.vertexStride;pending.textures=slots;
      pending.vertices.resize(static_cast<std::size_t>(vertexBytes));std::memcpy(pending.vertices.data(),input.vertices,pending.vertices.size());
      pending.indices.assign(input.indices,input.indices+input.indexCount);
      if(input.stateSize){pending.state.resize(input.stateSize);std::memcpy(pending.state.data(),input.state,input.stateSize);}
      if(input.sourceSize){pending.source.resize(input.sourceSize);std::memcpy(pending.source.data(),input.source,input.sourceSize);}
      // Complete potentially-throwing allocations before committing any record.
      versions_.reserve(versions_.size()+newCount);batches_.reserve(batches_.size()+1);
      std::array<TextureVersion,2> created;unsigned next=0;
      for(unsigned stage=0;stage<2;stage++){
        if(slots[stage]==NoTexture||slots[stage]<versions_.size()||!sizes[stage])continue;
        HRESULT hr=clone(input.textures[stage],descriptions[stage],sizes[stage],created[next++]);if(FAILED(hr))return hr;
      }
      for(unsigned n=0;n<next;n++)versions_.push_back(std::move(created[n]));
      batches_.push_back(std::move(pending));cpuBytes_+=addedCpu;textureBytes_+=addedGpu;return S_OK;
    }catch(const std::bad_alloc&){return E_OUTOFMEMORY;}
}
HRESULT FramePacket::seal(){
    if(!recording_||sealed_||invalid_||(batches_.empty()&&versions_.empty()))return E_UNEXPECTED;
    recording_=false;sealed_=true;return S_OK;
}
}
