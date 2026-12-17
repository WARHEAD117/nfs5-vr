#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
#include "native_pipeline.hpp"
#include "frame_packet.hpp"
#include <filesystem>
#include <vector>

namespace nfs5material {
using vr_dx11::ComPtr;
using vr_dx11::native::SceneConstants;
struct TextureKey {std::uint64_t identity=0,revision=0;};
// Resolved material is per actual desktop Flush, NOT per current TLS program.
// Source spans/program/node ordinals are independent collector-side join data.
struct PipelineState {
    std::uint32_t version=1,bytes=sizeof(PipelineState);
    std::uint64_t frame=0,flushSerial=0;
    SceneConstants constants{};
    std::array<TextureKey,2> textures{};
    std::array<D3D11_SHADER_RESOURCE_VIEW_DESC,2> views{};
    std::array<D3D11_SAMPLER_DESC,2> samplers{};
    D3D11_BLEND_DESC blend{};
    D3D11_DEPTH_STENCIL_DESC depth{};
    D3D11_RASTERIZER_DESC raster{};
    float blendFactor[4]{};
    UINT sampleMask=0,stencilRef=0,textureMask=0,reserved=0;
    D3D11_VIEWPORT viewport{};
    D3D11_RECT scissor{};
};
static_assert(std::is_trivially_copyable_v<PipelineState>);
struct Bindings {std::array<ComPtr<ID3D11Texture2D>,2> textures;};
// Immediate owner thread only, after ApplyPipeline and before actual Draw.
// Reads only actual b0/state/bindings. Retains source textures but DOES NOT
// freeze them. Append to FramePacket before any future producer texture write.
// Keys are collector-owned identities/generations, nonzero for active stages;
// increment revision before EVERY upload/copy write, no pointer-only reuse.
// Requires exactly one viewport/scissor and nonnull explicit backend states.
HRESULT capturePipeline(ID3D11DeviceContext*,std::uint64_t frame,std::uint64_t flushSerial,
                        const std::array<TextureKey,2>&,PipelineState&,Bindings&);
// CPU constants overload avoids the synchronous160B b0 readback. Supply the
// exact CPU bytes just uploaded by ApplyPipeline; caller attests that timing.
HRESULT capturePipelineWithConstants(ID3D11DeviceContext*,const SceneConstants&,
                        std::uint64_t frame,std::uint64_t flushSerial,
                        const std::array<TextureKey,2>&,PipelineState&,Bindings&);

struct Mip {UINT width=0,height=0,pitch=0;std::vector<std::uint8_t> data;};
struct TextureAsset {TextureKey key{};DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;std::vector<Mip> mips;};
// Reads only SEALED FramePacket cloned resources. All mips, tightly packed
// rows; BC1/BC2 remain block-compressed. No palette/header reinterpretation.
HRESULT readbackTexture(ID3D11DeviceContext*,const vr_dx11::packet::FramePacket&,
                        std::size_t textureIndex,std::uint64_t identity,TextureAsset&);
HRESULT uploadTexture(ID3D11Device*,const TextureAsset&,ID3D11Texture2D**);
HRESULT writeTexture(const std::filesystem::path&,const TextureAsset&);
HRESULT readTexture(const std::filesystem::path&,TextureAsset&);

enum Attribute : unsigned {Position=1,Diffuse=2,Specular=4,Uv0=8,Uv1=16};
unsigned requiredAttributes(const PipelineState&);
// Proof concerns ORIGINAL stream/ordinal decoding plus known PushVertex
// treatment. Zero-filled unknowns are not proof. Table fog may require spec.a
// even when specular RGB is disabled. Capture pre/postprocessing separately.
struct AttributeProof {unsigned known=0;bool desktopVertexTreatmentResolved=false;};
class MaterialSnapshot {
    vr_dx11::native::Material material_{};
    std::array<ComPtr<ID3D11ShaderResourceView>,2> views_;
    std::array<ComPtr<ID3D11SamplerState>,2> samplers_;
    ComPtr<ID3D11BlendState> blend_;
    ComPtr<ID3D11DepthStencilState> depth_;
    ComPtr<ID3D11RasterizerState> raster_;
public:
    // Transactional, explicit state only. Packet batch.state must contain one
    // exact PipelineState. Geometry may be each joined span/native mesh; many
    // such batches can share the same flushSerial/material/texture versions.
    // NativePipeline handles native transformed depth; collector must separately
    // resolve any legacy projected-depth bias (this is not in D3D RS state).
    HRESULT build(ID3D11Device*,const vr_dx11::packet::FramePacket&,std::size_t batchIndex,AttributeProof);
    const vr_dx11::native::Material& material()const{return material_;}
    // Cached immutable material may be bound to a new packet holding that same
    // exact texture generation. This changes only per-draw binding metadata.
    vr_dx11::native::Material materialForFrame(std::uint64_t frame)const{auto m=material_;for(auto&t:m.textures)if(t.view)t.packetFrame=frame;return m;}
};
} // namespace nfs5material
