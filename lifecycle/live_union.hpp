#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
// Windows hook adapter for the unchanged proved monotonic policy. Storage is
// allocated by the host before patching and reused only after each owner ends.
#include "continuous_union.hpp"
#include "../integration/vendor/candidate_v2/capture/visibility/gate_wire.hpp"
#if defined(_WIN32)
#include <windows.h>
#endif
namespace nfs5_live_lifecycle {
class LiveUnion {
 ContinuousUnion controller_{};Owner owner_{};bool failed_=false;
 using Guard=bool(*)(void*,const Owner&)noexcept;Guard guard_=nullptr;void*guardUser_=nullptr;
 static bool physicalGuard(void*,const Owner&o)noexcept{
#if defined(_WIN32)
  if(GetCurrentThreadId()!=o.identity.thread)return false;SIZE_T n=0;U32 context=0,eagl=0,matrix=0,viewEagl=0,frame=0,sceneOwner=0,currentView=0,mode=0,a[16]{};unsigned char mirror=0;
  const auto word=[&](U32 p,U32&v){return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(std::uintptr_t(p)),&v,4,&n)&&n==4;};
  return word(0x69e0d4,context)&&context==o.identity.context&&word(context,eagl)&&eagl==o.identity.eagl&&word(eagl+4,matrix)&&matrix==o.identity.matrixA&&word(o.identity.view+0xc,viewEagl)&&viewEagl==eagl&&word(0x606ac4,frame)&&frame==o.identity.gameFrame&&word(0x628130,sceneOwner)&&word(sceneOwner+0x10,currentView)&&currentView==o.identity.view&&word(currentView+0x12c,mode)&&mode==2&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(0x627f43),&mirror,1,&n)&&n==1&&!(mirror&16)&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(std::uintptr_t(matrix)),a,64,&n)&&n==64&&sameA(a,o.rawA);
#else
  (void)o;return false;
#endif
 }
 static bool writeByte(U32 address,unsigned char before,unsigned char after)noexcept{
#if defined(_WIN32)
  MEMORY_BASIC_INFORMATION m{};SIZE_T n=0;unsigned char current=0;
  if(address<0x10000||!VirtualQuery(reinterpret_cast<void*>(std::uintptr_t(address)),&m,sizeof(m))||m.State!=MEM_COMMIT||(m.Protect&(PAGE_GUARD|PAGE_NOACCESS))||!(m.Protect&(PAGE_READWRITE|PAGE_WRITECOPY|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY))||!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(std::uintptr_t(address)),&current,1,&n)||n!=1||current!=before)return false;
  return WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(std::uintptr_t(address)),&after,1,&n)&&n==1&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(std::uintptr_t(address)),&current,1,&n)&&n==1&&current==after;
#else
  (void)address;(void)before;(void)after;return false;
#endif
 }
