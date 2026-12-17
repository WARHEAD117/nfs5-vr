#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
#include "../stereo/stereo_targets.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace vr_dx11::packet {
// Producer must increment revision before EVERY update/copy/write to a texture.
// A retained source identity prevents freed-address reuse within this packet.
struct TextureInput { ID3D11Texture2D *texture=nullptr; std::uint64_t revision=0;
    // Trusted internal immutable generation cache only. Source identity remains
    // retained; same device/description/view ownership is validated on import.
    ID3D11Texture2D *immutableSnapshot=nullptr;ID3D11ShaderResourceView *immutableView=nullptr;
};
struct BatchInput {
    std::uint64_t frame=0;
    unsigned primitiveSize=3; // backend normalized point/line/triangle LIST
    const void *vertices=nullptr; std::size_t vertexCount=0, vertexStride=0;
    const std::uint16_t *indices=nullptr; std::size_t indexCount=0;
    const void *state=nullptr; std::size_t stateSize=0;
    const void *source=nullptr; std::size_t sourceSize=0;
    std::array<TextureInput,2> textures{};
};
inline constexpr std::size_t NoTexture=static_cast<std::size_t>(-1);
inline constexpr std::size_t MaxIndexCount=262144; // backend RAW_INDICES, including expanded strips/fans
struct Batch {
    unsigned primitiveSize=0; std::size_t vertexCount=0, vertexStride=0;
    std::vector<std::uint8_t> vertices,state,source;
    std::vector<std::uint16_t> indices;
    std::array<std::size_t,2> textures{NoTexture,NoTexture};
};
struct TextureVersion {
    ComPtr<ID3D11Texture2D> identity, snapshot;
    ComPtr<ID3D11ShaderResourceView> view;
    std::uint64_t revision=0, bytes=0;
};
struct Limits {
    std::uint64_t cpuBytes=64u*1024u*1024u, textureBytes=256u*1024u*1024u;
    std::size_t batches=4096, textureVersions=2048;
};
class FramePacket {
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> context_;
    std::vector<Batch> batches_;
    std::vector<TextureVersion> versions_;
    Limits limits_{};
    std::uint64_t frame_=0,cpuBytes_=0,textureBytes_=0;
    bool recording_=false,sealed_=false,invalid_=false;
    HRESULT validateTexture(TextureInput,D3D11_TEXTURE2D_DESC&,std::uint64_t&) const;
    HRESULT clone(TextureInput,const D3D11_TEXTURE2D_DESC&,std::uint64_t,TextureVersion&);
    HRESULT appendImpl(const BatchInput&);
public:
    // Immediate render-thread owner only. No XR, game memory or scene calls.
    HRESULT initialize(ID3D11Device*,ID3D11DeviceContext*);
    // Clears previous packet; limits are requested payload storage, excluding
    // COM/driver/container overhead. Hard count/dimension caps still apply.
    HRESULT begin(std::uint64_t frame,Limits limits={});
    // Transactional logical append. Failure preserves prior committed records.
    // Any failed append invalidates the whole current frame: seal then refuses
    // it, so resource pressure cannot accidentally publish a partial scene.
    // State/source are POD bytes, without borrowed pointers or COM interfaces.
    HRESULT append(const BatchInput&);
    // Freeze an already-owned texture generation without manufacturing a draw.
    // Same transaction/limits as append. The caller retains the external key.
    HRESULT retainTexture(TextureInput,std::size_t& slot);
    HRESULT seal();
    void reset();
    void shutdown(){reset();context_.reset();device_.reset();}
    bool sealed() const {return sealed_;}
    std::uint64_t frame() const {return frame_;}
    std::uint64_t cpuBytes() const {return cpuBytes_;}
    std::uint64_t textureBytes() const {return textureBytes_;}
    std::size_t batchCount() const {return batches_.size();}
    std::size_t textureCount() const {return versions_.size();}
    const Batch *batch(std::size_t n) const {return sealed_&&n<batches_.size()?&batches_[n]:nullptr;}
    const TextureVersion *texture(std::size_t n) const {return sealed_&&n<versions_.size()?&versions_[n]:nullptr;}
};
}
