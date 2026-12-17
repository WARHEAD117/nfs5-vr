// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
namespace nfs5_commands {
using Read=bool(*)(void*,std::uint32_t,void*,std::size_t);
constexpr unsigned MaxNodes=32,MaxSlots=64,MaxSources=64,MaxPasses=8,MaxDeps=6,MaxVertices=65536;
constexpr std::uint32_t Invalid=UINT32_MAX;
// The resource resolver proves logical slot pairs after 44A250's default and
// relocation overlays. Raw runtime+2C table bytes before 44A250 are not proof.
struct LogicalTable {std::uint32_t pairs[MaxSlots][2]{};std::uint64_t knownSlots=0,proofId=0;};
struct Request {std::uint32_t version=1,program=0,topology=0,inputCount=0;LogicalTable table{};};
// ConstantDiffuse 448C30: type-5 provider that refills its own 252-dword slot with 0xFFFFFFFF
// when global 619760 is set; Base copies that slot as per-corner diffuse. Read like any provider.
// LitDiffuse 453110: TL diffuse = base colour + headlight colour x per-vertex intensity (world space).
// GeneratedUV 453CA0: writes headlight-beam UVs into the TL buffer; not reproducible yet.
enum class Op:std::uint32_t {Unknown,Provider,IndexedPosition,DirectPosition32,DirectPosition40,CustomPosition,IndexedUV,IndexedDiffuse,DrawBase,DrawExtended,State,Flags,ConstantDiffuse,LitDiffuse,GeneratedUV};
enum class SourceKind:std::uint32_t {Position16=1,Indices8,UV8,Diffuse4,Specular4,Descriptor84,State24,NormalPlane16};
enum Effect:unsigned {UnknownCommand=1,CustomNormalPlaneGate=2,ExtendedDrawUnknown=4,FlagSemanticsUnknown=8,MissingResolvedSlots=16,MatrixOrCalculationProviderUnknown=32};
struct Alias {std::uint32_t vtable=0,canonical=0,active=0;};
struct Node {std::uint32_t address=0,words[12]{},methods[7]{},canonical=0;Op op=Op::Unknown;std::uint32_t dependencyCount=0,dependencies[MaxDeps]{};std::int16_t dependencySlots[MaxDeps]{};std::uint32_t primary[2]{},secondary[2]{};unsigned primaryKnown=0,secondaryKnown=0;};
struct Source {SourceKind kind{};std::uint32_t node=0,provider=0,pointer=0,count=0,stride=0,bytes=0,slot=0,headerWord=0;};
struct Channel {std::uint32_t pool=Invalid,indices=Invalid;bool known()const noexcept{return pool!=Invalid;}};
struct Pass {std::uint32_t node=0,nodeOrdinal=0,descriptor=Invalid,state=Invalid,effects=0;Channel uv0{},uv1{},diffuse{},specular{};std::uint32_t litNode=0,generatedUV=0;};
struct Snapshot {
 std::uint32_t version=1,complete=0,coherent=0,program=0,topology=0,inputCount=0,programWords[3]{};
 std::uint64_t tableProofId=0,knownSlots=0;
 std::uint32_t nodeCount=0,sourceCount=0,passCount=0,effects=0;Channel positions{};
 Node nodes[MaxNodes]{};Source sources[MaxSources]{};Pass passes[MaxPasses]{};
};
struct ActualProgramSnapshot {std::uint32_t version=1,complete=0,coherent=0,tableAddress=0;Request request{};Snapshot graph{};};
inline bool at(Read read,void*u,std::uint32_t p,std::uint32_t off,void*out,std::size_t n){const auto sum=std::uint64_t(p)+off;return read&&p&&sum<=UINT32_MAX&&n<=UINT32_MAX-sum&&read(u,static_cast<std::uint32_t>(sum),out,n);}
inline Op classify(std::uint32_t fn){switch(fn){case 0x53f4a0:case 0x44a0a0:return Op::Provider;case 0x449390:return Op::IndexedPosition;case 0x53f4b0:return Op::DirectPosition32;case 0x53f4f0:return Op::DirectPosition40;case 0x448f80:return Op::CustomPosition;case 0x449910:return Op::IndexedUV;case 0x4499e0:return Op::IndexedDiffuse;case 0x53f620:return Op::DrawBase;case 0x53f7a0:return Op::DrawExtended;case 0x53f780:return Op::State;case 0x449aa0:case 0x449af0:case 0x53f760:return Op::Flags;case 0x448c30:return Op::ConstantDiffuse;case 0x453110:return Op::LitDiffuse;case 0x453ca0:return Op::GeneratedUV;default:return Op::Unknown;}}
inline const Node*find(const Snapshot&s,std::uint32_t p){for(unsigned i=0;i<s.nodeCount;++i)if(s.nodes[i].address==p)return &s.nodes[i];return nullptr;}
inline unsigned add(Snapshot&s,SourceKind kind,const Node&n,const Node&p,const std::uint32_t pair[2],unsigned slot,unsigned count,unsigned stride){
 const auto bytes=std::uint64_t(count)*stride;if(!count||!stride||!pair[1]||bytes>1024*1024||bytes>pair[0]||bytes>UINT32_MAX-pair[1])return Invalid;
 for(unsigned i=0;i<s.sourceCount;++i){const auto&r=s.sources[i];if(r.kind==kind&&r.node==n.address&&r.provider==p.address&&r.pointer==pair[1]&&r.count==count&&r.stride==stride&&r.slot==slot&&r.headerWord==pair[0])return i;}
 if(s.sourceCount==MaxSources)return Invalid;const auto i=s.sourceCount++;s.sources[i]={kind,n.address,p.address,pair[1],count,stride,static_cast<std::uint32_t>(bytes),slot,pair[0]};return i;
}
inline bool provider(const Snapshot&s,const Node*p,unsigned type,unsigned id){return p&&(p->op==Op::Provider||(p->op==Op::ConstantDiffuse&&type==5))&&p->words[3]==type&&p->words[4]==id&&p->words[8]==s.program&&p->methods[5]==0x44a020&&p->methods[6]==0x44a030&&p->words[6]==p->words[7]&&p->primaryKnown&&p->secondaryKnown;}
inline Channel direct(Snapshot&s,const Node&n,std::uint32_t address,unsigned type,unsigned id,SourceKind kind,unsigned stride){Channel c;const auto*p=find(s,address);if(provider(s,p,type,id))c.pool=add(s,kind,n,*p,p->secondary,p->words[7],s.inputCount,stride);return c;}
inline Channel indexed(Snapshot&s,const Node&n,unsigned type,SourceKind kind,unsigned stride){Channel c;const unsigned vtable=kind==SourceKind::UV8?0x5b3a2c:0x5b3a54;if(n.words[0]!=vtable||n.words[3]!=UINT32_MAX||n.words[4]!=0||n.words[5]!=32||n.methods[5]!=0x44a020||n.methods[6]!=0x44a030||n.dependencyCount!=1||!n.primaryKnown)return c;const auto*p=find(s,n.dependencies[0]);if(!provider(s,p,type,0)||!p->secondary[0]||p->secondary[0]%stride)return c;const unsigned count=p->secondary[0]/stride;if(count>256)return c;c.pool=add(s,kind,n,*p,p->secondary,p->words[7],count,stride);c.indices=add(s,SourceKind::Indices8,n,n,n.primary,n.words[6],s.inputCount,1);if(c.indices==Invalid)c.pool=Invalid;return c;}
inline bool describe(Snapshot&s){
 Channel uv{},diff{};unsigned state=Invalid,positionCommands=0;std::uint32_t lit=0,generatedUV=0;
 for(unsigned i=0;i<s.nodeCount;++i){const auto&n=s.nodes[i];
  // 453110 reads dep0's slot as one base colour per TL corner; dep1 (optional) remaps
  // corners into the intensity table and dep2 is the XYZ pool used to fill that table.
  if(n.op==Op::LitDiffuse){diff=Channel{};lit=0;if(n.dependencyCount==3&&(n.words[5]==32||n.words[5]==40)){const auto*p=find(s,n.dependencies[0]);
   if(provider(s,p,5,p?p->words[4]:0)){diff.pool=add(s,SourceKind::Diffuse4,n,*p,p->secondary,p->words[7],s.inputCount,4);if(diff.known())lit=n.address;}}
   if(!lit)s.effects|=UnknownCommand;}
  if(n.op==Op::GeneratedUV)generatedUV=1;
  if(n.op==Op::IndexedPosition){++positionCommands;if(n.words[0]!=0x5b3900||n.words[3]!=0x8009||n.words[4]!=0||n.dependencyCount!=2||!n.primaryKnown)continue;const auto*p=find(s,n.dependencies[0]);if(!p||!provider(s,p,1,p->words[4])||(p->words[4]!=0&&p->words[4]!=7)||!p->secondary[0]||p->secondary[0]%16||p->secondary[0]/16>256)continue;s.positions.pool=add(s,SourceKind::Position16,n,*p,p->secondary,p->words[7],p->secondary[0]/16,16);s.positions.indices=add(s,SourceKind::Indices8,n,n,n.primary,n.words[6],s.inputCount,1);if(s.positions.indices==Invalid)s.positions.pool=Invalid;}
  if(n.op==Op::DirectPosition32||n.op==Op::DirectPosition40||n.op==Op::CustomPosition){++positionCommands;const bool schema=(n.op==Op::DirectPosition32&&n.words[0]==0x5b6a34)||(n.op==Op::DirectPosition40&&n.words[0]==0x5bbe10)||(n.op==Op::CustomPosition&&n.words[0]==0x5b3a7c&&n.dependencyCount==1);if(schema&&n.words[3]==1&&(n.op==Op::CustomPosition?n.words[4]==0:(n.words[4]==0||n.words[4]==7))&&n.primaryKnown){s.positions.pool=add(s,SourceKind::Position16,n,n,n.primary,n.words[6],s.inputCount,16);s.positions.indices=Invalid;}if(n.op==Op::CustomPosition)s.effects|=CustomNormalPlaneGate;}
  if(n.op==Op::IndexedUV)uv=indexed(s,n,2,SourceKind::UV8,8);
  if(n.op==Op::IndexedDiffuse)diff=indexed(s,n,5,SourceKind::Diffuse4,4);
  if(n.op==Op::State){state=n.primaryKnown&&n.primary[0]==24?add(s,SourceKind::State24,n,n,n.primary,n.words[6],1,24):Invalid;}
  if(n.op==Op::Flags)s.effects|=FlagSemanticsUnknown;
  if(n.op==Op::Unknown)s.effects|=UnknownCommand;
  if(n.op!=Op::DrawBase&&n.op!=Op::DrawExtended)continue;
  if(s.passCount==MaxPasses)return false;auto&p=s.passes[s.passCount++];p.node=n.address;p.nodeOrdinal=i;p.state=state;p.effects=s.effects;p.uv0=uv;p.diffuse=diff;p.litNode=lit;p.generatedUV=generatedUV;
  if(n.op==Op::DrawExtended){p.effects|=ExtendedDrawUnknown;continue;}
  if(n.words[0]!=0x5bbc60||n.words[3]!=0||n.words[4]!=0||n.words[5]!=32||n.dependencyCount!=4){p.effects|=UnknownCommand;continue;}
  if(!p.uv0.known())p.uv0=direct(s,n,n.dependencies[2],2,0,SourceKind::UV8,8);
  if(!p.diffuse.known()){const auto*d=find(s,n.dependencies[0]);if(d&&d->words[3]==5&&(d->words[4]==0||d->words[4]==2))p.diffuse=direct(s,n,d->address,5,d->words[4],SourceKind::Diffuse4,4);}
  p.specular=direct(s,n,n.dependencies[1],16,0,SourceKind::Specular4,4);
  const auto*d=find(s,n.dependencies[3]);if(provider(s,d,3,0)&&d->secondary[0]==84)p.descriptor=add(s,SourceKind::Descriptor84,n,*d,d->secondary,d->words[7],1,84);
 }
 if(positionCommands!=1)s.positions=Channel{};
 return true;
}
// Pure bounded memory observer: no game callbacks, writes, allocation, global
// current context, stale program+8 table, or projected/TL vertex buffers.
inline bool readProgram(Read read,void*u,const Request&r,Snapshot&out,const Alias*aliases=nullptr,unsigned aliasCount=0){
 out={};if(r.version!=1||!r.program||r.topology<1||r.topology>4||!r.inputCount||r.inputCount>MaxVertices||!r.table.proofId||aliasCount>8||(aliasCount&&!aliases))return false;
 for(unsigned i=0;i<aliasCount;++i){const auto&a=aliases[i];if(!a.active||!((a.vtable==0x5b3900&&a.canonical==0x449390)||(a.vtable==0x5bbc60&&a.canonical==0x53f620)||(a.vtable==0x5bbca8&&a.canonical==0x53f7a0)))return false;for(unsigned j=0;j<i;++j)if(aliases[j].vtable==a.vtable)return false;}
 Snapshot s;s.program=r.program;s.topology=r.topology;s.inputCount=r.inputCount;s.tableProofId=r.table.proofId;s.knownSlots=r.table.knownSlots;
 if(!at(read,u,r.program,0,s.programWords,12)||s.programWords[0]!=0x5b3c94)return false;
 std::uint32_t address=s.programWords[1];while(address){if(s.nodeCount==MaxNodes)return false;for(unsigned j=0;j<s.nodeCount;++j)if(s.nodes[j].address==address)return false;auto&n=s.nodes[s.nodeCount++];n.address=address;if(!at(read,u,address,0,n.words,48)||!at(read,u,n.words[0],0,n.methods,28))return false;if(n.words[8]!=r.program)return false;n.canonical=n.methods[0];for(unsigned a=0;a<aliasCount;++a)if(aliases[a].vtable==n.words[0]&&aliases[a].active==n.methods[0])n.canonical=aliases[a].canonical;n.op=classify(n.canonical);
  n.dependencyCount=n.words[11];if(n.dependencyCount>MaxDeps)return false;if(n.dependencyCount&&(!at(read,u,n.words[10],0,n.dependencies,n.dependencyCount*4)||!at(read,u,n.words[9],0,n.dependencySlots,n.dependencyCount*2)))return false;
  for(unsigned k=0;k<2;++k){const auto method=n.methods[5+k];if(method==0x44a020){const auto slot=n.words[6+k];if(slot>=MaxSlots)return false;if(r.table.knownSlots&(std::uint64_t{1}<<slot)){std::memcpy(k?n.secondary:n.primary,r.table.pairs[slot],8);(k?n.secondaryKnown:n.primaryKnown)=1;}else s.effects|=MissingResolvedSlots;}else if(method!=0x44a030)s.effects|=MatrixOrCalculationProviderUnknown;}
  if(n.methods[5]==0x44a020&&n.methods[6]==0x44a030&&n.words[6]==n.words[7]){std::memcpy(n.secondary,n.primary,8);n.secondaryKnown=n.primaryKnown;}
  address=n.words[2];
 }
 if(!s.nodeCount||!describe(s))return false;
 bool stable=true;std::uint32_t program[3]{};if(!at(read,u,r.program,0,program,12))return false;stable&=!std::memcmp(program,s.programWords,12);
 for(unsigned i=0;i<s.nodeCount;++i){const auto&n=s.nodes[i];Node after;if(!at(read,u,n.address,0,after.words,48)||!at(read,u,n.words[0],0,after.methods,28))return false;stable&=!std::memcmp(after.words,n.words,48)&&!std::memcmp(after.methods,n.methods,28);if(n.dependencyCount){if(!at(read,u,n.words[10],0,after.dependencies,n.dependencyCount*4)||!at(read,u,n.words[9],0,after.dependencySlots,n.dependencyCount*2))return false;stable&=!std::memcmp(after.dependencies,n.dependencies,n.dependencyCount*4)&&!std::memcmp(after.dependencySlots,n.dependencySlots,n.dependencyCount*2);}}
 s.complete=1;s.coherent=stable?1:0;out=s;return true;
}
// Natural 53F1B0-entry oracle. Only slots actually selected by literal constant
// virtual predicates 44A020 are read, never an assumed whole64-entry allocation.
// proofId identifies the caller's capture-local natural invocation, not a guess
// that a stale resource runtime table has already received 44A250 overlays.
inline bool readActualProgram(Read read,void*u,std::uint32_t program,std::uint32_t table,std::uint32_t topology,std::uint32_t inputCount,std::uint64_t proofId,ActualProgramSnapshot&out,const Alias*aliases=nullptr,unsigned aliasCount=0){
 out={};if(!table)return false;Request r;r.program=program;r.topology=topology;r.inputCount=inputCount;r.table.proofId=proofId;Snapshot scan;if(!readProgram(read,u,r,scan,aliases,aliasCount)||!scan.coherent)return false;
 for(unsigned i=0;i<scan.nodeCount;++i)for(unsigned k=0;k<2;++k){const auto&n=scan.nodes[i];if(n.methods[5+k]!=0x44a020)continue;const auto slot=n.words[6+k];if(slot>=MaxSlots)return false;const auto bit=std::uint64_t{1}<<slot;if(!(r.table.knownSlots&bit)){if(!at(read,u,table,slot*8,r.table.pairs[slot],8))return false;r.table.knownSlots|=bit;}}
 Snapshot s;if(!readProgram(read,u,r,s,aliases,aliasCount)||!s.coherent)return false;
 if(scan.nodeCount!=s.nodeCount||std::memcmp(scan.programWords,s.programWords,12))return false;
 for(unsigned i=0;i<s.nodeCount;++i){const auto&a=scan.nodes[i];const auto&b=s.nodes[i];if(a.address!=b.address||a.canonical!=b.canonical||a.dependencyCount!=b.dependencyCount||std::memcmp(a.words,b.words,48)||std::memcmp(a.methods,b.methods,28)||std::memcmp(a.dependencies,b.dependencies,a.dependencyCount*4)||std::memcmp(a.dependencySlots,b.dependencySlots,a.dependencyCount*2))return false;}
 for(unsigned slot=0;slot<MaxSlots;++slot)if(r.table.knownSlots&(std::uint64_t{1}<<slot)){std::uint32_t pair[2];if(!at(read,u,table,slot*8,pair,8)||std::memcmp(pair,r.table.pairs[slot],8))return false;}
 ActualProgramSnapshot next;next.tableAddress=table;next.request=r;next.graph=s;next.complete=1;next.coherent=1;out=next;return true;
}
} // namespace nfs5_commands
