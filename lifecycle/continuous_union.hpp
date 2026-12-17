#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
#include "live_owner.hpp"
#include "vendor/union_policy.hpp"
namespace nfs5_live_lifecycle {
// Per-owner reset is intentional. The old bounded recorder is not a continuous
// lifetime counter and must never exhaust its three-capture storage over time.
// No writes to game outputs occur here: root applies/reads back each decision.
class ContinuousUnion {
 nfs5_eye_admission::Controller policy_{};nfs5_eye_admission::Record*storage_=nullptr;
 U32 capacity_=0;bool failed_=false;nfs5_eye_admission::Limits limits_{};Owner owner_{};
 static nfs5_eye_admission::Scope scope(const Identity&i)noexcept{return {i.session,i.ownerSerial,i.gameFrame,i.thread,i.phase,i.view,i.eagl,i.matrixA,i.query,i.epoch};}
 bool check(const Identity&i,const U32*a,const nfs5_eye_admission::Evidence&e)noexcept{
  const auto&x=owner_.identity;if(!policy_.active()||!sameBase(x,i)||i.query!=x.query||!i.epoch||(x.epoch&&i.epoch!=x.epoch)||!sameA(a,owner_.rawA)){failed_=true;return false;}
  const auto expected=scope(i);if(std::memcmp(&expected,&e.scope,sizeof(expected))){failed_=true;return false;}owner_.identity.epoch=i.epoch;return true;
 }
 static nfs5_eye_admission::Record preserve(const nfs5_eye_admission::Evidence&e,U32 kind,U32 keep,U32 inside,U32 eax)noexcept{
  nfs5_eye_admission::Record r;r.gateSequence=e.gateSequence;r.scope=e.scope;r.kind=kind;r.reason=U32(nfs5_eye_admission::Reason::WrongScope);r.originalKeep=r.effectiveKeep=keep;r.originalInside=r.effectiveInside=inside;r.originalEax=r.effectiveEax=eax;return r;
 }
public:
 bool configure(nfs5_eye_admission::Record*storage,U32 capacity,nfs5_eye_admission::Limits limits={})noexcept{
  if(policy_.active()||!storage||!capacity||!limits.maxTree||!limits.maxSphere||!limits.maxRegion||U64(limits.maxTree)+limits.maxSphere+limits.maxRegion>capacity)return false;storage_=storage;capacity_=capacity;limits_=limits;return true;
 }
 bool begin(const Owner&o,bool enabled=true)noexcept{
  if(policy_.active()||!storage_||!baseValid(o.identity)||!o.identity.gameFrame||o.identity.query||o.identity.epoch)return false;
  nfs5_eye_admission::Eye eyes[2];if(!unionEyes(o,eyes)||!policy_.configure(storage_,capacity_,limits_)||!policy_.beginOwner(scope(o.identity),o.rawA,eyes,enabled))return false;owner_=o;failed_=false;return true;
 }
 bool attachQuery(const Identity&i,const U32*q)noexcept{
  if(!sameBase(owner_.identity,i)||i.epoch||!policy_.attachQuery(scope(i),q)){failed_=true;return false;}owner_.identity.query=i.query;return true;
 }
 nfs5_eye_admission::Record tree(const Identity&i,const U32*a,const nfs5_eye_admission::Evidence&e,U32 node,U32 keep,U32 inside,const U32*bounds,bool known)noexcept{
  if(!check(i,a,e))return preserve(e,3,keep,inside,0);return policy_.tree(e,node,keep,inside,bounds,known);
 }
 nfs5_eye_admission::Record sphere(const Identity&i,const U32*a,const nfs5_eye_admission::Evidence&e,U32 object,U32 item,U32 eax,const U32*sphere)noexcept{
  if(!check(i,a,e))return preserve(e,4,(eax&255)!=0,0,eax);return policy_.sphere(e,object,item,eax,sphere);
 }
 nfs5_eye_admission::Record region(const Identity&i,const U32*a,const nfs5_eye_admission::Evidence&e,U32 object,U32 item,U32 eax)noexcept{
  if(!check(i,a,e))return preserve(e,5,(eax&255)==0,0,eax);return policy_.region(e,object,item,eax);
 }
 void commit(nfs5_eye_admission::Record r,nfs5_eye_admission::Apply result)noexcept{policy_.commit(r,result);}
 bool end(const Identity&i)noexcept{const bool same=sameFull(owner_.identity,i);const bool closed=policy_.endOwner(scope(i));if(!same||!closed)failed_=true;return same&&closed&&!failed_&&policy_.summary().complete;}
 bool failed()const noexcept{return failed_||policy_.summary().stopRequested;}
 bool active()const noexcept{return policy_.active();}
 nfs5_eye_admission::Summary summary()const noexcept{auto s=policy_.summary();if(failed_)s.complete=0;return s;}
 // Borrowed evidence is valid only until the next begin. Backend native packets
 // carry their own latched views and never retain this scratch-array address.
 const nfs5_eye_admission::Record* records()const noexcept{return storage_;}
};
}
