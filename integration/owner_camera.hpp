#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
// Camera ownership only. Queue/catalog diagnostics do not belong on each gate.
#include <cstdint>
#include <cstddef>
#include <cstring>
namespace nfs5_owner_camera {
using U32=std::uint32_t;using Read=bool(*)(void*,U32,void*,std::size_t)noexcept;
struct Key {U32 frame=0,sceneOwner=0,view=0,context=0,eagl=0,matrixA=0,mode=0,mirror=0;U32 a[16]{},projection[16]{},viewport[4]{};};
inline bool at(Read read,void*u,U32 p,U32 off,void*out,std::size_t bytes)noexcept{const auto address=std::uint64_t(p)+off;return read&&p>=0x10000&&address<=UINT32_MAX&&bytes<=UINT32_MAX-address&&read(u,U32(address),out,bytes);}
inline U32 wordAt(const unsigned char*p,unsigned off)noexcept{U32 v;std::memcpy(&v,p+off,4);return v;}
inline bool stable(Read read,void*u,const Key&k)noexcept{
 if(!k.frame||!k.sceneOwner||!k.view||!k.context||!k.eagl||!k.matrixA||k.mode!=2||(k.mirror&16))return false;
 U32 before=0,after=0,owner=0,ownerAfter=0,view=0,viewAfter=0,context=0,activeEagl=0,a[16]{};unsigned char viewBlock[0x130]{},eaglBlock[0x224]{},mirror=0;
 if(!at(read,u,0x606ac4,0,&before,4)||before!=k.frame||!at(read,u,0x628130,0,&owner,4)||owner!=k.sceneOwner||
 !at(read,u,owner,0x10,&view,4)||view!=k.view||!at(read,u,view,0,viewBlock,sizeof(viewBlock))||wordAt(viewBlock,0xc)!=k.eagl||wordAt(viewBlock,0x12c)!=k.mode||
 !at(read,u,k.eagl,0,eaglBlock,sizeof(eaglBlock))||wordAt(eaglBlock,4)!=k.matrixA||
 std::memcmp(eaglBlock+0x148,k.projection,64)||std::memcmp(eaglBlock+0x1d8,k.viewport,16)||
 !at(read,u,k.matrixA,0,a,64)||std::memcmp(a,k.a,64)||!at(read,u,0x627f43,0,&mirror,1)||U32(mirror)!=k.mirror||
 !at(read,u,0x69e0d4,0,&context,4)||context!=k.context||!at(read,u,context,0,&activeEagl,4)||activeEagl!=k.eagl||
 !at(read,u,0x628130,0,&ownerAfter,4)||ownerAfter!=owner||!at(read,u,ownerAfter,0x10,&viewAfter,4)||viewAfter!=view||
 !at(read,u,0x606ac4,0,&after,4)||after!=before)return false;
 return true;
}
}
