// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "gate_wire.hpp"
#include <cstring>
#include <limits>
namespace nfs5_gate {
using Read=bool(*)(void*,std::uint32_t,void*,std::size_t)noexcept;
struct Saved {std::uint32_t edi,esi,ebp,esp,ebx,edx,ecx,eax,flags,ret,args[8];};
struct Owner {
 std::uint64_t pass=0;
 std::uint32_t phase=0,frame=0,thread=0,view=0,eagl=0,matrix=0;
};
inline bool valid(Owner a)noexcept{return a.pass&&a.frame&&a.thread&&a.view&&a.eagl&&a.matrix&&(a.phase==MainPhase||a.phase==MirrorPhase);}
inline bool same(Owner a,Owner b)noexcept{return valid(a)&&a.pass==b.pass&&a.phase==b.phase&&a.frame==b.frame&&a.thread==b.thread&&a.view==b.view&&a.eagl==b.eagl&&a.matrix==b.matrix;}
inline Owner owner(const Event&e)noexcept{return {e.ownerPass,e.phase,e.frame,e.thread,e.view,e.eagl,e.matrix};}
inline constexpr std::uint32_t NoEvent=UINT32_MAX;
// Caller-owned zeroed fixed storage; no allocation, file access, locking or
// mutation of game outputs occurs here. Tokens refer only to this storage.
// begin/end must bracket the ONE original natural call, not a replay call.
class Recorder {
 Read read_=nullptr;void*user_=nullptr;Event*events_=nullptr;
 std::uint32_t capacity_=0,count_=0,dropped_=0,query_=0,lastNode_=0,lastQuery_=0,pending_=0;
 Owner owner_{};std::uint32_t lastBounds_[6]{},stack_[64]{};bool bounds_=false,poison_=false;
 bool at(std::uint32_t base,std::uint32_t off,void*out,std::size_t bytes)const noexcept{
  const auto p=std::uint64_t(base)+off;return base&&read_&&p<=UINT32_MAX&&bytes<=UINT32_MAX-p&&read_(user_,std::uint32_t(p),out,bytes);
 }
 bool word(std::uint32_t base,std::uint32_t off,std::uint32_t&v)const noexcept{return at(base,off,&v,4);}
public:
 void configure(Read read,void*user,Event*storage,std::uint32_t capacity)noexcept{
  read_=read;user_=user;events_=storage;capacity_=capacity<=MaxEvents?capacity:0;
  count_=dropped_=query_=lastNode_=lastQuery_=pending_=0;owner_={};bounds_=poison_=false;
 }
 bool beginOwner(Owner o)noexcept{
  if(valid(owner_)||!valid(o)){poison_=true;return false;}owner_=o;query_=lastNode_=lastQuery_=0;bounds_=false;return true;
 }
 bool endOwner(Owner o)noexcept{const bool ok=same(owner_,o)&&!pending_;if(!ok)poison_=true;owner_={};query_=0;bounds_=false;return ok;}
 std::uint32_t currentQuery()const noexcept{return query_;}
 std::uint32_t count()const noexcept{return count_;}
 std::uint32_t dropped()const noexcept{return dropped_;}
 bool complete()const noexcept{return !poison_&&!dropped_&&!pending_&&!valid(owner_);}
 std::uint32_t begin(Kind kind,const Saved&f,Owner o,bool cameraStable,std::uint64_t submitSerial=0)noexcept{
  if(!same(owner_,o)||!events_||count_>=capacity_||pending_>=64){++dropped_;return NoEvent;}
  const auto k=std::uint32_t(kind);if(k<1||k>6){poison_=true;return NoEvent;}
  if(kind!=Kind::Submit&&f.ret!=Sites[k-1].call+5){poison_=true;return NoEvent;}
  if(kind==Kind::Submit&&(!submitSerial||(f.ret!=0x47fa29&&f.ret!=0x47fa5e&&f.ret!=0x47fabb)))return NoEvent;
  const auto token=count_++;stack_[pending_++]=token;Event&e=events_[token];e={};e.sequence=token;e.ownerPass=o.pass;e.phase=o.phase;e.frame=o.frame;e.thread=o.thread;e.view=o.view;e.eagl=o.eagl;e.matrix=o.matrix;e.kind=k;e.callReturn=f.ret;e.submitSerial=submitSerial;e.valid=Before|(cameraStable?CameraBefore:0);
  e.query=query_;if(kind==Kind::Query){e.query=f.ecx;query_=f.ecx;bounds_=false;}
  const unsigned args=kind==Kind::Submit?2:Sites[k-1].arguments;std::memcpy(e.argumentBits,f.args,args*4);
  if(kind==Kind::NodeBounds)e.node=f.ecx;
  if(kind==Kind::Tree){e.node=f.esi;e.query=f.ecx;if(bounds_&&lastNode_==e.node&&lastQuery_==e.query){std::memcpy(e.boundsBits,lastBounds_,24);e.valid|=BoundsRead;}}
  if(kind==Kind::Sphere||kind==Kind::Region||kind==Kind::Submit){
   e.object=kind==Kind::Submit?f.ecx:f.esi;e.item=kind==Kind::Submit?f.args[0]:(f.edi&0xffff);
   word(e.object,0,e.objectVtable);
   if(kind!=Kind::Submit){if(at(f.args[0],0,e.sphereBits,12))e.valid|=SphereRead;word(f.ebp,0,e.objectFlags);}
   if(kind==Kind::Sphere){e.sphereBits[3]=f.args[1];if(f.ecx!=o.eagl)e.valid&=~CameraBefore;}
   if(kind==Kind::Region){e.query=f.args[1];if(e.query!=query_)e.valid&=~CameraBefore;}
  }
  word(0x628c4c,0,e.epochBefore);if(e.query&&at(e.query,0,e.queryBits,sizeof(e.queryBits)))e.valid|=QueryRead;
  return token;
 }
 bool end(std::uint32_t token,const Saved&f,Owner o,bool cameraStable)noexcept{
  if(token==NoEvent)return false;if(token>=count_){poison_=true;return false;}Event&e=events_[token];
  if((e.valid&After)||!pending_||stack_[pending_-1]!=token||!same(owner(e),o)||!same(owner_,o)){poison_=true;return false;}
  e.returnEax=f.eax;e.valid|=After|(cameraStable?CameraAfter:0);if(pending_)--pending_;else poison_=true;word(0x628c4c,0,e.epochAfter);
  if(e.epochBefore&&e.epochAfter==e.epochBefore)e.valid|=EpochStable;
  if(e.kind==std::uint32_t(Kind::Query)){if(at(e.query,0,e.queryBits,sizeof(e.queryBits)))e.valid|=QueryRead;}
  if(e.kind==std::uint32_t(Kind::NodeBounds)){
   bounds_=at(e.argumentBits[1],0,e.boundsBits,12)&&at(e.argumentBits[2],0,e.boundsBits+3,12);
   if(bounds_){e.valid|=BoundsRead;lastNode_=e.node;lastQuery_=e.query;std::memcpy(lastBounds_,e.boundsBits,24);}
  }
  if(e.kind==std::uint32_t(Kind::Tree)){unsigned char keep=0,inside=0;if(at(e.argumentBits[4],0,&keep,1)&&at(e.argumentBits[5],0,&inside,1)){e.keep=keep;e.fullyInside=inside;e.valid|=TreeOutputs;}}
  return true;
 }
};
}
