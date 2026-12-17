// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cmath>
namespace indexed_capture {
using Read=bool(*)(void*,std::uint32_t,void*,std::size_t);
constexpr unsigned MaxPool=256,MaxInputBlock=252,MaxTableSlots=64;
constexpr std::uint32_t ProducerMethod=0x449390,ProducerVtable=0x5b3900,ProviderMethod=0x44a0a0,ProviderVtable=0x5b3aa4,ProgramVtable=0x5b3c94;
enum Failure:std::uint32_t {None,ReadFailed,InvalidNode,InvalidProvider,InvalidProgram,InvalidTable,InvalidCount,InvalidInput,EndpointChanged};
struct SourceSnapshot {
 std::uint32_t version=1,complete=0,coherent=0,knownEligible=0,failure=ReadFailed;
 std::uint32_t node=0,primaryArg=0,secondaryArg=0,program=0,table=0,provider=0,context=0,eagl=0;
 std::uint32_t vertexCount=0,poolCount=0,topology=0,indexPointer=0,poolPointer=0,matrixA=0,matrixB=0;
 std::uint32_t nodeWords[12]{},nodeMethods[7]{},providers[2]{};
 std::int16_t dependencySlots[2]{};
 std::uint32_t providerWords[12]{},providerMethods[7]{},programWords[3]{},contextWords[17]{};
 std::uint32_t primaryPair[2]{},poolPair[2]{},eaglWords[0x224/4]{};
 std::uint32_t matrixABits[16]{},matrixBBits[16]{},projectionBits[16]{},viewportBits[4]{};
};
using Snapshot=SourceSnapshot;
inline bool readSource(Read,void*,std::uint32_t node,std::uint32_t primaryArg,std::uint32_t secondaryArg,SourceSnapshot&,std::uint32_t activeMethod=0);
inline bool sameInputs(const SourceSnapshot&,const SourceSnapshot&);
namespace detail {
inline bool at(Read read,void*user,std::uint32_t base,std::uint32_t offset,void*out,std::size_t bytes){
 const std::uint64_t a=std::uint64_t(base)+offset;
 return read&&base&&a<=UINT32_MAX&&bytes<=UINT32_MAX-a&&read(user,static_cast<std::uint32_t>(a),out,bytes);
}
inline bool metadata(Read read,void*user,std::uint32_t node,std::uint32_t primary,std::uint32_t secondary,SourceSnapshot&s,std::uint32_t active){
 s=SourceSnapshot{};s.node=node;s.primaryArg=primary;s.secondaryArg=secondary;
 if(!at(read,user,node,0,s.nodeWords,sizeof(s.nodeWords))||!at(read,user,s.nodeWords[0],0,s.nodeMethods,sizeof(s.nodeMethods)))return false;
 if(s.nodeWords[0]!=ProducerVtable||(s.nodeMethods[0]!=ProducerMethod&&(!active||s.nodeMethods[0]!=active))||s.nodeMethods[5]!=0x44a020||s.nodeMethods[6]!=0x44a030||s.nodeWords[3]!=0x8009||s.nodeWords[4]!=0||s.nodeWords[11]!=2){s.failure=InvalidNode;return false;}
 s.program=s.nodeWords[8];
 if(!at(read,user,s.nodeWords[10],0,s.providers,sizeof(s.providers))||!at(read,user,s.nodeWords[9],0,s.dependencySlots,sizeof(s.dependencySlots))||!at(read,user,s.program,0,s.programWords,sizeof(s.programWords)))return false;
 s.provider=s.providers[0];s.table=s.programWords[2];
 if(!at(read,user,s.provider,0,s.providerWords,sizeof(s.providerWords))||!at(read,user,s.providerWords[0],0,s.providerMethods,sizeof(s.providerMethods)))return false;
 if(s.providerWords[0]!=ProviderVtable||s.providerMethods[0]!=ProviderMethod||s.providerMethods[5]!=0x44a020||s.providerMethods[6]!=0x44a030||s.providerWords[3]!=1||(s.providerWords[4]!=0&&s.providerWords[4]!=7)||s.providerWords[8]!=s.program){s.failure=InvalidProvider;return false;}
 if(s.programWords[0]!=ProgramVtable||s.programWords[1]!=s.provider||s.providerWords[2]!=node){s.failure=InvalidProgram;return false;}
 if(s.nodeWords[6]>=MaxTableSlots||s.nodeWords[7]!=s.nodeWords[6]||s.providerWords[6]!=s.providerWords[7]||s.providerWords[7]>=MaxTableSlots||std::uint64_t(s.table)+s.nodeWords[6]*8u!=primary||secondary!=primary){s.failure=InvalidTable;return false;}
 if(!at(read,user,s.table,s.nodeWords[6]*8,s.primaryPair,sizeof(s.primaryPair))||!at(read,user,s.table,s.providerWords[7]*8,s.poolPair,sizeof(s.poolPair))||!at(read,user,0x69e0d4,0,&s.context,4)||!at(read,user,s.context,0,s.contextWords,sizeof(s.contextWords)))return false;
 s.vertexCount=s.contextWords[1];s.topology=s.contextWords[8];s.eagl=s.contextWords[0];s.poolCount=s.poolPair[0]>>4;s.poolPointer=s.poolPair[1];s.indexPointer=s.primaryPair[1];
 if(!s.vertexCount||s.vertexCount>MaxInputBlock||!s.poolCount||s.poolCount>MaxPool||(s.poolPair[0]&15)||s.topology<1||s.topology>4){s.failure=InvalidCount;return false;}
 if(!s.poolPointer||!s.indexPointer||s.vertexCount>UINT32_MAX-s.indexPointer||std::uint64_t(s.poolCount)*16>UINT32_MAX-s.poolPointer){s.failure=InvalidInput;return false;}
 if(!at(read,user,s.eagl,0,s.eaglWords,sizeof(s.eaglWords)))return false;
 s.matrixA=s.eaglWords[1];s.matrixB=s.eaglWords[0x60/4];
 if(!at(read,user,s.matrixA,0,s.matrixABits,64)||!at(read,user,s.matrixB,0,s.matrixBBits,64))return false;
 std::memcpy(s.projectionBits,s.eaglWords+0x148/4,64);std::memcpy(s.viewportBits,s.eaglWords+0x1d8/4,16);
 s.failure=None;s.complete=s.knownEligible=1;return true;
}
inline bool inputs(Read read,void*user,const SourceSnapshot&s,std::uint32_t*pool,unsigned char*indices){
 if(!at(read,user,s.poolPointer,0,pool,s.poolCount*16)||!at(read,user,s.indexPointer,0,indices,s.vertexCount))return false;
 for(unsigned i=0;i<s.vertexCount;i++)if(indices[i]>=s.poolCount)return false;
 for(unsigned i=0;i<s.poolCount;i++)for(unsigned k=0;k<3;k++){float f;std::memcpy(&f,pool+4*i+k,4);if(!std::isfinite(f))return false;}
 return true;
}
} // namespace detail
// Metadata and input spans are bounded and reread without executing game code.
// This does not install hooks, write memory, or invoke the transform/cache.
inline bool readSource(Read read,void*user,std::uint32_t node,std::uint32_t primary,std::uint32_t secondary,SourceSnapshot&out,std::uint32_t active){
 SourceSnapshot first,after;out=SourceSnapshot{};
 if(!detail::metadata(read,user,node,primary,secondary,first,active)){out=first;return false;}
 std::uint32_t pool[MaxPool*4]{},poolEnd[MaxPool*4]{};unsigned char indices[MaxInputBlock]{},indicesEnd[MaxInputBlock]{};
 if(!detail::inputs(read,user,first,pool,indices)){first.failure=InvalidInput;first.knownEligible=0;out=first;return false;}
 if(!detail::metadata(read,user,node,primary,secondary,after,active)||!detail::inputs(read,user,after,poolEnd,indicesEnd)){out=first;out.failure=ReadFailed;out.complete=out.coherent=0;return false;}
 first.coherent=std::memcmp(&first,&after,sizeof(first))==0&&std::memcmp(pool,poolEnd,first.poolCount*16)==0&&std::memcmp(indices,indicesEnd,first.vertexCount)==0;
 if(!first.coherent)first.failure=EndpointChanged;
 out=first;return true;
}
// Compare immutable source identity, not producer output/cache state in ctx.
inline bool sameInputs(const SourceSnapshot&a,const SourceSnapshot&b){
 const std::uint32_t identityA[]{a.node,a.primaryArg,a.secondaryArg,a.program,a.table,a.provider,a.context,a.eagl,a.vertexCount,a.poolCount,a.topology,a.indexPointer,a.poolPointer,a.matrixA,a.matrixB};
 const std::uint32_t identityB[]{b.node,b.primaryArg,b.secondaryArg,b.program,b.table,b.provider,b.context,b.eagl,b.vertexCount,b.poolCount,b.topology,b.indexPointer,b.poolPointer,b.matrixA,b.matrixB};
 return !std::memcmp(identityA,identityB,sizeof(identityA))&&!std::memcmp(a.nodeWords,b.nodeWords,sizeof(a.nodeWords))&&!std::memcmp(a.nodeMethods,b.nodeMethods,sizeof(a.nodeMethods))&&!std::memcmp(a.providers,b.providers,sizeof(a.providers))&&!std::memcmp(a.dependencySlots,b.dependencySlots,sizeof(a.dependencySlots))&&!std::memcmp(a.providerWords,b.providerWords,sizeof(a.providerWords))&&!std::memcmp(a.providerMethods,b.providerMethods,sizeof(a.providerMethods))&&!std::memcmp(a.programWords,b.programWords,sizeof(a.programWords))&&!std::memcmp(a.primaryPair,b.primaryPair,sizeof(a.primaryPair))&&!std::memcmp(a.poolPair,b.poolPair,sizeof(a.poolPair))&&!std::memcmp(a.matrixABits,b.matrixABits,64)&&!std::memcmp(a.matrixBBits,b.matrixBBits,64)&&!std::memcmp(a.projectionBits,b.projectionBits,64)&&!std::memcmp(a.viewportBits,b.viewportBits,16)&&a.contextWords[0]==b.contextWords[0]&&a.contextWords[1]==b.contextWords[1]&&a.contextWords[8]==b.contextWords[8]&&a.eaglWords[0x10/4]==b.eaglWords[0x10/4];
}
} // namespace indexed_capture
