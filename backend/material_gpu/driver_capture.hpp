#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
#include "material_snapshot.hpp"
namespace nfmcollector {
struct SourceTag {std::uint64_t program=0;std::uint32_t attribute=0;std::uint64_t evidence=0;};
SourceTag currentSource();
std::uint64_t nextTextureIdentity();
struct Span {
    std::uint64_t program=0;
    std::uint32_t attribute=0,firstIndex=0,indexCount=0,rawBypass=0;
    std::uint64_t drawEvidence=0;
    float projectedDepthBias=0;
    std::uint32_t whiteDiffuse=0,fogTableActive=0;
    std::array<std::uint8_t,256> invertedFogTable{};
};
struct ObservedTexture {
    SourceTag source{};std::size_t slot=vr_dx11::packet::NoTexture;
    nfs5material::TextureKey key{};
};
class Collector {
    vr_dx11::packet::FramePacket packet_;
    std::vector<Span> pending_;
    std::vector<std::vector<Span>> spans_;
    std::vector<std::string> clears_;
    std::vector<ObservedTexture> observedTextures_;
    std::filesystem::path session_;
    std::uint64_t frame_=0,flushSerial_=0;
    unsigned capturedFrames_=0,boundaries_=0;
    bool active_=false,failed_=false,qualified_=false,finished_=false;
    HRESULT finish(ID3D11DeviceContext*,ID3D11Texture2D*);
    void failure();
public:
    bool retainTexture(ID3D11Texture2D*,nfs5material::TextureKey);
    void index(std::uint32_t first,float bias,bool white,bool fog,const std::array<std::uint8_t,256>&,bool raw=false);
    bool collecting()const{return active_&&!failed_;} // index() does nothing otherwise
    void clearPending(){pending_.clear();}
    void clear(const D3D11_RECT&,bool full,bool depthOnly,const float color[4],float depth);
    // Called exactly after the ORIGINAL PageFlip Flush, before new-frame writes.
    // No extra backend Flush/Draw/Present, no state binding changes.
    void boundary(ID3D11Device*,ID3D11DeviceContext*,ID3D11Texture2D*,std::uint64_t flip);
    void record(ID3D11DeviceContext*,const nfs5material::SceneConstants&,
                const void*vertices,std::size_t vertexCount,const std::uint16_t*indices,std::size_t indexCount,
                unsigned primitiveSize,const std::array<nfs5material::TextureKey,2>&);
    void abort();
};
} // namespace nfmcollector
