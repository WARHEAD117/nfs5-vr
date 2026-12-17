// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Pure natural43CC27/43C830 witness. No new hooks, queue IDs, engine calls,
// allocations, object allowlists, or inferred matrices.
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
namespace nfs5_part {
using Read=bool(*)(void*,std::uint32_t,void*,std::size_t);
enum class Failure:std::uint32_t{None,Request,ReadFailed,Parent,Chunk,Runtime,Arguments,Camera,Stack,Changed};
struct Request {
 std::uint32_t returnAddress=0,frameEBP=0,runtimeESI=0,countEDI=0,programECX=0,
               topologyEAX=0,tableEDX=0,vtableEBX=0;
 std::uint32_t argsTable=0,argsTopology=0,argsCount=0;
 std::uint32_t ownerEagl=0,ownerMatrixA=0,ownerABits[16]{};
};
struct Witness {
 std::uint32_t version=1,complete=0,coherent=0;Failure failure=Failure::None;
 Request request{};
 std::uint32_t model=0,partIndex=0,partCount=0,partsArray=0,part=0,partOffset=0,
               renderPass=0,optionalTransform=0,chunk=0,payload=0,runtimeIndex=0,
               runtimeTable=0,runtime=0,binding=0,container=0,program=0,table=0,topology=0,count=0;
 std::uint32_t frameWords[11]{},modelWords[5]{},partWords[21]{},chunkWords[4]{},payloadWords[2]{},runtimeWords[6]{};
 std::uint32_t sceneManager=0,scene=0,context=0,eagl=0;
 std::uint32_t stackA[7]{},stackB[7]{},a[16]{},b[16]{};
};
inline bool at(Read read,void*u,std::uint32_t p,std::uint32_t off,void*out,std::size_t n)noexcept{
 const auto a=std::uint64_t(p)+off;return read&&p>=0x10000&&a<=UINT32_MAX&&n&&n<=UINT32_MAX-a&&read(u,std::uint32_t(a),out,n);
}
inline bool affine(const std::uint32_t*p)noexcept{
 for(unsigned i=0;i<16;++i)if(!std::isfinite(std::bit_cast<float>(p[i])))return false;
 return std::bit_cast<float>(p[3])==0&&std::bit_cast<float>(p[7])==0&&std::bit_cast<float>(p[11])==0&&std::bit_cast<float>(p[15])==1;
}
inline bool stack(const std::uint32_t*h)noexcept{
 return h[0]>=0x10000&&h[3]&&h[3]<=256&&h[2]<h[3]&&std::uint64_t(h[0])+std::uint64_t(h[2])*64==h[1]&&h[1]<=UINT32_MAX-64;
}
inline bool readOnce(Read read,void*u,const Request&r,Witness&out)noexcept{
 Witness s{};s.request=r;const auto fail=[&](Failure f){s.failure=f;out=s;return false;};
 if(r.returnAddress!=0x43cc27||r.frameEBP<0x1002c||r.runtimeESI<0x10000||r.programECX<0x10000||
 !r.argsCount||r.argsCount>252||r.argsTopology<1||r.argsTopology>4||r.vtableEBX!=0x5b3c94||
 r.countEDI!=r.argsCount||r.topologyEAX!=r.argsTopology||r.tableEDX!=r.argsTable||
 r.ownerEagl<0x10000||r.ownerMatrixA<0x10000||!affine(r.ownerABits))return fail(Failure::Request);
 if(!at(read,u,r.frameEBP-0x2c,0,s.frameWords,sizeof(s.frameWords)))return fail(Failure::ReadFailed);
 s.model=s.frameWords[10];s.part=s.frameWords[9];s.partOffset=s.frameWords[8];s.renderPass=s.frameWords[6];s.container=s.frameWords[4];s.optionalTransform=s.frameWords[3];s.partIndex=s.frameWords[2];
 if(s.renderPass>1||!at(read,u,s.model,0,s.modelWords,sizeof(s.modelWords)))return fail(Failure::Parent);
 s.partsArray=s.modelWords[3];s.partCount=s.modelWords[4];
 if(!s.partCount||s.partCount>4096||s.partIndex>=s.partCount||std::uint64_t(s.partIndex)*0x54!=s.partOffset||
 std::uint64_t(s.partsArray)+s.partOffset!=s.part||!at(read,u,s.part,0,s.partWords,sizeof(s.partWords)))return fail(Failure::Parent);
 std::uint32_t container=0;
 if(!at(read,u,s.modelWords[1],0xac,&container,4)||container!=s.container||s.partWords[18]!=s.frameWords[5])return fail(Failure::Parent);
 s.chunk=s.partWords[12];
 if(!at(read,u,s.chunk,0,s.chunkWords,sizeof(s.chunkWords)))return fail(Failure::Chunk);
 const auto payload=std::uint64_t(s.chunkWords[3])+((s.chunkWords[1]&2)?s.chunk:0);
 if(payload<0x10000||payload>UINT32_MAX||!at(read,u,std::uint32_t(payload),0,s.payloadWords,sizeof(s.payloadWords)))return fail(Failure::Chunk);
 s.payload=std::uint32_t(payload);s.runtimeIndex=s.payloadWords[1]&0xffff;s.topology=std::uint32_t(std::int32_t(std::int16_t(s.payloadWords[0]&0xffff)));s.count=s.chunkWords[2];
 if(((s.payloadWords[0]>>16)&1)!=s.renderPass||s.topology!=r.argsTopology||s.count!=r.argsCount)return fail(Failure::Arguments);
 if(!at(read,u,s.container,0,&s.runtimeTable,4)||!at(read,u,s.runtimeTable,s.runtimeIndex*4,&s.runtime,4)||s.runtime!=r.runtimeESI||
 !at(read,u,s.runtime,0,s.runtimeWords,sizeof(s.runtimeWords)))return fail(Failure::Runtime);
 s.binding=s.runtimeWords[5];
 if(!at(read,u,s.binding,0x14,&s.program,4)||!at(read,u,s.binding,0x2c,&s.table,4)||s.program!=r.programECX||s.table!=r.argsTable)return fail(Failure::Arguments);
 std::uint32_t programVtable=0;if(!at(read,u,s.program,0,&programVtable,4)||programVtable!=0x5b3c94)return fail(Failure::Arguments);
 // 43C830 writes B through this manager→scene→EAGL chain. Root's Main A
 // provides the camera domain; no Query B or prior object's B is substituted.
 if(!at(read,u,0x628130,0,&s.sceneManager,4)||!at(read,u,s.sceneManager,0x10,&s.scene,4)||
 !at(read,u,s.scene,0xc,&s.eagl,4)||s.eagl!=r.ownerEagl||!at(read,u,0x69e0d4,0,&s.context,4))return fail(Failure::Camera);
 std::uint32_t contextEagl=0;if(!at(read,u,s.context,0,&contextEagl,4)||contextEagl!=s.eagl)return fail(Failure::Camera);
 if(!at(read,u,s.eagl,0,s.stackA,sizeof(s.stackA))||!at(read,u,s.eagl,0x5c,s.stackB,sizeof(s.stackB))||
 !stack(s.stackA)||!stack(s.stackB)||s.stackA[1]!=r.ownerMatrixA||(s.optionalTransform&&s.stackB[2]==0)||
 !at(read,u,s.stackA[1],0,s.a,64)||!at(read,u,s.stackB[1],0,s.b,64)||!affine(s.a)||!affine(s.b)||
 std::memcmp(s.a,r.ownerABits,64))return fail(Failure::Stack);
 s.complete=1;s.failure=Failure::None;out=s;return true;
}
inline bool observe(Read read,void*u,const Request&r,Witness&out)noexcept{
 Witness a{},b{};out={};
 if(!readOnce(read,u,r,a)){out=a;return false;}
 if(!readOnce(read,u,r,b)){out=a;out.complete=0;out.failure=Failure::ReadFailed;return false;}
 if(std::memcmp(&a,&b,sizeof(a))){out=a;out.failure=Failure::Changed;return false;}
 a.coherent=1;out=a;return true;
}
inline bool sameScope(const Witness&a,const Witness&b)noexcept{
 if(!a.complete||!a.coherent||!b.complete||!b.coherent||std::memcmp(&a.request,&b.request,sizeof(a.request)))return false;
 // All copied parent/entry/resource identities are immutable until the original
 // program returns. The A/B cache auxiliary and dirty words may be consumed;
 // actual stack location/depth/stamp and matrix bytes may not change.
 return !std::memcmp(&a.model,&b.model,19*4)&&!std::memcmp(a.frameWords,b.frameWords,sizeof(a.frameWords))&&
 !std::memcmp(a.modelWords,b.modelWords,sizeof(a.modelWords))&&!std::memcmp(a.partWords,b.partWords,sizeof(a.partWords))&&
 !std::memcmp(a.chunkWords,b.chunkWords,sizeof(a.chunkWords))&&!std::memcmp(a.payloadWords,b.payloadWords,sizeof(a.payloadWords))&&
 !std::memcmp(a.runtimeWords,b.runtimeWords,sizeof(a.runtimeWords))&&a.sceneManager==b.sceneManager&&a.scene==b.scene&&a.context==b.context&&a.eagl==b.eagl&&
 !std::memcmp(a.stackA,b.stackA,5*4)&&!std::memcmp(a.stackB,b.stackB,5*4)&&!std::memcmp(a.a,b.a,64)&&!std::memcmp(a.b,b.b,64);
}
inline bool refresh(Read read,void*u,const Witness&before,Witness&after)noexcept{
 return before.complete&&before.coherent&&observe(read,u,before.request,after)&&sameScope(before,after);
}
} // namespace nfs5_part
