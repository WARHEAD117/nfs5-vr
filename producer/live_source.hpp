// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// In-process, bounded, read-only original-source decoder. No file/JSON access,
// game calls, allocation, GPU work, or projected/TL buffer reads.
#include "vendor/command_snapshot.hpp"
#include "vendor/indexed_source.hpp"
#include "vendor/depth_snapshot.hpp"
#include "part_scope.hpp"
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>
namespace nfs5_live_source {
using Read=nfs5_commands::Read;
using Alias=nfs5_commands::Alias;
constexpr unsigned MaxVertices=252,MaxIndices=756,PayloadCapacity=65536;
enum class Failure:std::uint32_t {None,Identity,Program,Unsupported,Source,Changed,Payload,Bounds,Pose,Flags,Order,After};
enum class Normalization:std::uint32_t {TriangleList=1,StripExpandedPartial=2,StripDirectDriver=3};
enum class EffectsProof:std::uint32_t {LiteralNoEffects=1,OrderedMode2FilterPair=2};
enum class Origin:std::uint32_t {QueuedWorld450CFE=1,ModelPart43CC27=2,Wrapper468410=3,Inline59F1D0=4};
// Root supplies natural-call owner/queue identities, never an offline allowlist.
struct Identity {
 std::uint64_t runId=0,programSerial=0,producerSerial=0,drawEvidence=0,
               tableProofId=0,ownerPass=0,queueSerial=0;
 std::uint32_t frame=0,thread=0,phase=0,object=0,item=0,program=0,argumentTable=0;
 Origin origin=Origin::QueuedWorld450CFE;
};
struct Entry {
 Identity identity{};
 std::uint32_t topology=0,inputCount=0,naturalReturn=0,ownerCertified=0;
 nfs5_part::Witness part{};
};
struct ProducerCall {
 Identity identity{};
 std::uint32_t node=0,primary=0,secondary=0,ownerCertified=0;
};
struct BaseCall {
 Identity identity{};
 std::uint32_t node=0,ownerCertified=0;
};
struct NativeVertex {
 float xyz[3]{};std::uint32_t diffuse=0,specular=0;float uv0[2]{},uv1[2]{};
};
static_assert(sizeof(NativeVertex)==36&&offsetof(NativeVertex,uv0)==20&&offsetof(NativeVertex,uv1)==28);
struct Pose {
 std::uint32_t context=0,eagl=0,matrixA=0,matrixB=0;
 std::uint32_t a[16]{},b[16]{},projection[16]{},viewport[4]{};
 std::uint32_t nearBits=0,farBits=0,scaleBits=0,offsetBits=0,biasBits=0;
};
struct Packet {
 std::uint32_t version=1,bytes=sizeof(Packet),valid=0,knownAttributes=0;
 Identity identity{};
 std::uint32_t producerNode=0,attributeNode=0,passOrdinal=0,topology=0,
               rawEffects=0,expectedDepthWrite=UINT32_MAX,vertexCount=0,indexCount=0;
 Normalization normalization=Normalization::TriangleList;
 EffectsProof effectsProof=EffectsProof::LiteralNoEffects;
 Pose pose{};
 NativeVertex vertices[MaxVertices]{};std::uint32_t indices[MaxIndices]{};
};
static_assert(std::is_trivially_copyable_v<Packet>);
struct FlagState {std::uint32_t mode=0,sort=0,noClip=0,root=0,owner=0,manager=0,depthWrite=0;};
struct Program {
 std::uint32_t valid=0;Failure failure=Failure::None;Entry entry{};
 nfs5_commands::ActualProgramSnapshot actual{};
 std::uint32_t rawEffects=0,mode2Pair=0;FlagState entryFlags{};
 Alias aliases[3]{};unsigned aliasCount=0;
};
struct Workspace {
 std::uint32_t valid=0;Failure failure=Failure::None;ProducerCall call{};
 nfs5_commands::ActualProgramSnapshot actual{};
 indexed_capture::SourceSnapshot source{};
 std::uint32_t sourceOffsets[nfs5_commands::MaxSources]{},payloadBytes=0,nextPass=0;
 std::uint8_t payload[PayloadCapacity]{},reread[PayloadCapacity]{};
 Packet pending{};depth_capture::DepthSnapshot baseBefore{};FlagState flagsBefore{};
 std::uint32_t pendingValid=0;
};
inline bool sameOwner(const Identity&a,const Identity&b)noexcept {
 return a.runId==b.runId&&a.programSerial==b.programSerial&&a.tableProofId==b.tableProofId&&
 a.ownerPass==b.ownerPass&&a.queueSerial==b.queueSerial&&a.frame==b.frame&&a.thread==b.thread&&
 a.phase==b.phase&&a.object==b.object&&a.item==b.item&&a.program==b.program&&a.argumentTable==b.argumentTable&&a.origin==b.origin;
}
inline bool validOwner(const Identity&i)noexcept {
 const bool source=i.origin==Origin::QueuedWorld450CFE?i.queueSerial!=0:
                   i.origin==Origin::ModelPart43CC27?i.queueSerial==0:false;
 return source&&i.runId&&i.programSerial&&i.tableProofId&&i.ownerPass&&i.frame&&i.thread&&
 i.phase==1&&i.object&&i.program&&i.argumentTable;
}
inline bool at(Read read,void*u,std::uint32_t p,std::uint32_t off,void*out,std::size_t n)noexcept {
 return nfs5_commands::at(read,u,p,off,out,n);
}
inline bool flagsOnce(Read read,void*u,std::uint32_t context,FlagState&s)noexcept {
 std::uint32_t ownerWords[2]{};
 return at(read,u,0x6197e8,0,&s.mode,4)&&at(read,u,0x61975c,0,&s.sort,4)&&
 at(read,u,context,0x117ec,&s.noClip,4)&&at(read,u,0x69ed0c,0,&s.root,4)&&
 at(read,u,s.root,0,&s.owner,4)&&at(read,u,s.owner,0,ownerWords,8)&&
 (s.manager=ownerWords[1])&&at(read,u,s.manager,0x0c,&s.depthWrite,4);
}
inline bool flags(Read read,void*u,std::uint32_t context,FlagState&out)noexcept {
 FlagState a{},b{};if(!flagsOnce(read,u,context,a)||!flagsOnce(read,u,context,b)||std::memcmp(&a,&b,sizeof(a)))return false;out=a;return true;
}
inline bool entryGlobals(Read read,void*u,FlagState&out)noexcept {
 // 53F1B0-entry arguments are authoritative; its previous global context may
 // still belong to the preceding program. Context/noClip/manager authorization
 // begins only at the actual indexed producer and exact Base endpoints.
 FlagState a{},b{};
 if(!at(read,u,0x6197e8,0,&a.mode,4)||!at(read,u,0x61975c,0,&a.sort,4)||
    !at(read,u,0x6197e8,0,&b.mode,4)||!at(read,u,0x61975c,0,&b.sort,4)||a.mode!=b.mode||a.sort!=b.sort)return false;
 out=a;return true;
}
inline bool sameGraph(const nfs5_commands::Snapshot&a,const nfs5_commands::Snapshot&b)noexcept {
 if(!a.complete||!a.coherent||!b.complete||!b.coherent||a.program!=b.program||a.topology!=b.topology||
 a.inputCount!=b.inputCount||a.tableProofId!=b.tableProofId||a.knownSlots!=b.knownSlots||
 a.programWords[0]!=b.programWords[0]||a.programWords[1]!=b.programWords[1]||a.nodeCount!=b.nodeCount||
 a.sourceCount!=b.sourceCount||a.passCount!=b.passCount||a.effects!=b.effects||
 std::memcmp(&a.positions,&b.positions,sizeof(a.positions)))return false;
 for(unsigned i=0;i<a.nodeCount;++i){const auto&x=a.nodes[i];const auto&y=b.nodes[i];
  if(x.address!=y.address||x.canonical!=y.canonical||x.op!=y.op||x.dependencyCount!=y.dependencyCount||
  x.primaryKnown!=y.primaryKnown||x.secondaryKnown!=y.secondaryKnown||
  std::memcmp(x.words,y.words,sizeof(x.words))||std::memcmp(x.methods,y.methods,sizeof(x.methods))||
  std::memcmp(x.dependencies,y.dependencies,sizeof(x.dependencies))||
  std::memcmp(x.dependencySlots,y.dependencySlots,sizeof(x.dependencySlots))||
  std::memcmp(x.primary,y.primary,sizeof(x.primary))||std::memcmp(x.secondary,y.secondary,sizeof(x.secondary)))return false;
 }
 for(unsigned i=0;i<a.sourceCount;++i)if(std::memcmp(&a.sources[i],&b.sources[i],sizeof(a.sources[i])))return false;
 for(unsigned i=0;i<a.passCount;++i)if(std::memcmp(&a.passes[i],&b.passes[i],sizeof(a.passes[i])))return false;
 return true;
}
inline bool literalGraph(const nfs5_commands::Snapshot&g,std::uint32_t&pair)noexcept {
 using namespace nfs5_commands;
 pair=0;if(!g.positions.known()||g.positions.indices==Invalid||g.inputCount>MaxVertices||
 (g.topology!=1&&g.topology!=3)||!g.passCount||g.passCount>2||(g.effects!=0&&g.effects!=FlagSemanticsUnknown))return false;
 unsigned positions=0,flagsCount=0,lit=0;const Node*begin=nullptr,*end=nullptr;
 for(unsigned i=0;i<g.nodeCount;++i){const auto&n=g.nodes[i];
  if(n.op==Op::ConstantDiffuse||n.op==Op::GeneratedUV)continue;
  if(n.op==Op::LitDiffuse){if(++lit>1)return false;continue;}
  if(n.op==Op::IndexedPosition){++positions;if(n.dependencyCount!=2||n.dependencies[1]!=0)return false;}
  else if(n.op==Op::Flags){++flagsCount;
   if(n.dependencyCount||n.words[3]!=0x8000||n.words[5]!=32||n.words[6]||n.words[7]||n.methods[5]!=0x44a030||n.methods[6]!=0x44a030)return false;
   if(n.canonical==0x449aa0&&n.words[0]==0x5b3a04&&n.words[4]==0x800f&&!begin)begin=&n;
   else if(n.canonical==0x449af0&&n.words[0]==0x5b39dc&&n.words[4]==0x8010&&!end)end=&n;
   else return false;
  }else if(n.op!=Op::Provider&&n.op!=Op::IndexedUV&&n.op!=Op::IndexedDiffuse&&n.op!=Op::DrawBase&&n.op!=Op::State)return false;
 }
 if(positions!=1)return false;
 unsigned drawable=0;
 for(unsigned i=0;i<g.passCount;++i){const auto&p=g.passes[i];
  if(p.generatedUV)continue; // headlight beam pass: always rejected at its own Base
  if(p.effects!=g.effects||p.descriptor==Invalid||p.state==Invalid||!p.uv0.known()||!p.diffuse.known())return false;
  ++drawable;
 }
 if(!drawable)return false;
 if(!g.effects)return flagsCount==0;
 if(flagsCount!=2||!begin||!end||g.passCount!=2)return false;
 const auto*b0=find(g,g.passes[0].node);const auto*b1=find(g,g.passes[1].node);
 if(!b0||!b1||begin->words[2]!=b0->address||b0->words[2]!=end->address||end->words[2]!=b1->address||b1->words[2])return false;
 pair=1;return true;
}
// Rejection-only preview preflight. A true result grants NO authority and must
// always be followed by the full current beginProgram/source/typed payload proof.
// Single reads are sufficient here: a race can only avoid this early rejection;
// the authoritative double-read decoder still decides every accepted command.
inline bool maySupportProgram(Read read,void*u,std::uint32_t program,const Alias*aliases=nullptr,unsigned count=0)noexcept {
 if(count>3||(count&&!aliases))return false;
 std::uint32_t header[2]{};
 if(!at(read,u,program,0,header,sizeof(header))||header[0]!=0x5b3c94)return false;
 std::uint32_t seen[nfs5_commands::MaxNodes]{},p=header[1];unsigned used=0,positions=0,bases=0;
 while(p){
  if(used==nfs5_commands::MaxNodes)return false;
  for(unsigned i=0;i<used;++i)if(seen[i]==p)return false;
  seen[used++]=p;std::uint32_t words[12]{},canonical=0;
  if(!at(read,u,p,0,words,sizeof(words))||!at(read,u,words[0],0,&canonical,4))return false;
  for(unsigned i=0;i<count;++i)if(aliases[i].active==canonical&&aliases[i].vtable==words[0])canonical=aliases[i].canonical;
  switch(nfs5_commands::classify(canonical)){
   case nfs5_commands::Op::IndexedPosition:{
    if(++positions!=1||words[11]!=2)return false;
    std::uint32_t normal=0;if(!at(read,u,words[10],4,&normal,4)||normal)return false;
    break;
   }
   case nfs5_commands::Op::DrawBase:if(++bases>2)return false;break;
   case nfs5_commands::Op::Provider:case nfs5_commands::Op::IndexedUV:
   case nfs5_commands::Op::IndexedDiffuse:case nfs5_commands::Op::State:
   case nfs5_commands::Op::Flags:case nfs5_commands::Op::ConstantDiffuse:
   case nfs5_commands::Op::LitDiffuse:case nfs5_commands::Op::GeneratedUV:break;
   default:return false;
  }
  p=words[2];
 }
 return positions==1&&bases!=0;
}
inline bool beginProgram(Read read,void*u,const Entry&e,Program&out,const Alias*aliases=nullptr,unsigned count=0)noexcept {
 out={};const auto fail=[&](Failure f){out.failure=f;return false;};
 if(!validOwner(e.identity)||e.identity.producerSerial||e.identity.drawEvidence||!e.ownerCertified||
 !e.inputCount||e.inputCount>MaxVertices||count>3||(count&&!aliases))return fail(Failure::Identity);
 if(e.identity.origin==Origin::QueuedWorld450CFE){if(e.naturalReturn!=0x450cfe)return fail(Failure::Identity);}
 else if(e.identity.origin==Origin::ModelPart43CC27){
  nfs5_part::Witness now{};const auto&r=e.part.request;
  if(e.naturalReturn!=0x43cc27||!nfs5_part::refresh(read,u,e.part,now)||
     now.model!=e.identity.object||now.partIndex!=e.identity.item||r.programECX!=e.identity.program||
     r.argsTable!=e.identity.argumentTable||r.argsCount!=e.inputCount||r.argsTopology!=e.topology)return fail(Failure::Identity);
 }else return fail(Failure::Unsupported);
 if(!nfs5_commands::readActualProgram(read,u,e.identity.program,e.identity.argumentTable,e.topology,e.inputCount,
    e.identity.tableProofId,out.actual,aliases,count)||!out.actual.complete||!out.actual.coherent)return fail(Failure::Program);
 if(!literalGraph(out.actual.graph,out.mode2Pair))return fail(Failure::Unsupported);
 if(!entryGlobals(read,u,out.entryFlags))return fail(Failure::Flags);
 if(out.mode2Pair&&out.entryFlags.mode!=2)return fail(Failure::Flags);
 out.entry=e;out.rawEffects=out.actual.graph.effects;out.aliasCount=count;
 if(count)std::memcpy(out.aliases,aliases,count*sizeof(Alias));out.valid=1;return true;
}
inline bool authorizePart(Read read,void*u,Entry&e,const nfs5_part::Request&r)noexcept {
 if(e.naturalReturn!=r.returnAddress||e.identity.program!=r.programECX||e.identity.argumentTable!=r.argsTable||
    e.topology!=r.argsTopology||e.inputCount!=r.argsCount||!nfs5_part::observe(read,u,r,e.part))return false;
 e.identity.origin=Origin::ModelPart43CC27;e.identity.object=e.part.model;e.identity.item=e.part.partIndex;e.identity.queueSerial=0;return true;
}
inline bool scopeStable(Read read,void*u,const Program&p)noexcept {
 if(!p.valid)return false;
 if(p.entry.identity.origin==Origin::QueuedWorld450CFE)return true; // caller separately checks realqueue
 nfs5_part::Witness now{};return p.entry.identity.origin==Origin::ModelPart43CC27&&nfs5_part::refresh(read,u,p.entry.part,now);
}
inline bool endProgram(Read read,void*u,const Program&p)noexcept{return scopeStable(read,u,p);}
inline unsigned producerActive(const Program&p)noexcept {
 for(unsigned i=0;i<p.aliasCount;++i)if(p.aliases[i].vtable==0x5b3900)return p.aliases[i].active;return 0;
}
inline unsigned baseActive(const Program&p)noexcept {
 for(unsigned i=0;i<p.aliasCount;++i)if(p.aliases[i].vtable==0x5bbc60)return p.aliases[i].active;return 0;
}
inline bool genericSource(Read read,void*u,const Program&p,const ProducerCall&call,
                          const nfs5_commands::ActualProgramSnapshot&actual,indexed_capture::SourceSnapshot&out)noexcept {
 using namespace nfs5_commands;out={};const auto&g=actual.graph;
 const auto*n=find(g,call.node);
 if(!n||n->op!=Op::IndexedPosition||n->dependencyCount!=2||n->dependencies[1]||n->methods[5]!=0x44a020||n->methods[6]!=0x44a030||
    n->words[6]>=MaxSlots||n->words[7]>=MaxSlots||g.positions.pool>=g.sourceCount||g.positions.indices>=g.sourceCount)return false;
 const auto*providerNode=find(g,n->dependencies[0]);if(!providerNode)return false;
 const auto&pool=g.sources[g.positions.pool];const auto&indices=g.sources[g.positions.indices];
 const auto primary=std::uint64_t(call.identity.argumentTable)+n->words[6]*8u;
 const auto secondary=n->words[7]?std::uint64_t(call.identity.argumentTable)+n->words[7]*8u:0;
 if(primary>UINT32_MAX||secondary>UINT32_MAX||call.primary!=primary||call.secondary!=secondary||
    pool.kind!=SourceKind::Position16||pool.stride!=16||!pool.count||pool.count>256||
    indices.kind!=SourceKind::Indices8||indices.stride!=1||indices.count!=g.inputCount)return false;
 depth_capture::Request req;req.sourceBlockSerial=call.identity.producerSerial;req.frame=call.identity.frame;req.thread=call.identity.thread;
 req.node=call.node;req.phase=depth_capture::Phase::Producer449390;req.activeMethod=producerActive(p);req.expectedProgram=call.identity.program;
 if(p.entry.identity.origin==Origin::ModelPart43CC27)req.expectedEagl=p.entry.part.eagl;
 depth_capture::MethodAlias aliases[3]{};for(unsigned i=0;i<p.aliasCount;++i)aliases[i]={p.aliases[i].vtable,p.aliases[i].canonical,p.aliases[i].active};
 depth_capture::DepthSnapshot d{};
 if(!depth_capture::readBefore(read,u,req,d,aliases,p.aliasCount)||!depth_capture::validate(d,aliases,p.aliasCount)||
    d.programWords[2]!=call.identity.argumentTable||d.contextWords[1]!=g.inputCount||d.contextWords[8]!=g.topology)return false;
 indexed_capture::SourceSnapshot s{};s.complete=s.coherent=s.knownEligible=1;s.failure=indexed_capture::None;
 s.node=call.node;s.primaryArg=call.primary;s.secondaryArg=call.secondary;s.program=call.identity.program;s.table=call.identity.argumentTable;
 s.provider=providerNode->address;s.context=d.context;s.eagl=d.eagl;s.vertexCount=g.inputCount;s.poolCount=pool.count;s.topology=g.topology;
 s.indexPointer=indices.pointer;s.poolPointer=pool.pointer;s.matrixA=d.matrixA;s.matrixB=d.matrixB;
 std::memcpy(s.nodeWords,n->words,sizeof(s.nodeWords));std::memcpy(s.nodeMethods,n->methods,sizeof(s.nodeMethods));
 std::memcpy(s.providers,n->dependencies,sizeof(s.providers));std::memcpy(s.dependencySlots,n->dependencySlots,sizeof(s.dependencySlots));
 std::memcpy(s.providerWords,providerNode->words,sizeof(s.providerWords));std::memcpy(s.providerMethods,providerNode->methods,sizeof(s.providerMethods));
 std::memcpy(s.programWords,d.programWords,sizeof(s.programWords));std::memcpy(s.contextWords,d.contextWords,sizeof(s.contextWords));
 std::memcpy(s.primaryPair,n->primary,sizeof(s.primaryPair));std::memcpy(s.poolPair,providerNode->secondary,sizeof(s.poolPair));
 std::memcpy(s.eaglWords,d.eaglWords,sizeof(s.eaglWords));std::memcpy(s.matrixABits,d.matrixABits,64);std::memcpy(s.matrixBBits,d.matrixBBits,64);
 std::memcpy(s.projectionBits,d.eaglWords+0x148/4,64);std::memcpy(s.viewportBits,d.eaglWords+0x1d8/4,16);out=s;return true;
}
inline bool validateInputs(const Workspace&)noexcept;
inline bool captureProducer(Read read,void*u,const Program&p,const ProducerCall&call,Workspace&out)noexcept {
 // Reuse payload arenas. Validity and every used offset/count are reset before
 // reads; copied spans overwrite all authorized bytes. No previous Packet or
 // trailing arena contents can be submitted after a failed/new producer.
 out.valid=0;out.failure=Failure::None;out.call={};out.actual={};out.source={};
 std::memset(out.sourceOffsets,0,sizeof(out.sourceOffsets));out.payloadBytes=0;out.nextPass=0;
 out.pending.valid=0;out.pendingValid=0;out.baseBefore={};out.flagsBefore={};
 const auto fail=[&](Failure f){out.failure=f;return false;};
 if(!p.valid||!validOwner(call.identity)||!sameOwner(p.entry.identity,call.identity)||!call.identity.producerSerial||
 call.identity.drawEvidence||!call.ownerCertified)return fail(Failure::Identity);
 if(!scopeStable(read,u,p))return fail(Failure::Changed);
 if(!nfs5_commands::readActualProgram(read,u,call.identity.program,call.identity.argumentTable,p.entry.topology,p.entry.inputCount,call.identity.tableProofId,
 out.actual,p.aliases,p.aliasCount)||!sameGraph(p.actual.graph,out.actual.graph))return fail(Failure::Changed);
 if(!genericSource(read,u,p,call,out.actual,out.source))return fail(Failure::Source);
 const auto&s=out.source;
 if(s.program!=call.identity.program||s.table!=call.identity.argumentTable||s.topology!=p.entry.topology||
 s.vertexCount!=p.entry.inputCount||s.providers[1])return fail(Failure::Source);
 const auto&g=out.actual.graph;
 const auto*position=nfs5_commands::find(g,call.node);
 if(!position||position->op!=nfs5_commands::Op::IndexedPosition)return fail(Failure::Source);
 for(unsigned i=0;i<g.sourceCount;++i){const auto&r=g.sources[i];
  if(!r.bytes||r.bytes>PayloadCapacity-out.payloadBytes)return fail(Failure::Bounds);
  out.sourceOffsets[i]=out.payloadBytes;
  if(!at(read,u,r.pointer,0,out.payload+out.payloadBytes,r.bytes)||!at(read,u,r.pointer,0,out.reread+out.payloadBytes,r.bytes)||
  std::memcmp(out.payload+out.payloadBytes,out.reread+out.payloadBytes,r.bytes))return fail(Failure::Payload);
  out.payloadBytes+=r.bytes;
 }
 nfs5_commands::ActualProgramSnapshot end{};indexed_capture::SourceSnapshot sourceEnd{};
 if(!nfs5_commands::readActualProgram(read,u,s.program,s.table,s.topology,s.vertexCount,call.identity.tableProofId,end,p.aliases,p.aliasCount)||
 !sameGraph(g,end.graph)||!genericSource(read,u,p,call,end,sourceEnd)||
 !sourceEnd.coherent||!indexed_capture::sameInputs(s,sourceEnd)||std::memcmp(s.contextWords,sourceEnd.contextWords,sizeof(s.contextWords)))return fail(Failure::Changed);
 FlagState fs{};if(!flags(read,u,s.context,fs)||fs.noClip||(p.mode2Pair&&(fs.mode!=2||fs.sort!=p.entryFlags.sort)))return fail(Failure::Flags);
 if(!scopeStable(read,u,p))return fail(Failure::Changed);
 if(!validateInputs(out))return fail(Failure::Bounds);
 out.call=call;out.valid=1;return true;
}
inline bool element(const Workspace&w,nfs5_commands::Channel c,unsigned corner,unsigned stride,nfs5_commands::SourceKind kind,void*out)noexcept {
 const auto&g=w.actual.graph;if(c.pool>=g.sourceCount)return false;const auto&pool=g.sources[c.pool];
 if(pool.kind!=kind||pool.stride!=stride||pool.bytes!=pool.count*stride)return false;
 unsigned index=corner;
 if(c.indices!=nfs5_commands::Invalid){if(c.indices>=g.sourceCount)return false;const auto&i=g.sources[c.indices];
  if(i.kind!=nfs5_commands::SourceKind::Indices8||i.stride!=1||i.count!=g.inputCount||corner>=i.count)return false;
  index=w.payload[w.sourceOffsets[c.indices]+corner];
 }
 if(index>=pool.count||w.sourceOffsets[c.pool]+std::uint64_t(index)*stride+stride>w.payloadBytes)return false;
 std::memcpy(out,w.payload+w.sourceOffsets[c.pool]+index*stride,stride);return true;
}
inline bool validateInputs(const Workspace&w)noexcept {
 using namespace nfs5_commands;const auto&g=w.actual.graph;
 for(unsigned i=0;i<g.inputCount;++i){float xyz[4]{};
  if(!element(w,g.positions,i,16,SourceKind::Position16,xyz))return false;
  for(unsigned k=0;k<3;++k)if(!std::isfinite(xyz[k]))return false;
  for(unsigned p=0;p<g.passCount;++p){const auto&pass=g.passes[p];const Channel channels[]{pass.uv0,pass.uv1,pass.diffuse,pass.specular};
   const unsigned stride[]{8,8,4,4};const SourceKind kinds[]{SourceKind::UV8,SourceKind::UV8,SourceKind::Diffuse4,SourceKind::Specular4};
   for(unsigned k=0;k<4;++k)if(channels[k].known()){std::uint32_t raw[2]{};
    if(!element(w,channels[k],i,stride[k],kinds[k],raw))return false;
    if(k<2)for(unsigned v:raw)if(!std::isfinite(std::bit_cast<float>(v)))return false;
   }
  }
 }
 return true;
}
inline bool unchangedPayloads(Read read,void*u,Workspace&w)noexcept {
 const auto&g=w.actual.graph;
 for(unsigned i=0;i<g.sourceCount;++i){const auto&s=g.sources[i];const auto offset=w.sourceOffsets[i];
  if(offset>w.payloadBytes||s.bytes>w.payloadBytes-offset||
     !at(read,u,s.pointer,0,w.reread+offset,s.bytes)||std::memcmp(w.payload+offset,w.reread+offset,s.bytes))return false;
 }
 return true;
}
inline bool baseDepth(Read read,void*u,const Program&p,const Workspace&w,const BaseCall&call,depth_capture::Edge edge,depth_capture::DepthSnapshot&out)noexcept {
 depth_capture::Request r;r.sourceBlockSerial=call.identity.producerSerial;r.drawEvidence=call.identity.drawEvidence;
 r.frame=call.identity.frame;r.thread=call.identity.thread;r.node=call.node;r.phase=depth_capture::Phase::Base53F620;
 r.activeMethod=baseActive(p);r.expectedProgram=call.identity.program;r.expectedContext=w.source.context;r.expectedEagl=w.source.eagl;
 depth_capture::MethodAlias aliases[3]{};
 for(unsigned i=0;i<p.aliasCount;++i)aliases[i]={p.aliases[i].vtable,p.aliases[i].canonical,p.aliases[i].active};
 return depth_capture::readSnapshot(read,u,r,edge,out,aliases,p.aliasCount)&&depth_capture::validate(out,aliases,p.aliasCount);
}
inline bool sourcePoseMatches(const indexed_capture::SourceSnapshot&s,const depth_capture::DepthSnapshot&d)noexcept {
 return s.context==d.context&&s.eagl==d.eagl&&s.matrixA==d.matrixA&&s.matrixB==d.matrixB&&
 s.program==d.program&&s.table==d.programWords[2]&&s.vertexCount==d.contextWords[1]&&s.topology==d.contextWords[8]&&
 !std::memcmp(s.matrixABits,d.matrixABits,64)&&!std::memcmp(s.matrixBBits,d.matrixBBits,64)&&
 !std::memcmp(s.projectionBits,d.eaglWords+0x148/4,64)&&!std::memcmp(s.viewportBits,d.eaglWords+0x1d8/4,16)&&
 s.contextWords[9]==d.contextWords[9]&&s.contextWords[10]==d.contextWords[10]&&
 s.contextWords[13]==d.contextWords[13]&&s.contextWords[16]==d.contextWords[16]&&
 d.contextWords[13]==d.eaglWords[0xdc/4]&&d.contextWords[16]==d.eaglWords[0xe0/4]&&d.eaglWords[0x220/4]==0;
}
// 453110 has already written final headlight-lit colours to TL diffuse (+0x10 of each
// TL corner at context+0x434) when Base starts. It skips primitives whose context+0x11000
// flag is set (culled for the central camera) unless context flag 0x100 is set or the
// topology word is 1, so those corners keep the base colour already in the packet.
// Lighting is world space (headlight map), hence valid for both eyes.
inline bool litDiffuse(Read read,void*u,const nfs5_commands::Snapshot&g,const nfs5_commands::Pass&pass,const depth_capture::DepthSnapshot&d,Packet&packet)noexcept {
 const auto*n=nfs5_commands::find(g,pass.litNode);if(!n||n->op!=nfs5_commands::Op::LitDiffuse)return false;
 const std::uint32_t stride=n->words[5],count=d.contextWords[1],group=d.contextWords[8];
 constexpr std::uint32_t Tl=0x434,TlEnd=0x11000,Culled=0x11000;
 if((stride!=32&&stride!=40)||count!=g.inputCount||!group||group>4||Tl+std::uint64_t(count)*stride>TlEnd)return false;
 const bool all=(d.contextFlags&0x100)||group==1;
 for(std::uint32_t first=0;first<count;first+=group){
  std::uint32_t culled=0;if(!all&&!at(read,u,d.context,Culled+(first/group)*8,&culled,4))return false;
  if(culled)continue;
  for(std::uint32_t i=first;i<first+group&&i<count;++i)if(!at(read,u,d.context,Tl+i*stride+0x10,&packet.vertices[i].diffuse,4))return false;
 }
 return true;
}
inline bool prepareBase(Read read,void*u,const Program&p,Workspace&w,const BaseCall&call,Packet&out)noexcept {
 out={};w.pendingValid=0;const auto fail=[&](Failure f){w.failure=f;return false;};
 if(!p.valid||!w.valid||!call.ownerCertified||!validOwner(call.identity)||!sameOwner(w.call.identity,call.identity)||
 !call.identity.drawEvidence||call.identity.producerSerial!=w.call.identity.producerSerial)return fail(Failure::Identity);
 const auto&g=w.actual.graph;if(w.nextPass>=g.passCount||g.passes[w.nextPass].node!=call.node)return fail(Failure::Order);
 if(!scopeStable(read,u,p))return fail(Failure::Changed);
 if(!unchangedPayloads(read,u,w))return fail(Failure::Payload);
 if(!baseDepth(read,u,p,w,call,depth_capture::Edge::Before,w.baseBefore)||!sourcePoseMatches(w.source,w.baseBefore))return fail(Failure::Pose);
 if(!flags(read,u,w.source.context,w.flagsBefore)||w.flagsBefore.noClip||
 (p.mode2Pair&&(w.flagsBefore.mode!=2||w.flagsBefore.sort!=p.entryFlags.sort||w.flagsBefore.depthWrite!=w.nextPass)))return fail(Failure::Flags);
 const auto&pass=g.passes[w.nextPass];if(pass.generatedUV)return fail(Failure::Unsupported);
 Packet packet{};packet.identity=call.identity;
 packet.producerNode=w.call.node;packet.attributeNode=call.node;packet.passOrdinal=w.nextPass;
 packet.topology=g.topology;packet.rawEffects=p.rawEffects;packet.vertexCount=g.inputCount;
 packet.expectedDepthWrite=p.mode2Pair?w.nextPass:UINT32_MAX;
 packet.effectsProof=p.mode2Pair?EffectsProof::OrderedMode2FilterPair:EffectsProof::LiteralNoEffects;
 using namespace nfs5_commands;
 for(unsigned i=0;i<g.inputCount;++i){auto&v=packet.vertices[i];float xyz[4]{};
  if(!element(w,g.positions,i,16,SourceKind::Position16,xyz))return fail(Failure::Bounds);
  for(unsigned k=0;k<3;++k){if(!std::isfinite(xyz[k]))return fail(Failure::Source);v.xyz[k]=xyz[k];}
  const Channel channels[]{pass.uv0,pass.uv1,pass.diffuse,pass.specular};
  void*dest[]{v.uv0,v.uv1,&v.diffuse,&v.specular};const unsigned strides[]{8,8,4,4};
  const SourceKind kinds[]{SourceKind::UV8,SourceKind::UV8,SourceKind::Diffuse4,SourceKind::Specular4};
  for(unsigned k=0;k<4;++k)if(channels[k].known()){
   if(!element(w,channels[k],i,strides[k],kinds[k],dest[k]))return fail(Failure::Bounds);
   packet.knownAttributes|=1u<<k;
  }
  if((pass.uv0.known()&&(!std::isfinite(v.uv0[0])||!std::isfinite(v.uv0[1])))||
     (pass.uv1.known()&&(!std::isfinite(v.uv1[0])||!std::isfinite(v.uv1[1]))))return fail(Failure::Source);
 }
 if(pass.litNode&&!litDiffuse(read,u,g,pass,w.baseBefore,packet))return fail(Failure::Source);
 if(g.topology==3){if(g.inputCount%3)return fail(Failure::Bounds);packet.normalization=Normalization::TriangleList;
  for(unsigned i=0;i<g.inputCount;++i)packet.indices[packet.indexCount++]=i;
 }else if(g.topology==1){if(g.inputCount<3)return fail(Failure::Bounds);
  const bool inside=(w.baseBefore.contextFlags&0x100)!=0;
  packet.normalization=inside?Normalization::StripDirectDriver:Normalization::StripExpandedPartial;
  for(unsigned i=0;i<g.inputCount-2;++i){
   if((i&1)&&!inside){packet.indices[packet.indexCount++]=i+2;packet.indices[packet.indexCount++]=i+1;packet.indices[packet.indexCount++]=i;}
   else{packet.indices[packet.indexCount++]=i+(i&1);packet.indices[packet.indexCount++]=i+1-(i&1);packet.indices[packet.indexCount++]=i+2;}
  }
 }else return fail(Failure::Unsupported);
 const auto&d=w.baseBefore;auto&pose=packet.pose;pose.context=d.context;pose.eagl=d.eagl;pose.matrixA=d.matrixA;pose.matrixB=d.matrixB;
 std::memcpy(pose.a,d.matrixABits,64);std::memcpy(pose.b,d.matrixBBits,64);std::memcpy(pose.projection,d.eaglWords+0x148/4,64);std::memcpy(pose.viewport,d.eaglWords+0x1d8/4,16);
 pose.nearBits=d.contextWords[9];pose.farBits=d.contextWords[10];pose.scaleBits=d.contextWords[13];pose.offsetBits=d.contextWords[16];pose.biasBits=d.engineBiasBits;
 const float nearZ=std::bit_cast<float>(pose.nearBits),farZ=std::bit_cast<float>(pose.farBits);
 if(!std::isfinite(nearZ)||!std::isfinite(farZ)||nearZ<=0||farZ<=nearZ)return fail(Failure::Pose);
 w.pending=packet;w.pendingValid=1;out=packet;return true;
}
// Packet becomes authorized only after ONE natural Base execution closes.
// Caller then appends with CPU state/current immutable texture generations from
// that SAME Base AFTER. No fake span or second engine material execution.
inline bool closeBase(Read read,void*u,const Program&p,Workspace&w,const BaseCall&call,Packet&out)noexcept {
 out={};const auto fail=[&](Failure f){w.pendingValid=0;w.failure=f;return false;};
 if(!w.pendingValid||!sameOwner(w.pending.identity,call.identity)||w.pending.identity.drawEvidence!=call.identity.drawEvidence||
 w.pending.identity.producerSerial!=call.identity.producerSerial||w.pending.attributeNode!=call.node||!call.ownerCertified)return fail(Failure::Identity);
 depth_capture::DepthSnapshot after{};if(!baseDepth(read,u,p,w,call,depth_capture::Edge::After,after))return fail(Failure::After);
 if(!scopeStable(read,u,p))return fail(Failure::Changed);
 if(!unchangedPayloads(read,u,w))return fail(Failure::Payload);
 depth_capture::MethodAlias aliases[3]{};for(unsigned i=0;i<p.aliasCount;++i)aliases[i]={p.aliases[i].vtable,p.aliases[i].canonical,p.aliases[i].active};
 if(!depth_capture::baseAttributeWitness(w.baseBefore,after,aliases,p.aliasCount)||!sourcePoseMatches(w.source,after))return fail(Failure::After);
 FlagState fs{};if(!flags(read,u,w.source.context,fs)||fs.noClip||
 (p.mode2Pair&&(fs.mode!=2||fs.sort!=p.entryFlags.sort||fs.depthWrite!=w.nextPass||fs.root!=w.flagsBefore.root||fs.owner!=w.flagsBefore.owner||fs.manager!=w.flagsBefore.manager)))return fail(Failure::Flags);
 out=w.pending;out.valid=1;w.pendingValid=0;++w.nextPass;w.failure=Failure::None;return true;
}
} // namespace nfs5_live_source
