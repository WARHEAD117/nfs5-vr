// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "backend_observation.hpp"
#include "../driver/src/d3d7_state.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <vector>
namespace nfs5_material {
using nfw_backend::Snapshot;using nfw_backend::Texture;
inline bool validTexture(const Texture&t)noexcept{
 return t.version==1&&t.bytes==sizeof(t)&&t.status==nfw_backend::Ok&&t.handle>=16&&t.identity&&t.revision&&t.stage>=0&&t.stage<2&&t.width>0&&t.height>0&&t.levels>0&&t.levels<=14&&t.hasResource==1&&t.hasView==1;
}
inline bool validBackend(const Snapshot&s)noexcept{
 if(s.version!=1||s.bytes!=sizeof(s)||s.status!=nfw_backend::Ok||!s.thread||s.thread!=s.ownerThread||s.groupCount!=s.totalGroups||s.groupCount>nfw_backend::MaxGroups||s.width<=0||s.height<=0||s.renderWidth<=0||s.renderHeight<=0||!std::isfinite(s.depthBias)||!std::isfinite(s.scaleX)||!std::isfinite(s.scaleY)||(s.samples!=1&&s.samples!=2&&s.samples!=4&&s.samples!=8))return false;
 for(unsigned i=0;i<s.groupCount;++i)if(s.groups[i].id>0xffff||(i&&s.groups[i-1].id>=s.groups[i].id))return false;
 for(unsigned i=0;i<2;++i){const auto&t=s.bound[i];if(t.handle){if(!validTexture(t)||t.stage!=static_cast<int>(i))return false;}else if(t.status||t.identity||t.revision||t.hasResource||t.hasView)return false;}
 return true;
}
struct Applied {bool known=false,accepted=false;};
struct TextureRegistry {
 std::vector<Texture> entries;
 const Texture*find(unsigned handle)const noexcept{const Texture*result=nullptr;for(const auto&t:entries)if(t.handle==handle){if(result)return nullptr;result=&t;}return result;}
};
struct BackendState {
 Snapshot cpu{};
 bool known=false;
 bool initialize(const Snapshot&s)noexcept{if(!validBackend(s))return false;cpu=s;known=true;return true;}
 const nfw_backend::Group*group(unsigned id)const noexcept{for(unsigned i=0;i<cpu.groupCount;++i)if(cpu.groups[i].id==(id&0xffff))return &cpu.groups[i];return nullptr;}
 unsigned get(unsigned id)const noexcept{const auto*g=group(id);return g?g->values[(id>>16)&7]:0;}
 bool store(unsigned id,unsigned value)noexcept{
  const auto key=id&0xffff;unsigned i=0;while(i<cpu.groupCount&&cpu.groups[i].id<key)++i;
  if(i==cpu.groupCount||cpu.groups[i].id!=key){if(cpu.groupCount==nfw_backend::MaxGroups)return false;for(unsigned j=cpu.groupCount;j>i;--j)cpu.groups[j]=cpu.groups[j-1];cpu.groups[i]={};cpu.groups[i].id=key;++cpu.groupCount;cpu.totalGroups=cpu.groupCount;}
  cpu.groups[i].values[(id>>16)&7]=value;return true;
 }
 Applied texture(unsigned handle,const TextureRegistry&registry)noexcept{
  if(!known)return {};if(handle<16){if(handle==0)cpu.bound[0]=cpu.bound[1]={};else if(handle==1||handle==2)cpu.bound[handle-1]={};if(!store(1,handle)){known=false;return {};}return {true,true};}
  const auto*t=registry.find(handle);if(!t)return {};if(t->status==nfw_backend::InvalidHandle)return {true,false};if(!validTexture(*t))return {};cpu.bound[t->stage]=*t;if(!store(1,handle)){known=false;return {};}return {true,true};
 }
 Applied apply(unsigned id,unsigned v)noexcept{
  if(!known)return {};const unsigned state=id&0xffff,stage=std::min((id>>16)&7,1u);auto&r=cpu.render;auto&s=cpu.stages[stage];using namespace dx11z;
  switch(state){
  case 2:if(v>2)return {true,false};r[rs::CULLMODE]=v==0?1:v==2?2:3;break;
  case 4:if(v==0){r[rs::ZENABLE]=r[rs::ZWRITEENABLE]=0;r[rs::ZFUNC]=8;}else if(v==1||v==2){r[rs::ZENABLE]=r[rs::ZWRITEENABLE]=1;r[rs::ZFUNC]=get(0x28)+1;}else return {true,false};break;
  case 5:r[rs::DITHERENABLE]=v!=0;break;
  case 6:if(v>2)return {true,false};r[rs::SHADEMODE]=v==0?1:2;r[rs::SPECULARENABLE]=v==2;cpu.whiteDiffuse=v==0;break;
  case 7:if(v>2)return {true,false};s[tss::MAGFILTER]=v==0?1:v==1?2:5;s[tss::MINFILTER]=v==0?1:v==1?2:3;break;
  case 8:s[tss::MIPMAPLODBIAS]=v;break;
  case 0xa:if(v!=0&&v!=2)return {true,false};r[rs::ALPHABLENDENABLE]=v==2;break;
  case 0xb:if(v!=0&&v!=1&&v!=3)return {true,false};s[tss::MIPFILTER]=v==0?1:v==1?2:3;break;
  case 0xc:case 0x10:case 0x11:case 0x31:case 0x32:case 0x33:return {true,false};
  case 0xd:case 0x41:case 0x42:{if(v>2)return {true,false};unsigned address=v==0?3:v==1?1:2;if(state!=0x42)s[tss::ADDRESSU]=address;if(state!=0x41)s[tss::ADDRESSV]=address;break;}
  case 0x18:case 0x66:cpu.depthBias=static_cast<float>(static_cast<std::int32_t>(v))*(1.0f/32768.0f);break;
  case 0x24:if(!v){r[rs::ALPHATESTENABLE]=0;r[rs::ALPHAFUNC]=8;}else{r[rs::ALPHATESTENABLE]=1;r[rs::ALPHAFUNC]=group(0x40)?get(0x40)+1:5;r[rs::ALPHAREF]=v;}break;
  case 0x28:if(v>7)return {true,true};r[rs::ZFUNC]=v+1;break;
  case 0x38:case 0x68:
   if(v==0){r[rs::SRCBLEND]=5;r[rs::DESTBLEND]=6;}else if(v==1){r[rs::SRCBLEND]=5;r[rs::DESTBLEND]=2;}else if(v==2){r[rs::SRCBLEND]=1;r[rs::DESTBLEND]=6;}else if(v==3){r[rs::SRCBLEND]=9;r[rs::DESTBLEND]=1;}else return {true,false};break;
  case 0x39:case 0x6a:r[rs::ZWRITEENABLE]=v!=0;break;
  case 0x40:if(v>7)return {true,true};r[rs::ALPHAFUNC]=v+1;break;
  case 0x194:case 0x195:{constexpr unsigned blends[10]{2,1,5,6,7,8,3,9,4,10};if(v<10)r[state==0x194?rs::SRCBLEND:rs::DESTBLEND]=blends[v];break;}
  // Other states can mutate unrelated data or dereference pointers; they need
  // an explicit pure implementation before this interpreter can certify them.
  default:return {};
  }
  if(!store(id,v)){known=false;return {};}return {true,true};
 }
};
} // namespace nfs5_material
