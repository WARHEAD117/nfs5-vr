#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
#include "material_snapshot.hpp"
#include <cstring>
namespace nfs5material {
// Collector v1 is frozen to the actual-capture DLL. Consumer admission is
// stricter: unknown/nonintegral fog modes cannot silently omit specular alpha.
inline bool knownFogMode(const PipelineState&s){const float m=s.constants.fogParams[3];return m==0||m==1||m==2||m==3;}
inline HRESULT buildStrictMaterial(MaterialSnapshot&out,ID3D11Device*d,const vr_dx11::packet::FramePacket&p,std::size_t index,AttributeProof proof){
    const auto*b=p.batch(index);if(!b||b->state.size()!=sizeof(PipelineState))return E_INVALIDARG;
    PipelineState s;std::memcpy(&s,b->state.data(),sizeof(s));if(!knownFogMode(s))return DXGI_ERROR_UNSUPPORTED;
    return out.build(d,p,index,proof);
}
} // namespace nfs5material
