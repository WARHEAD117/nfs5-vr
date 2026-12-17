// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Monotonic admission only. No engine calls, global writes, allocation,
// traversal replay, object dedup writes, Region override, or distance override.
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cmath>
namespace nfs5_eye_admission {
using U32=std::uint32_t;using U64=std::uint64_t;
enum class Kind:U32 {Tree=3,Sphere=4,Region=5};
enum class Reason:U32 {NativeKept,EyeUnion,OutsideEyes,UnknownNodeKeep,UnknownSpherePreserve,Disabled,WrongScope,QueryCameraMismatch,UnpairedEvidence,DuplicateGate,RegionPreserved,InvalidPlan};
enum class Apply:U32 {NotNeeded,Applied,ReadbackMismatch,WriteFailed,NotAttempted};
struct Scope {U64 captureId=0,ownerPass=0;U32 frame=0,thread=0,phase=0,view=0,eagl=0,matrix=0,query=0,epoch=0;};
struct Eye {double worldToEye[16]{},clipFromWorld[16]{};double nearDistance=0,farDistance=0;};
struct Limits {U32 maxTree=8192,maxSphere=2048,maxRegion=2048;};
struct Evidence {
 Scope scope{};U64 gateSequence=0;U32 callReturn=0,valid=0;
 U32 queryBits[51]{};
};
// Raw Event has Before|After|CameraBefore|CameraAfter|QueryRead|EpochStable.
constexpr U32 Required=1|2|4|8|16|256,BoundsRead=32,SphereRead=64;
#pragma pack(push,4)
struct Record {
 U64 gateSequence=0;Scope scope{};
 U32 kind=0,reason=0,scopeValid=0,inputKnown=0,eyeMask=0;
 U32 node=0,object=0,item=0;
 U32 originalKeep=0,originalInside=0,originalEax=0;
 U32 effectiveKeep=0,effectiveInside=0,effectiveEax=0;
 U32 mutationRequested=0,applyStatus=0,budgetExceeded=0,modeEnabled=0;
};
struct Summary {
 U32 version=1,recordBytes=sizeof(Record),records=0,dropped=0,owners=0,ownersClosed=0;
 U32 treeCalls=0,sphereCalls=0,regionCalls=0,treePromotions=0,spherePromotions=0;
 U32 unknownNodePromotions=0,invalidEvidence=0,applyFailures=0,budgetExceeded=0;
 U32 stopRequested=0,complete=0;
};
#pragma pack(pop)
static_assert(sizeof(Scope)==48&&sizeof(Record)==128&&sizeof(Summary)==68);
inline bool ptr(U32 p)noexcept{return p>=0x10000;}
inline float asFloat(U32 b)noexcept{float f;std::memcpy(&f,&b,4);return f;}
inline bool baseScope(const Scope&s)noexcept{return s.captureId&&s.ownerPass&&s.frame&&s.thread&&s.phase==1&&ptr(s.view)&&ptr(s.eagl)&&ptr(s.matrix);}
inline bool sameBase(const Scope&a,const Scope&b)noexcept{return baseScope(a)&&a.captureId==b.captureId&&a.ownerPass==b.ownerPass&&a.frame==b.frame&&a.thread==b.thread&&a.phase==b.phase&&a.view==b.view&&a.eagl==b.eagl&&a.matrix==b.matrix;}
// Rotations to 0.01, as rawCameraValid (live_owner.hpp): the game's own cameras are off a rotation by a few 1e-4 (the race
// intro's fly-by 0.000251), and the eyes' world-to-eye transforms carry the camera's rotation, so they are the same.
inline bool finiteRawCamera(const U32*a)noexcept{
 for(unsigned k=0;k<16;++k)if(!std::isfinite(asFloat(a[k])))return false;
 if(asFloat(a[3])!=0||asFloat(a[7])!=0||asFloat(a[11])!=0||asFloat(a[15])!=1)return false;
 for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j){double dot=0;for(unsigned k=0;k<3;++k)dot+=double(asFloat(a[i*4+k]))*asFloat(a[j*4+k]);if(std::fabs(dot-(i==j?1:0))>.01)return false;}return true;
}
inline bool eyeValid(const Eye&e)noexcept{
 if(!std::isfinite(e.nearDistance)||!std::isfinite(e.farDistance)||e.nearDistance<=0||e.farDistance<=e.nearDistance)return false;
 for(unsigned k=0;k<16;++k)if(!std::isfinite(e.worldToEye[k])||!std::isfinite(e.clipFromWorld[k]))return false;
 if(e.worldToEye[12]!=0||e.worldToEye[13]!=0||e.worldToEye[14]!=0||e.worldToEye[15]!=1)return false;
 for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j){double dot=0;for(unsigned k=0;k<3;++k)dot+=e.worldToEye[i*4+k]*e.worldToEye[j*4+k];if(std::fabs(dot-(i==j?1:0))>.01)return false;}return true;
}
inline bool queryCameraSame(const U32*query,const U32*a)noexcept{
 for(unsigned row=0;row<3;++row){const double sign=row==2?-1:1;
  for(unsigned col=0;col<3;++col)if(double(asFloat(query[30+col*3+row]))!=sign*asFloat(a[col*4+row]))return false;
  if(double(asFloat(query[3+row]))!=sign*asFloat(a[12+row]))return false;
 }return true;
}
inline bool planes(const Eye&e,double(*p)[4])noexcept{
 if(!eyeValid(e))return false;
 for(unsigned k=0;k<4;++k){p[0][k]=e.clipFromWorld[12+k]+e.clipFromWorld[k];p[1][k]=e.clipFromWorld[12+k]-e.clipFromWorld[k];p[2][k]=e.clipFromWorld[12+k]+e.clipFromWorld[4+k];p[3][k]=e.clipFromWorld[12+k]-e.clipFromWorld[4+k];p[4][k]=e.worldToEye[8+k]-e.nearDistance*e.worldToEye[12+k];p[5][k]=e.farDistance*e.worldToEye[12+k]-e.worldToEye[8+k];}
 for(unsigned n=0;n<6;++n){for(double v:p[n])if(!std::isfinite(v))return false;const double norm=std::hypot(p[n][0],p[n][1],p[n][2]);if(!std::isfinite(norm)||norm<1e-12)return false;}return true;
}
inline bool sphereKept(const Eye&e,const double*s,bool&known)noexcept{
 known=false;for(unsigned k=0;k<4;++k)if(!std::isfinite(s[k]))return true;if(s[3]<0)return true;
 double p[6][4];if(!planes(e,p))return true;
 for(const auto&q:p){const double norm=std::hypot(q[0],q[1],q[2]);const double d=q[0]*s[0]+q[1]*s[1]+q[2]*s[2]+q[3];const double guard=1e-8*(1+std::fabs(q[3])+norm*(std::fabs(s[0])+std::fabs(s[1])+std::fabs(s[2])+s[3]));if(!std::isfinite(d)||!std::isfinite(guard))return true;if(d < -s[3]*norm-guard){known=true;return false;}}
 known=true;return true;
}
inline bool boundsKept(const Eye&e,const double*b,bool&known)noexcept{
 known=false;for(unsigned k=0;k<6;++k)if(!std::isfinite(b[k]))return true;for(unsigned k=0;k<3;++k)if(b[k]>b[k+3])return true;
 double p[6][4];if(!planes(e,p))return true;
 for(const auto&q:p){double d=q[3],magnitude=std::fabs(q[3])+1;for(unsigned k=0;k<3;++k){const double term=q[k]*b[k+(q[k]>=0?3:0)];d+=term;magnitude+=std::fabs(term);}if(!std::isfinite(d)||!std::isfinite(magnitude))return true;if(d < -1e-8*magnitude){known=true;return false;}}
 known=true;return true;
}
class Controller {
 Record*records_=nullptr;U32 capacity_=0;Limits limits_{};Summary summary_{};
 Scope owner_{};U32 a_[16]{};Eye eyes_[2]{};bool active_=false,enabled_=false,queryAttached_=false;
 U64 lastSequence_=0;bool hadSequence_=false;U32 tree_=0,sphere_=0,region_=0;
 bool evidence(const Evidence&e,Record&r)noexcept{
  if(!active_||!sameBase(owner_,e.scope)||!queryAttached_||e.scope.query!=owner_.query||!e.scope.epoch||(owner_.epoch&&e.scope.epoch!=owner_.epoch)){r.reason=U32(Reason::WrongScope);return false;}
  if((e.valid&Required)!=Required){r.reason=U32(Reason::UnpairedEvidence);return false;}
  if(!queryCameraSame(e.queryBits,a_)){r.reason=U32(Reason::QueryCameraMismatch);return false;}
  if(hadSequence_&&e.gateSequence<=lastSequence_){r.reason=U32(Reason::DuplicateGate);return false;}
  owner_.epoch=e.scope.epoch;lastSequence_=e.gateSequence;hadSequence_=true;r.scopeValid=1;return true;
 }
 Record initial(Kind kind,const Evidence&e)noexcept{
  Record r;r.gateSequence=e.gateSequence;r.scope=e.scope;r.kind=U32(kind);r.modeEnabled=enabled_;
  const auto used=kind==Kind::Tree?++tree_:kind==Kind::Sphere?++sphere_:++region_;
  const auto limit=kind==Kind::Tree?limits_.maxTree:kind==Kind::Sphere?limits_.maxSphere:limits_.maxRegion;
  r.budgetExceeded=used>limit;if(r.budgetExceeded){summary_.budgetExceeded=1;summary_.stopRequested=1;}
  // Budget overflow marks the owner incomplete, but does not silently change
  // the already latched policy partway through its natural traversal.
  if(!evidence(e,r)){++summary_.invalidEvidence;summary_.stopRequested=1;}return r;
 }
public:
 bool configure(Record*records,U32 capacity,Limits limits={})noexcept{
  if(!records||!capacity||!limits.maxTree||!limits.maxSphere||!limits.maxRegion||U64(limits.maxTree)+limits.maxSphere+limits.maxRegion>capacity)return false;
  records_=records;capacity_=capacity;limits_=limits;summary_={};active_=enabled_=queryAttached_=false;return true;
 }
 bool beginOwner(Scope s,const U32*engineA,const Eye*eyes,bool enabled)noexcept{
  if(active_||!records_||!baseScope(s)||!engineA||!eyes||!finiteRawCamera(engineA)||!eyeValid(eyes[0])||!eyeValid(eyes[1])){summary_.stopRequested=1;return false;}
  const U64 reserve=U64(limits_.maxTree)+limits_.maxSphere+limits_.maxRegion;
  if(reserve>capacity_-summary_.records){summary_.stopRequested=1;return false;}
  owner_=s;owner_.query=owner_.epoch=0;std::memcpy(a_,engineA,64);eyes_[0]=eyes[0];eyes_[1]=eyes[1];active_=true;enabled_=enabled;queryAttached_=false;tree_=sphere_=region_=0;hadSequence_=false;++summary_.owners;return true;
 }
 // Natural47F550 AFTER, before47F890/47F400. Query setup alone does not
 // traverse the tree. Generation may change at47F400: bind it at first gate.
 bool attachQuery(const Scope&s,const U32*queryBits)noexcept{
  if(!active_||!sameBase(owner_,s)||queryAttached_||!ptr(s.query)||!queryBits||!queryCameraSame(queryBits,a_)){summary_.stopRequested=1;return false;}
  owner_.query=s.query;owner_.epoch=0;queryAttached_=true;return true;
 }
 Record tree(const Evidence&e,U32 node,U32 originalKeep,U32 originalInside,const U32*boundsBits,bool boundsKnown)noexcept{
  auto r=initial(Kind::Tree,e);r.node=node;r.originalKeep=r.effectiveKeep=originalKeep;r.originalInside=r.effectiveInside=originalInside;
  ++summary_.treeCalls;if(e.callReturn!=0x47f496||!ptr(node)||(e.valid&128u)==0){r.scopeValid=0;r.reason=U32(Reason::WrongScope);++summary_.invalidEvidence;summary_.stopRequested=1;}
  if(!r.scopeValid)return r;if(!enabled_){r.reason=U32(Reason::Disabled);return r;}
  double b[6]{};bool known=boundsKnown&&boundsBits&&(e.valid&BoundsRead);if(known)for(unsigned k=0;k<6;++k)b[k]=asFloat(boundsBits[k]);
  bool l=false,right=false;const bool kl=known?boundsKept(eyes_[0],b,l):true,kr=known?boundsKept(eyes_[1],b,right):true;
  known=known&&l&&right;r.inputKnown=known;r.eyeMask=known?((kl?1:0)|(kr?2:0)):3;
  if(originalKeep){r.reason=U32(Reason::NativeKept);return r;}
  if(r.eyeMask){r.effectiveKeep=1;r.effectiveInside=0;r.mutationRequested=1;r.reason=U32(known?Reason::EyeUnion:Reason::UnknownNodeKeep);}else r.reason=U32(Reason::OutsideEyes);return r;
 }
 Record sphere(const Evidence&e,U32 object,U32 item,U32 originalEax,const U32*sphereBits)noexcept{
  auto r=initial(Kind::Sphere,e);r.object=object;r.item=item;r.originalEax=r.effectiveEax=originalEax;r.originalKeep=r.effectiveKeep=(originalEax&255)!=0;
  ++summary_.sphereCalls;if(e.callReturn!=0x47f97c||!ptr(object)||item>65535){r.scopeValid=0;r.reason=U32(Reason::WrongScope);++summary_.invalidEvidence;summary_.stopRequested=1;}
  if(!r.scopeValid)return r;if(!enabled_){r.reason=U32(Reason::Disabled);return r;}
  bool known=sphereBits&&(e.valid&SphereRead);double s[4]{};if(known)for(unsigned k=0;k<4;++k)s[k]=asFloat(sphereBits[k]);
  bool l=false,right=false;const bool kl=known?sphereKept(eyes_[0],s,l):true,kr=known?sphereKept(eyes_[1],s,right):true;known=known&&l&&right;r.inputKnown=known;r.eyeMask=known?((kl?1:0)|(kr?2:0)):3;
  if(r.originalKeep){r.reason=U32(Reason::NativeKept);return r;}
  if(!known){r.reason=U32(Reason::UnknownSpherePreserve);return r;}
  if(r.eyeMask){r.effectiveKeep=1;r.effectiveEax=(originalEax&0xffffff00u)|1u;r.mutationRequested=1;r.reason=U32(Reason::EyeUnion);}else r.reason=U32(Reason::OutsideEyes);return r;
 }
 Record region(const Evidence&e,U32 object,U32 item,U32 originalEax)noexcept{
  auto r=initial(Kind::Region,e);r.object=object;r.item=item;r.originalEax=r.effectiveEax=originalEax;r.originalKeep=r.effectiveKeep=(originalEax&255)==0;
  if(e.callReturn!=0x47f9ae||!ptr(object)||item>65535){r.scopeValid=0;r.reason=U32(Reason::WrongScope);++summary_.invalidEvidence;summary_.stopRequested=1;}
  r.reason=r.scopeValid?U32(Reason::RegionPreserved):r.reason;++summary_.regionCalls;return r;
 }
 void commit(Record r,Apply status)noexcept{
  r.applyStatus=U32(status);if(r.mutationRequested){if(status!=Apply::Applied){++summary_.applyFailures;summary_.stopRequested=1;}else if(r.kind==U32(Kind::Tree)){++summary_.treePromotions;if(r.reason==U32(Reason::UnknownNodeKeep))++summary_.unknownNodePromotions;}else if(r.kind==U32(Kind::Sphere))++summary_.spherePromotions;}
  else if(status==Apply::Applied){++summary_.applyFailures;summary_.stopRequested=1;}
  if(summary_.records<capacity_)records_[summary_.records++]=r;else{++summary_.dropped;summary_.stopRequested=1;}
 }
 bool endOwner(const Scope&s)noexcept{
  if(!active_||!sameBase(owner_,s)||(queryAttached_&&(s.query!=owner_.query||(owner_.epoch&&s.epoch!=owner_.epoch)))){++summary_.invalidEvidence;summary_.stopRequested=1;return false;}
  active_=enabled_=queryAttached_=false;++summary_.ownersClosed;return true;
 }
 Summary summary()const noexcept{auto s=summary_;s.complete=!active_&&s.owners&&!s.stopRequested&&!s.dropped&&!s.invalidEvidence&&!s.applyFailures&&!s.budgetExceeded&&s.owners==s.ownersClosed;return s;}
 bool active()const noexcept{return active_;}
};
} // namespace nfs5_eye_admission
