#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
// Read-only CPU state observation. This is deliberately not GPU pipeline capture:
// pending batches may still use a different, previously bound GPU pipeline.
#include <cstdint>
#include <type_traits>
namespace nfw_backend {
using U32=std::uint32_t; using U64=std::uint64_t;
constexpr U32 Version=1, MaxGroups=128;
enum : U32 { Ok=1, WrongThread=2, Overflow=4, NoDevice=8, InvalidHandle=16, GenerationMismatch=32, NotCapturing=64 };
#pragma pack(push,4)
struct Texture {
 U32 version=Version,bytes=sizeof(Texture),status=0,handle=0;
 U64 identity=0,revision=0;
 std::int32_t width=0,height=0,format=0,levels=0,stage=0;
 U32 hasResource=0,hasView=0;
 U32 resourceDesc[11]{},viewDesc[6]{};
};
struct Group { U32 id=0; U32 values[8]{}; };
struct Snapshot {
 U32 version=Version,bytes=sizeof(Snapshot),status=0,thread=0,ownerThread=0,flip=0;
 U32 groupCount=0,totalGroups=0;
 Group groups[MaxGroups]{};
 U32 render[256]{},stages[2][32]{};
 Texture bound[2]{};
 std::int32_t width=0,height=0,renderWidth=0,renderHeight=0,selectedWindow=0;
 U32 samples=0,batchVertices=0,batchIndices=0,primitive=0;
 float depthBias=0,scaleX=0,scaleY=0;
 U32 whiteDiffuse=0,twoUV=0,fogTableActive=0,anisotropy=0;
 std::int32_t clip[4]{};
 std::int32_t scaledClip[4]{};
 std::uint8_t fog[256]{};
};
#pragma pack(pop)
static_assert(sizeof(Texture)==128);
static_assert(std::is_trivially_copyable_v<Snapshot>);
using Observe=U32(__stdcall*)(Snapshot*,U32);
using QueryTexture=U32(__stdcall*)(U32,Texture*,U32);
using RetainTexture=U32(__stdcall*)(U32,U64,U64,Texture*,U32);
} // namespace nfw_backend
