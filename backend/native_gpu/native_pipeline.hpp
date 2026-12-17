#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
#include "../stereo/stereo_targets.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace vr_dx11::native {
// Normalized adapter output. This is NOT the game's raw-memory layout and has
// no TL screen coordinates or reciprocal-w. Raw XYZ and separate attribute
// streams must be decoded before constructing this POD.
struct NativeVertex {
    float position[3];
    std::uint32_t diffuseARGB, specularARGB;
    float uv0[2], uv1[2];
};
static_assert(sizeof(NativeVertex)==36 && offsetof(NativeVertex,diffuseARGB)==12 &&
              offsetof(NativeVertex,specularARGB)==16 && offsetof(NativeVertex,uv0)==20 &&
              offsetof(NativeVertex,uv1)==28);
// Row-major storage, column-vector multiplication. No handedness is inferred:
// clip = clipFromEye * eyeFromWorld * worldFromLocal * float4(position,1).
// clipFromEye must produce D3D homogeneous clipping: -w<=x,y<=w, 0<=z<=w.
struct Matrix4 { float m[16]; static Matrix4 identity(); };
Matrix4 multiply(const Matrix4&,const Matrix4&);
// Explicit +Z-forward convenience for offline legacy-camera previews only.
// left/right/down/up are positive tangent magnitudes; invalid input returns
// E_INVALIDARG and leaves output unchanged. XR callers supply their own matrix.
HRESULT projectionPositiveZ(float left,float right,float down,float up,
                            float nearZ,float farZ,Matrix4& output);
struct Transforms {
    Matrix4 worldFromLocal=Matrix4::identity();
    Matrix4 eyeFromWorld=Matrix4::identity();
    Matrix4 clipFromEye=Matrix4::identity();
    // Independent source +Z near/far, scalar post-projection engine bias, envelope mode0=source/1=eye.
    float sourceClipStage[4]{0.5f,10000.0f,0,0};
    // Legacy projected-depth formula is independent from eye hardware depth:
    // DC + E0/eyeZ + engineBias + backendVertexBias.
    float legacyDepth[4]{1,0,0,0};
    float vertexTreatment[4]{0,0,0,0}; // x=proved original whiteDiffuse policy
};
// Byte-identical b0 layout of the frozen SCENE pixel stage. Texture-mask flags
// are set by draw from actual views. Other D3D7 operation/argument IDs retain
// the existing backend meaning. The native PS wrapper supplies the separately proved legacy projected-depth
// formula, not the new eye hardware depth, to frozen MainPS.
struct SceneConstants {
    float target[4]{};
    std::int32_t colorOp[2][4]{{4,2,0,0},{1,0,0,0}};
    std::int32_t alphaOp[2][4]{{4,2,0,0},{1,0,0,0}};
    float factor[4]{1,1,1,1}, fogColor[4]{}, fogParams[4]{};
    std::int32_t flags[4]{0,0,8,0};
    float alphaRef[4]{};
};
static_assert(sizeof(SceneConstants)==160);
struct TextureBinding {
    ID3D11ShaderResourceView* view=nullptr;
    std::uint64_t packetFrame=0, revision=0;
};
struct Material {
    SceneConstants constants{};
    std::array<TextureBinding,2> textures{};
    // Optional borrowed same-device overrides. Null selects anisotropic16
    // clamp samplers, solid/no-cull/depth-clip/MSAA rasterization, opaque blend,
    // and LESS_EQUAL depth writes. The caller retains all borrowed objects.
    std::array<ID3D11SamplerState*,2> samplers{};
    ID3D11RasterizerState* rasterizer=nullptr;
    ID3D11DepthStencilState* depth=nullptr;
    ID3D11BlendState* blend=nullptr;
    UINT stencilRef=0, sampleMask=0xffffffffu;
    float blendFactor[4]{1,1,1,1};
};
enum class IndexFormat { None,U16,U32 };
struct DrawInput {
    std::uint64_t frame=0;
    const NativeVertex* vertices=nullptr; std::size_t vertexCount=0;
    const void* indices=nullptr; std::size_t indexCount=0;
    IndexFormat indexFormat=IndexFormat::None;
    unsigned primitiveSize=3; // normalized POINT/LINE/TRIANGLE LIST only
};
class NativePipeline {
    struct Impl; std::unique_ptr<Impl> impl_;
public:
    static constexpr std::size_t MaxVertices=65536,MaxIndices=262144;
    NativePipeline(); ~NativePipeline();
    NativePipeline(const NativePipeline&)=delete;
    NativePipeline& operator=(const NativePipeline&)=delete;
    // Transactional initialization. Hardware feature level >=10.0 and the
    // device's immediate context are required. No loader/runtime/window/Present.
    HRESULT initialize(ID3D11Device*,ID3D11DeviceContext*);
    bool initialized() const;
    // Synchronous upload/command recording on the immediate owner thread.
    // Does not bind/clear RTs, DSVs, viewport, or scissors; call in a render-graph
    // eye callback after target setup. Changes IA, VS/PS, b0/b1, SRVs/samplers,
    // rasterizer, depth and blend state; clears GS/HS/DS, stream-output targets
    // and predication. Caller must restore/rebind all those afterwards.
    // The render-graph target contract is RTV/DSV-only: caller unbinds any UAV
    // that aliases an input snapshot before entering this callback.
    // Native geometry is never center-camera-frustum/XY-degeneracy rejected.
    // Bind immutable SEALED FramePacket snapshot views, NOT its identity/live
    // texture. Frame/revision checks catch mismatched descriptors but cannot
    // detect a caller writing to the same SRV resource without revisioning it.
    // Failure means this eye/frame must not be submitted by the caller.
    HRESULT draw(const DrawInput&,const Transforms&,const Material& = {});
    // Releases owned objects only; caller must finish GPU use and rebind its
    // pipeline before destroying the device/context. Never ClearState/Present.
    void shutdown();
};
} // namespace vr_dx11::native