public:
 bool configure(nfs5_eye_admission::Record*storage,U32 capacity,nfs5_eye_admission::Limits limits={},Guard guard=nullptr,void*user=nullptr)noexcept{guard_=guard?guard:physicalGuard;guardUser_=user;return controller_.configure(storage,capacity,limits);}
 template<class GateOwner>bool begin(const Owner&o,const GateOwner&g,bool enabled=true)noexcept{
  const auto&i=o.identity;if(controller_.active()||!(o.known&nfs5_live::CameraKnown)||!o.rigSerial||g.pass!=i.ownerSerial||g.phase!=i.phase||g.frame!=i.gameFrame||g.thread!=i.thread||g.view!=i.view||g.eagl!=i.eagl||g.matrix!=i.matrixA||!guard_||!guard_(guardUser_,o))return false;
  if(!controller_.begin(o,enabled))return false;owner_=o;failed_=false;return true;
 }
 template<class GateOwner,class Camera>bool begin(const Owner&o,const GateOwner&g,const Camera&camera,bool enabled=true)noexcept{
  const auto&i=o.identity;if(controller_.active()||!camera.complete||!camera.coherent||camera.frame_before!=i.gameFrame||camera.frame_after!=i.gameFrame||camera.eagl!=i.eagl||camera.active_eagl!=i.eagl||camera.view!=i.view||camera.matrix!=i.matrixA||!sameA(camera.matrix_bits,o.rawA)||g.pass!=i.ownerSerial||g.phase!=i.phase||g.frame!=i.gameFrame||g.thread!=i.thread||g.view!=i.view||g.eagl!=i.eagl||g.matrix!=i.matrixA||!guard_||!guard_(guardUser_,o))return false;
  if(!controller_.begin(o,enabled))return false;owner_=o;failed_=false;return true;
 }
 bool attach(const U32*queryBits,U32 query)noexcept{auto i=owner_.identity;i.query=query;i.epoch=0;if(!controller_.attachQuery(i,queryBits)){failed_=true;return false;}owner_.identity.query=query;return true;}
 bool attach(const Identity&i,const U32*queryBits)noexcept{if(!sameBase(owner_.identity,i)||i.epoch)return false;return attach(queryBits,i.query);}
 template<class SavedFrame>bool apply(const nfs5_gate::Event&e,SavedFrame*f)noexcept{
  if(!controller_.active())return true;if(e.kind<3||e.kind>5)return true;
  if(!f||!e.epochBefore||e.epochBefore!=e.epochAfter||!guard_||!guard_(guardUser_,owner_)){failed_=true;return false;}
  auto i=owner_.identity;i.ownerSerial=e.ownerPass;i.gameFrame=e.frame;i.thread=e.thread;i.phase=e.phase;i.view=e.view;i.eagl=e.eagl;i.matrixA=e.matrix;i.query=e.query;i.epoch=e.epochBefore;
  nfs5_eye_admission::Evidence evidence;evidence.scope={i.session,e.ownerPass,e.frame,e.thread,e.phase,e.view,e.eagl,e.matrix,e.query,e.epochBefore};evidence.gateSequence=e.sequence;evidence.callReturn=e.callReturn;evidence.valid=e.valid;std::memcpy(evidence.queryBits,e.queryBits,sizeof(evidence.queryBits));nfs5_eye_admission::Record decision;
  if(e.kind==3)decision=controller_.tree(i,owner_.rawA,evidence,e.node,e.keep,e.fullyInside,e.boundsBits,(e.valid&nfs5_gate::BoundsRead)!=0);
  else if(e.kind==4)decision=controller_.sphere(i,owner_.rawA,evidence,e.object,e.item,e.returnEax,e.sphereBits);
  else decision=controller_.region(i,owner_.rawA,evidence,e.object,e.item,e.returnEax);
  auto result=nfs5_eye_admission::Apply::NotNeeded;
  if(decision.mutationRequested){
   if(e.kind==4){if(f->eax!=e.returnEax){result=nfs5_eye_admission::Apply::ReadbackMismatch;}else{f->eax=decision.effectiveEax;result=nfs5_eye_admission::Apply::Applied;}}
   else if(e.argumentBits[4]==e.argumentBits[5])result=nfs5_eye_admission::Apply::WriteFailed;
   else{const bool inside=writeByte(e.argumentBits[5],static_cast<unsigned char>(e.fullyInside),static_cast<unsigned char>(decision.effectiveInside));const bool keep=inside&&writeByte(e.argumentBits[4],static_cast<unsigned char>(e.keep),static_cast<unsigned char>(decision.effectiveKeep));result=keep?nfs5_eye_admission::Apply::Applied:nfs5_eye_admission::Apply::WriteFailed;}
  }
  controller_.commit(decision,result);owner_.identity.epoch=e.epochBefore;if(controller_.failed()){failed_=true;return false;}return true;
 }
 bool end(const Identity&i)noexcept{const bool ok=controller_.end(i);failed_|=!ok;return ok&&!failed_;}
 bool active()const noexcept{return controller_.active();}
 bool failed()const noexcept{return failed_||controller_.failed();}
 nfs5_eye_admission::Summary summary()const noexcept{auto s=controller_.summary();if(failed_)s.complete=0;return s;}
 const nfs5_eye_admission::Record* records()const noexcept{return controller_.records();}
};
}
namespace nfs5_live_union {
// Root observer convenience adapter. One global instance, configured before
// hooks, owns fixed scratch. No file I/O, capture allowlist or plan counter.
class Recorder {
 static constexpr std::uint32_t Capacity=8192+2048+2048;
 nfs5_eye_admission::Record records_[Capacity]{};
 nfs5_live_lifecycle::LiveUnion union_{};std::uint32_t pid_=0,thread_=0;std::uint64_t session_=0;
public:
 bool configure(std::uint32_t pid,std::uint32_t thread,std::uint64_t session)noexcept{if(!pid||!thread||!session)return false;pid_=pid;thread_=thread;session_=session;return union_.configure(records_,Capacity);}
 template<class GateOwner>bool begin(const nfs5_live::Owner&o,const GateOwner&g)noexcept{return pid_&&o.identity.session==session_&&o.identity.thread==thread_&&union_.begin(o,g);}
 bool attach(const nfs5_live::Identity&i,const std::uint32_t*queryBits)noexcept{return union_.attach(i,queryBits);}
 template<class Frame>bool apply(const nfs5_gate::Event&e,Frame*f)noexcept{return union_.apply(e,f);}
 bool end(const nfs5_live::Identity&i)noexcept{return union_.end(i);}
 bool active()const noexcept{return union_.active();}
 bool failed()const noexcept{return union_.failed();}
 nfs5_eye_admission::Summary summary()const noexcept{return union_.summary();}
 std::uint64_t promoted()const noexcept{const auto s=summary();return std::uint64_t(s.treePromotions)+s.spherePromotions;}
};
}
