// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "backend_state.hpp"
#include "material_snapshot.hpp"
#include <cfloat>
namespace nfs5_material {
inline unsigned compare(unsigned x)noexcept{return x>=1&&x<=8?x:8;}
inline unsigned stencil(unsigned x)noexcept{return x>=1&&x<=8?x:1;}
inline unsigned address(unsigned x)noexcept{return x==2?2:x==3?3:x==4?4:1;}
inline unsigned blend(unsigned x,bool alpha)noexcept{
 switch(x){case 1:return 1;case 2:return 2;case 3:return alpha?5:3;case 4:return alpha?6:4;case 5:return 5;case 6:return 6;case 7:return 7;case 8:return 8;case 9:return alpha?7:9;case 10:return alpha?8:10;case 11:return 11;default:return 2;}
}
inline void color(unsigned c,float*out)noexcept{out[0]=float((c>>16)&255)/255.0f;out[1]=float((c>>8)&255)/255.0f;out[2]=float(c&255)/255.0f;out[3]=float(c>>24)/255.0f;}
// This builds CPU descriptions only. It never creates/binds D3D resources.
// A complete same-scope pending CPU seed is required for inherited state.
// frame comes from the backend's own current flip; flushSerial is explicit
// joined submission metadata, never copied shading data from a visible batch.
inline bool buildPipeline(const Snapshot&cpu,std::uint64_t flushSerial,nfs5material::PipelineState&out)noexcept{
 if(!validBackend(cpu)||!cpu.flip||!flushSerial)return false;using namespace dx11z;const auto&r=cpu.render;
 // Avoid certifying histories whose masked GPU cache keys could alias an
 // unsupported raw enumeration; all proved source callbacks emit this range.
 if(r[rs::SRCBLEND]<1||r[rs::SRCBLEND]>13||r[rs::DESTBLEND]<1||r[rs::DESTBLEND]>13||r[rs::CULLMODE]>3)return false;
 nfs5material::PipelineState p;std::memset(&p,0,sizeof(p));p.version=1;p.bytes=sizeof(p);p.frame=cpu.flip;p.flushSerial=flushSerial;auto&c=p.constants;
 c.target[0]=float(cpu.width);c.target[1]=float(cpu.height);c.target[2]=1.0f/float(std::max(cpu.width,1));c.target[3]=1.0f/float(std::max(cpu.height,1));
 for(unsigned stage=0;stage<2;++stage){const auto&s=cpu.stages[stage];const unsigned co[]{tss::COLOROP,tss::COLORARG1,tss::COLORARG2},ao[]{tss::ALPHAOP,tss::ALPHAARG1,tss::ALPHAARG2};for(unsigned n=0;n<3;++n){c.colorOp[stage][n]=s[co[n]];c.alphaOp[stage][n]=s[ao[n]];}
  auto&sampler=p.samplers[stage];const bool aniso=s[tss::MAGFILTER]==5||s[tss::MINFILTER]==3||(cpu.anisotropy>1&&s[tss::MINFILTER]>=2);
  if(aniso){sampler.Filter=D3D11_FILTER_ANISOTROPIC;sampler.MaxAnisotropy=cpu.anisotropy>1?std::min(cpu.anisotropy,16u):16u;}else{sampler.Filter=static_cast<D3D11_FILTER>((s[tss::MIPFILTER]==3?1:0)|(s[tss::MAGFILTER]>=2?4:0)|(s[tss::MINFILTER]>=2?16:0));sampler.MaxAnisotropy=1;}
  sampler.AddressU=static_cast<D3D11_TEXTURE_ADDRESS_MODE>(address(s[tss::ADDRESSU]));sampler.AddressV=static_cast<D3D11_TEXTURE_ADDRESS_MODE>(address(s[tss::ADDRESSV]));sampler.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;sampler.MipLODBias=std::bit_cast<float>(s[tss::MIPMAPLODBIAS]);if(!std::isfinite(sampler.MipLODBias))return false;sampler.ComparisonFunc=D3D11_COMPARISON_NEVER;sampler.MinLOD=0;sampler.MaxLOD=s[tss::MIPFILTER]<=1?0:FLT_MAX;
  if(cpu.bound[stage].handle){const auto&t=cpu.bound[stage];p.textureMask|=1u<<stage;p.textures[stage]={t.identity,t.revision};std::memcpy(&p.views[stage],t.viewDesc,24);}
 }
 color(r[rs::TEXTUREFACTOR],c.factor);color(r[rs::FOGCOLOR]|0xff000000u,c.fogColor);
 c.fogParams[0]=std::bit_cast<float>(r[rs::FOGSTART]);c.fogParams[1]=std::bit_cast<float>(r[rs::FOGEND]);c.fogParams[2]=std::bit_cast<float>(r[rs::FOGDENSITY]);c.fogParams[3]=float(r[rs::FOGTABLEMODE]);for(float f:c.fogParams)if(!std::isfinite(f))return false;
 c.flags[0]=r[rs::FOGENABLE]!=0;c.flags[1]=r[rs::SPECULARENABLE]!=0;c.flags[2]=r[rs::ALPHATESTENABLE]?static_cast<int>(r[rs::ALPHAFUNC]):8;c.flags[3]=p.textureMask;c.alphaRef[0]=float(r[rs::ALPHAREF]&255)/255.0f;
 // D3D11 GetDesc canonicalizes ignored targets and disabled blend factors.
 // Emit the defined descriptor it returns, rather than construction-only bits.
 for(auto&rt:p.blend.RenderTarget){rt.SrcBlend=rt.SrcBlendAlpha=D3D11_BLEND_ONE;rt.DestBlend=rt.DestBlendAlpha=D3D11_BLEND_ZERO;rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;rt.RenderTargetWriteMask=15;}
 auto&b=p.blend.RenderTarget[0];unsigned src=r[rs::SRCBLEND],dst=r[rs::DESTBLEND];if(src==12){src=5;dst=6;}else if(src==13){src=6;dst=5;}b.BlendEnable=r[rs::ALPHABLENDENABLE]!=0;if(b.BlendEnable){b.SrcBlend=static_cast<D3D11_BLEND>(blend(src,false));b.DestBlend=static_cast<D3D11_BLEND>(blend(dst,false));b.SrcBlendAlpha=static_cast<D3D11_BLEND>(blend(src,true));b.DestBlendAlpha=static_cast<D3D11_BLEND>(blend(dst,true));}
 // IndependentBlendEnable is FALSE: the runtime exposes target0 for all RTs.
 for(unsigned i=1;i<8;++i)p.blend.RenderTarget[i]=b;
 auto&d=p.depth;d.DepthEnable=r[rs::ZENABLE]!=0;d.DepthWriteMask=d.DepthEnable&&r[rs::ZWRITEENABLE]?D3D11_DEPTH_WRITE_MASK_ALL:D3D11_DEPTH_WRITE_MASK_ZERO;d.DepthFunc=static_cast<D3D11_COMPARISON_FUNC>(compare(r[rs::ZFUNC]));d.StencilEnable=r[rs::STENCILENABLE]!=0;d.StencilReadMask=r[rs::STENCILMASK]&255;d.StencilWriteMask=r[rs::STENCILWRITEMASK]&255;d.FrontFace.StencilFunc=static_cast<D3D11_COMPARISON_FUNC>(compare(r[rs::STENCILFUNC]));d.FrontFace.StencilFailOp=static_cast<D3D11_STENCIL_OP>(stencil(r[rs::STENCILFAIL]));d.FrontFace.StencilDepthFailOp=static_cast<D3D11_STENCIL_OP>(stencil(r[rs::STENCILZFAIL]));d.FrontFace.StencilPassOp=static_cast<D3D11_STENCIL_OP>(stencil(r[rs::STENCILPASS]));d.BackFace=d.FrontFace;
 p.raster.FillMode=r[rs::FILLMODE]==2?D3D11_FILL_WIREFRAME:D3D11_FILL_SOLID;p.raster.CullMode=r[rs::CULLMODE]==2?D3D11_CULL_FRONT:r[rs::CULLMODE]==3?D3D11_CULL_BACK:D3D11_CULL_NONE;p.raster.FrontCounterClockwise=FALSE;p.raster.DepthClipEnable=TRUE;p.raster.ScissorEnable=TRUE;
 p.sampleMask=UINT32_MAX;p.stencilRef=r[rs::STENCILREF]&255;p.viewport={0,0,float(cpu.renderWidth),float(cpu.renderHeight),0,1};p.scissor={cpu.scaledClip[0],cpu.scaledClip[1],cpu.scaledClip[2],cpu.scaledClip[3]};
 // Struct assignment need not copy padding. This is also a stable wire blob.
 std::memcpy(&out,&p,sizeof(p));return true;
}
} // namespace nfs5_material
