#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
#include "material_gpu/backend_observation.hpp"
#include <d3d11.h>
#include <cstdint>
#include <memory>
namespace nfs5_live {
// Trusted in-driver, immediate-thread API. Input is the three COMPLETED,
// post-PushVertex TL40 corners, never native/world geometry or a desktop image.
// Caller brackets only independently authenticated UI programs, and renders
// in its private D3D context state. Output is premultiplied-alpha transparent UI.
class HudCapture {
 struct Impl;std::unique_ptr<Impl> impl_;
public:
 HudCapture();~HudCapture();
 bool setDomain(std::uint32_t domain,std::uint64_t scopeSerial);
 bool active()const;
 HRESULT captureTriangle(const void* tl40x3,const nfw_backend::Snapshot&,
                         ID3D11Device*,ID3D11DeviceContext*,ID3D11Texture2D*const textures[2]);
 HRESULT render(ID3D11Device*,ID3D11DeviceContext*,ID3D11RenderTargetView*,UINT width,UINT height,bool&drawn);
 // A Flip consumes or discards the packet. GPU shader/buffer objects survive.
 void discard();void reset();
};
}
