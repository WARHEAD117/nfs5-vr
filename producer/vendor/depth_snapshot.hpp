#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
// Read-only, versioned POD snapshots. Never calls or writes game/runtime code.
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
namespace depth_capture {
using Read=bool(*)(void*,std::uint32_t,void*,std::size_t);
constexpr std::uint32_t ContextGlobal=0x69e0d4,EngineBiasOffset=0x1180c;
enum class Phase:std::uint32_t {Producer449390=1,Base53F620=2,Extended53F7A0=3};
enum class Edge:std::uint32_t {Before=1,After=2};
enum class Failure:std::uint32_t {None=0,InvalidRequest,ReadFailed,InvalidPointer,InvalidNode,InvalidContext,Nonfinite,EndpointChanged};
struct MethodAlias {std::uint32_t vtable=0,canonicalMethod=0,activeMethod=0;};
struct Request {
 std::uint64_t sourceBlockSerial=0,drawEvidence=0;
 std::uint32_t frame=0,thread=0,node=0;
 Phase phase=Phase::Base53F620;
 // Active first-method address when this exact vtable slot is observer-owned;
 // zero means the unhooked original. The collector must attest ownership.
 std::uint32_t activeMethod=0,expectedProgram=0,expectedContext=0,expectedEagl=0;
};
struct DepthSnapshot {
 std::uint32_t version=1,bytes=sizeof(DepthSnapshot),complete=0,coherent=0;
 Failure failure=Failure::ReadFailed;
 Edge edge=Edge::Before;
 Request request{};
 std::uint32_t contextGlobal=ContextGlobal,context=0,eagl=0,matrixA=0,matrixB=0;
 std::uint32_t nodeVtable=0,nodeMethod=0,program=0,programWords[3]{};
 std::uint32_t contextWords[17]{},contextFlags=0,engineBiasBits=0;
 // Full EAGL prefix is bounded; stale cached PAB is metadata only.
 std::uint32_t eaglWords[0x224/4]{},matrixABits[16]{},matrixBBits[16]{};
 std::uint32_t reserved=0;
};
static_assert(sizeof(Request)==48);
static_assert(sizeof(DepthSnapshot)==872);
inline float asFloat(std::uint32_t x){return std::bit_cast<float>(x);}
inline bool range(std::uint32_t p,std::size_t n){return p>=0x10000&&n&&n<=std::uint64_t(UINT32_MAX)-p+1;}
inline bool pointer(std::uint32_t p){return range(p,4)&&!(p&3);}
inline bool at(Read read,void*user,std::uint32_t p,std::uint32_t offset,void*out,std::size_t bytes){
 return read&&out&&std::uint64_t(p)+offset<=UINT32_MAX&&range(p+offset,bytes)&&read(user,p+offset,out,bytes);
}
inline std::uint32_t original(Phase p){switch(p){case Phase::Producer449390:return 0x449390;case Phase::Base53F620:return 0x53f620;case Phase::Extended53F7A0:return 0x53f7a0;default:return 0;}}
inline std::uint32_t vtable(Phase p){switch(p){case Phase::Producer449390:return 0x5b3900;case Phase::Base53F620:return 0x5bbc60;case Phase::Extended53F7A0:return 0x5bbca8;default:return 0;}}
inline bool validRequest(const Request&r){
 return r.sourceBlockSerial&&r.frame&&r.thread&&pointer(r.node)&&original(r.phase)&&
  (r.phase==Phase::Producer449390||r.drawEvidence)&&
  (!r.activeMethod||pointer(r.activeMethod))&&(!r.expectedProgram||pointer(r.expectedProgram))&&
  (!r.expectedContext||pointer(r.expectedContext))&&(!r.expectedEagl||pointer(r.expectedEagl));
}
inline bool authorized(const Request&r,const MethodAlias*aliases,std::size_t count){
 if(count>3||(!aliases&&count))return false;
 bool found=!r.activeMethod;
 for(std::size_t i=0;i<count;++i){const auto&a=aliases[i];bool known=false;
  for(auto p:{Phase::Producer449390,Phase::Base53F620,Phase::Extended53F7A0})if(a.vtable==vtable(p)&&a.canonicalMethod==original(p))known=true;
  if(!known||!pointer(a.activeMethod))return false;
  for(std::size_t j=0;j<i;++j)if(aliases[j].vtable==a.vtable)return false;
  if(a.vtable==vtable(r.phase)&&a.canonicalMethod==original(r.phase)&&a.activeMethod==r.activeMethod)found=true;
 }
 return found;
}
inline bool metadata(Read read,void*user,const Request&r,Edge edge,DepthSnapshot&out,const MethodAlias*aliases=nullptr,std::size_t aliasCount=0){
 DepthSnapshot s;s.request=r;s.edge=edge;
 const auto fail=[&](Failure reason){s.failure=reason;out=s;return false;};
 if(!validRequest(r)||!authorized(r,aliases,aliasCount)||(edge!=Edge::Before&&edge!=Edge::After))return fail(Failure::InvalidRequest);
 if(!at(read,user,r.node,0,&s.nodeVtable,4)||!at(read,user,r.node,0x20,&s.program,4))return fail(Failure::ReadFailed);
 if(s.nodeVtable!=vtable(r.phase)||!pointer(s.program)||(r.expectedProgram&&r.expectedProgram!=s.program))return fail(Failure::InvalidNode);
 if(!at(read,user,s.nodeVtable,0,&s.nodeMethod,4)||!at(read,user,s.program,0,s.programWords,sizeof(s.programWords)))return fail(Failure::ReadFailed);
 if(s.nodeMethod!=(r.activeMethod?r.activeMethod:original(r.phase))||s.programWords[0]!=0x5b3c94)return fail(Failure::InvalidNode);
 if(!at(read,user,ContextGlobal,0,&s.context,4))return fail(Failure::ReadFailed);
 if(!pointer(s.context)||(r.expectedContext&&r.expectedContext!=s.context))return fail(Failure::InvalidContext);
 if(!at(read,user,s.context,0,s.contextWords,sizeof(s.contextWords))||!at(read,user,s.context,0x117e4,&s.contextFlags,4)||!at(read,user,s.context,EngineBiasOffset,&s.engineBiasBits,4))return fail(Failure::ReadFailed);
 s.eagl=s.contextWords[0];
 if(!pointer(s.eagl)||(r.expectedEagl&&r.expectedEagl!=s.eagl))return fail(Failure::InvalidContext);
 if(!at(read,user,s.eagl,0,s.eaglWords,sizeof(s.eaglWords)))return fail(Failure::ReadFailed);
 s.matrixA=s.eaglWords[1];s.matrixB=s.eaglWords[0x60/4];
 if(!pointer(s.matrixA)||!pointer(s.matrixB))return fail(Failure::InvalidPointer);
 if(!at(read,user,s.matrixA,0,s.matrixABits,64)||!at(read,user,s.matrixB,0,s.matrixBBits,64))return fail(Failure::ReadFailed);
 if(!std::isfinite(asFloat(s.engineBiasBits)))return fail(Failure::Nonfinite);
 for(unsigned i=0x2c/4;i<=0x40/4;++i)if(!std::isfinite(asFloat(s.contextWords[i])))return fail(Failure::Nonfinite);
 for(unsigned o:{0xccu,0xd0u,0xdcu,0xe0u,0xf0u,0xf4u})if(!std::isfinite(asFloat(s.eaglWords[o/4])))return fail(Failure::Nonfinite);
 for(unsigned i=0;i<16;++i)if(!std::isfinite(asFloat(s.matrixABits[i]))||!std::isfinite(asFloat(s.matrixBBits[i]))||!std::isfinite(asFloat(s.eaglWords[0x148/4+i])))return fail(Failure::Nonfinite);
 s.complete=1;s.failure=Failure::None;out=s;return true;
}
inline bool readSnapshot(Read read,void*user,const Request&r,Edge edge,DepthSnapshot&out,const MethodAlias*aliases=nullptr,std::size_t aliasCount=0){
 DepthSnapshot a,b;out=DepthSnapshot{};
 if(!metadata(read,user,r,edge,a,aliases,aliasCount)){out=a;return false;}
 if(!metadata(read,user,r,edge,b,aliases,aliasCount)){out=a;out.complete=0;out.failure=Failure::ReadFailed;return false;}
 if(std::memcmp(&a,&b,sizeof(a))){out=a;out.failure=Failure::EndpointChanged;return false;}
 a.coherent=1;out=a;return true;
}
inline bool readBefore(Read read,void*user,const Request&r,DepthSnapshot&out,const MethodAlias*aliases=nullptr,std::size_t aliasCount=0){return readSnapshot(read,user,r,Edge::Before,out,aliases,aliasCount);}
inline bool readAfter(Read read,void*user,const Request&r,DepthSnapshot&out,const MethodAlias*aliases=nullptr,std::size_t aliasCount=0){return readSnapshot(read,user,r,Edge::After,out,aliases,aliasCount);}
inline bool validate(const DepthSnapshot&s,const MethodAlias*aliases=nullptr,std::size_t count=0){
 const auto&r=s.request;
 if(s.version!=1||s.bytes!=sizeof(s)||s.reserved||s.complete!=1||s.coherent!=1||s.failure!=Failure::None||
    (s.edge!=Edge::Before&&s.edge!=Edge::After)||!validRequest(r)||!authorized(r,aliases,count)||s.contextGlobal!=ContextGlobal||
    !pointer(s.context)||!pointer(s.eagl)||!pointer(s.matrixA)||!pointer(s.matrixB)||!pointer(s.program)||
    s.nodeVtable!=vtable(r.phase)||s.nodeMethod!=(r.activeMethod?r.activeMethod:original(r.phase))||s.programWords[0]!=0x5b3c94||
    (r.expectedProgram&&s.program!=r.expectedProgram)||(r.expectedContext&&s.context!=r.expectedContext)||(r.expectedEagl&&s.eagl!=r.expectedEagl)||
    s.contextWords[0]!=s.eagl||s.eaglWords[1]!=s.matrixA||s.eaglWords[0x60/4]!=s.matrixB||!std::isfinite(asFloat(s.engineBiasBits)))return false;
 for(unsigned o:{0xccu,0xd0u,0xdcu,0xe0u,0xf0u,0xf4u})if(!std::isfinite(asFloat(s.eaglWords[o/4])))return false;
 for(unsigned i=0x2c/4;i<=0x40/4;++i)if(!std::isfinite(asFloat(s.contextWords[i])))return false;
 for(unsigned i=0;i<16;++i)if(!std::isfinite(asFloat(s.matrixABits[i]))||!std::isfinite(asFloat(s.matrixBBits[i]))||!std::isfinite(asFloat(s.eaglWords[0x148/4+i])))return false;
 return true;
}
// Immutable source/context path; scratch counts and producer/clip cache bits
// can legitimately change during a natural draw. Bias/path/matrices cannot.
inline bool samePathAndBias(const DepthSnapshot&a,const DepthSnapshot&b,const MethodAlias*aliases=nullptr,std::size_t aliasCount=0){
 if(a.version!=1||b.version!=1||a.bytes!=sizeof(a)||b.bytes!=sizeof(b)||a.reserved||b.reserved||!a.complete||!a.coherent||!b.complete||!b.coherent||
    a.failure!=Failure::None||b.failure!=Failure::None||a.edge!=Edge::Before||b.edge!=Edge::After||
    !validate(a,aliases,aliasCount)||!validate(b,aliases,aliasCount)||std::memcmp(&a.request,&b.request,sizeof(Request))||a.contextGlobal!=ContextGlobal||b.contextGlobal!=ContextGlobal)return false;
 const std::uint32_t left[]{a.context,a.eagl,a.matrixA,a.matrixB,a.nodeVtable,a.nodeMethod,a.program,a.engineBiasBits,a.contextFlags&0x20000u};
 const std::uint32_t right[]{b.context,b.eagl,b.matrixA,b.matrixB,b.nodeVtable,b.nodeMethod,b.program,b.engineBiasBits,b.contextFlags&0x20000u};
 if(std::memcmp(left,right,sizeof(left))||std::memcmp(a.programWords,b.programWords,sizeof(a.programWords))||a.contextWords[8]!=b.contextWords[8]||!std::isfinite(asFloat(a.engineBiasBits)))return false;
 if(std::memcmp(a.contextWords+0x2c/4,b.contextWords+0x2c/4,6*4))return false;
 for(unsigned o:{0x10u,0xccu,0xd0u,0xdcu,0xe0u,0xf0u,0xf4u,0x220u})if(a.eaglWords[o/4]!=b.eaglWords[o/4])return false;
 return !std::memcmp(a.matrixABits,b.matrixABits,64)&&!std::memcmp(a.matrixBBits,b.matrixBBits,64)&&
  !std::memcmp(a.eaglWords+0x148/4,b.eaglWords+0x148/4,64)&&!std::memcmp(a.eaglWords+0x1d8/4,b.eaglWords+0x1d8/4,16);
}
// Only the base32 attribute path has a proved call-free prefix to the native
// remap read. Producer/extended snapshots remain diagnostics, never evidence.
inline bool baseAttributeWitness(const DepthSnapshot&a,const DepthSnapshot&b,const MethodAlias*aliases=nullptr,std::size_t aliasCount=0){
 return a.request.phase==Phase::Base53F620&&a.request.drawEvidence&&a.request.expectedProgram&&a.request.expectedContext&&a.request.expectedEagl&&samePathAndBias(a,b,aliases,aliasCount)&&
  a.nodeVtable==0x5bbc60&&a.nodeMethod==(a.request.activeMethod?a.request.activeMethod:0x53f620)&&
  a.contextWords[0]==a.eagl&&b.contextWords[0]==b.eagl&&a.programWords[0]==0x5b3c94&&b.programWords[0]==0x5b3c94&&
  a.contextWords[8]>=1&&a.contextWords[8]<=4&&a.eaglWords[0x220/4]==0&&
  a.contextWords[0x34/4]==a.eaglWords[0xdc/4]&&a.contextWords[0x40/4]==a.eaglWords[0xe0/4];
}
} // namespace depth_capture
