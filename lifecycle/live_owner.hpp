#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
// Owner lifetime only: no engine calls, payload reads, allocation or GPU work.
#include "../backend/include/live_protocol.hpp"
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <type_traits>
namespace nfs5_live_lifecycle {
using U32=std::uint32_t;using U64=std::uint64_t;
using Identity=nfs5_live::Identity;using Owner=nfs5_live::Owner;using Command=nfs5_live::Command;
constexpr U32 MainPhase=1,MirrorPhase=2,HudPhase=3,Slots=2,NoSlot=0xffffffffu;
constexpr float DiagnosticNear=.1f,DiagnosticFar=3000.f,DiagnosticEyeOffset=.032f;
enum class Quality:U32 {Empty=0,CompleteDiagnostic=1,PartialDiagnostic=2,Invalid=3};
enum class State:U32 {Empty=0,Recording=1,Ready=2,Consuming=3};
enum Reason:U64 {NestedMain=1ull,WrongThread=2ull,WrongIdentity=4ull,StaleOwner=8ull,CameraChanged=16ull,MissingQuery=32ull,WrongQuery=64ull,MissingEpoch=128ull,EpochChanged=256ull,Overflow=512ull,MissingEnd=1024ull,OriginalCallCount=2048ull,DuplicateDraw=4096ull,AfterReturn=8192ull,InvalidRig=16384ull,UnknownDraw=32768ull,BackendIncomplete=65536ull,ExcludedUnclosed=131072ull,InvalidDraw=262144ull};
enum UnknownReason:U32 {UnknownGeometry=1,UnknownMaterial=2,UnknownPose=4,UnknownTopology=8,UnknownEffects=16,UnknownSource=32,UnknownRetention=64};
#pragma pack(push,4)
struct Counts {
 U32 originalEntered=0,originalReturned=0,queryAttached=0,epochBound=0;
 U32 observedDraws=0,knownDraws=0,unknownDraws=0,rejectedDraws=0;
 U32 excludedMirrorDraws=0,excludedHudDraws=0,gateEvents=0,unknownReasonMask=0;
};
struct Token {U64 session=0,ownerSerial=0,generation=0;U32 slot=NoSlot,reserved=0;};
struct Seal {Owner owner{};Counts counts{};Token token{};U64 reasonBits=0;Quality quality=Quality::Empty;U32 xrSubmittable=0,xrPreviewSubmittable=0;};
struct DrawKey {U64 draw=0,program=0,producer=0,proof=0;U32 node=0,pass=0,known=0,unknownReason=0;};
struct Summary {U64 begun=0,sealed=0,complete=0,partial=0,invalid=0,queueFull=0,taken=0,released=0,orphanDraws=0,excludedDraws=0,foreignThreadCalls=0;};
#pragma pack(pop)
static_assert(std::is_trivially_copyable_v<Seal>&&std::is_standard_layout_v<Seal>);
inline bool ptr(U32 v)noexcept{return v>=0x10000u;}
inline float asFloat(U32 v)noexcept{float f;std::memcpy(&f,&v,4);return f;}
inline bool baseValid(const Identity&i)noexcept{return i.session&&i.ownerSerial&&i.thread&&i.phase==MainPhase&&ptr(i.context)&&ptr(i.eagl)&&ptr(i.view)&&ptr(i.matrixA);}
// gameFrame may legitimately repeat while paused or wrap. ownerSerial is the
// monotonic session identity; equality is required only inside one owner.
inline bool sameBase(const Identity&a,const Identity&b)noexcept{return a.session==b.session&&a.ownerSerial==b.ownerSerial&&a.gameFrame==b.gameFrame&&a.thread==b.thread&&a.phase==b.phase&&a.context==b.context&&a.eagl==b.eagl&&a.view==b.view&&a.matrixA==b.matrixA;}
inline bool sameFull(const Identity&a,const Identity&b)noexcept{return sameBase(a,b)&&a.query==b.query&&a.epoch==b.epoch;}
inline bool sameA(const U32*a,const U32*b)noexcept{return a&&b&&std::memcmp(a,b,64)==0;}
// A camera: a rotation (rows of length 1 at right angles) and a translation. The game's own cameras are rotations only to a
// few 1e-4: the race intro's fly-by camera has two rows 0.000251 off a right angle (desk, 2026-11-10), and as it moves that
// changes - with 0.0002 its renders were refused (shown on the 2D panel) on some flips and not on others, and the intro
// flickered between stereo and the panel in the headset. 0.01 still tells a camera from the game's other transforms (HUD and
// ortho ones scale by factors far from 1). The check only decides which renders go to the eyes; the eyes use the matrix as it
// is, as the flat game does. 0.01 is headroom, not an unseen size: it is about 0.57 degrees off a right angle, several pixels
// in the headset. The game's own error (0.000251, about 0.014 degrees) is under half a pixel.
inline bool rawCameraValid(const U32*a)noexcept{
 if(!a)return false;for(U32 k=0;k<16;++k)if(!std::isfinite(asFloat(a[k])))return false;
 if(asFloat(a[3])!=0||asFloat(a[7])!=0||asFloat(a[11])!=0||asFloat(a[15])!=1)return false;
 for(U32 i=0;i<3;++i)for(U32 j=0;j<3;++j){double d=0;for(U32 k=0;k<3;++k)d+=double(asFloat(a[i*4+k]))*asFloat(a[j*4+k]);if(std::fabs(d-(i==j?1:0))>.01)return false;}return true;
}
inline void multiply(const double*a,const double*b,double*out)noexcept{for(U32 r=0;r<4;++r)for(U32 c=0;c<4;++c){out[r*4+c]=0;for(U32 k=0;k<4;++k)out[r*4+c]+=a[r*4+k]*b[k*4+c];}}
inline bool eyeValid(const nfs5_live::Eye&e)noexcept{
 for(float v:e.eyeFromSource)if(!std::isfinite(v))return false;for(float v:e.clipFromEye)if(!std::isfinite(v))return false;
 const auto&m=e.eyeFromSource;if(m[12]!=0||m[13]!=0||m[14]!=0||m[15]!=1)return false;
 for(U32 r=0;r<3;++r)for(U32 s=0;s<3;++s){double d=0;for(U32 k=0;k<3;++k)d+=double(m[r*4+k])*m[s*4+k];if(std::fabs(d-(r==s?1:0))>.0002)return false;}
 const double determinant=double(m[0])*(double(m[5])*m[10]-double(m[6])*m[9])-double(m[1])*(double(m[4])*m[10]-double(m[6])*m[8])+double(m[2])*(double(m[4])*m[9]-double(m[5])*m[8]);if(std::fabs(determinant-1)>.0004)return false;
 const auto&p=e.clipFromEye;if(p[0]<=0||p[5]<=0||p[10]<=0||p[11]>=0||p[14]!=1||p[15]!=0)return false;
 if(!std::isfinite(e.nearZ)||!std::isfinite(e.farZ)||e.nearZ<=0||e.farZ<=e.nearZ)return false;
 const double scale=double(e.farZ)/(e.farZ-e.nearZ),offset=-double(e.nearZ)*e.farZ/(e.farZ-e.nearZ);if(std::fabs(p[10]-scale)>2e-6*(1+std::fabs(scale))||std::fabs(p[11]-offset)>2e-6*(1+std::fabs(offset)))return false;
 for(U32 k:{1u,3u,4u,7u,8u,9u,12u,13u})if(p[k]!=0)return false;return true;
}
// Runtime-produced metadata is attestation from NL_LocateOwner, not a claim
// that a configured game-unit/metre scale has been physically calibrated.
inline bool xrProofValid(const Owner&o)noexcept{
 constexpr U32 required=nfs5_live::FrameBegun|nfs5_live::ShouldRender|nfs5_live::OrientationValid|nfs5_live::PositionValid;
 constexpr U32 allowed=required|nfs5_live::Focused;
 return o.rigSource==2&&o.rigSerial&&o.xr.frameSerial==o.rigSerial&&o.xr.predictedDisplayTime>0&&o.xr.spaceGeneration&&o.xr.reserved==0&&(o.xr.flags&required)==required&&!(o.xr.flags&~allowed)&&o.physicalScaleKnown==0&&std::isfinite(o.worldUnitsPerMeter)&&o.worldUnitsPerMeter>0&&o.worldUnitsPerMeter<=1000000;
}
inline bool cameraSeed(const Identity&i,const U32*rawA,Owner&out)noexcept{
 if(!baseValid(i)||!rawCameraValid(rawA)||i.query||i.epoch)return false;out={};out.identity=i;out.known=nfs5_live::CameraKnown;std::memcpy(out.rawA,rawA,64);return true;
}
// Exact shared source-space diagnostic E/P. Native units, no physical IPD or XR
// runtime assertion. The raw A belongs to this natural owner, never a prior one.
inline bool diagnosticOwner(const Identity&identity,const U32*rawA,Owner&out)noexcept{
 if(!baseValid(identity)||!rawCameraValid(rawA))return false;out={};out.identity=identity;out.identity.query=out.identity.epoch=0;out.known=nfs5_live::CameraKnown|nfs5_live::Diagnostic;out.rigSerial=identity.ownerSerial;out.rigSource=1;std::memcpy(out.rawA,rawA,64);
 for(U32 eye=0;eye<2;++eye){auto&e=out.eyes[eye];for(U32 k=0;k<4;++k)e.eyeFromSource[k*4+k]=1;e.eyeFromSource[3]=eye?-DiagnosticEyeOffset:DiagnosticEyeOffset;
  const double l=eye?1.1:1.2,r=eye?1.2:1.1,n=DiagnosticNear,f=DiagnosticFar;auto&p=e.clipFromEye;p[0]=float(2/(l+r));p[2]=float((l-r)/(l+r));p[5]=1;p[10]=float(f/(f-n));p[11]=float(-n*f/(f-n));p[14]=1;e.nearZ=DiagnosticNear;e.farZ=DiagnosticFar;
 }return true;
}
inline bool queryCameraSame(const U32*q,const U32*a)noexcept{
 if(!q||!a)return false;for(U32 r=0;r<3;++r){const double sign=r==2?-1:1;for(U32 c=0;c<3;++c)if(double(asFloat(q[30+c*3+r]))!=sign*asFloat(a[c*4+r]))return false;if(double(asFloat(q[3+r]))!=sign*asFloat(a[12+r]))return false;}return true;
}
template<class AdmissionEye>bool unionEyes(const Owner&o,AdmissionEye*out)noexcept{
 if(!out||!rawCameraValid(o.rawA)||(o.rigSource==2&&!xrProofValid(o)))return false;double a[16]{};a[15]=1;for(U32 r=0;r<3;++r)for(U32 c=0;c<4;++c)a[r*4+c]=(r==2?-1.:1.)*asFloat(o.rawA[c*4+r]);
 for(U32 eye=0;eye<2;++eye){if(!eyeValid(o.eyes[eye]))return false;double e[16],p[16];for(U32 k=0;k<16;++k){e[k]=o.eyes[eye].eyeFromSource[k];p[k]=o.eyes[eye].clipFromEye[k];}out[eye]={};multiply(e,a,out[eye].worldToEye);multiply(p,out[eye].worldToEye,out[eye].clipFromWorld);out[eye].nearDistance=o.eyes[eye].nearZ;out[eye].farDistance=o.eyes[eye].farZ;}return true;
}
class Controller {
 struct Slot {State state=State::Empty;U64 generation=0,sealOrder=0,lastDraw=0;U32 excludedDepth=0,excludedPhases[8]{};Seal sealed{};DrawKey draws[nfs5_live::MaxCommands]{};};
 Slot slots_[Slots]{};U32 active_=NoSlot,thread_=0,maxDraws_=nfs5_live::MaxCommands;U64 session_=0,lastOwner_=0,sealCounter_=0,lastXRFrame_=0,lastXRSpace_=0;std::int64_t lastXRTime_=0;Summary summary_{};std::atomic<U32>foreignFault_{0};
 bool checkThread(U32 thread)noexcept{if(!thread_||thread!=thread_){foreignFault_.fetch_or(1,std::memory_order_release);return false;}if(foreignFault_.exchange(0,std::memory_order_acquire)){++summary_.foreignThreadCalls;invalidate(WrongThread);}return true;}
 void invalidate(U64 reason)noexcept{if(active_!=NoSlot)slots_[active_].sealed.reasonBits|=reason;}
 bool match(const Identity&i,bool full=false)noexcept{
  if(active_==NoSlot)return false;auto&s=slots_[active_].sealed;const bool ok=full?sameFull(s.owner.identity,i):sameBase(s.owner.identity,i);if(!ok)invalidate(WrongIdentity);return ok;
 }
 bool running(const Identity&i,U32 thread,bool full=false)noexcept{
  if(!checkThread(thread)||!match(i,full))return false;auto&s=slots_[active_].sealed;if(s.counts.originalEntered!=1||s.counts.originalReturned){invalidate(AfterReturn);return false;}return true;
 }
 bool recordDraw(const Identity&i,U64 draw,U64 program,U64 producer,U64 proof,U32 node,U32 pass,bool known,U32 unknown,U32 thread)noexcept{
  if(!checkThread(thread))return false;if(i.phase==MirrorPhase||i.phase==HudPhase){++summary_.excludedDraws;if(active_!=NoSlot){auto&c=slots_[active_].sealed.counts;if(i.phase==MirrorPhase)++c.excludedMirrorDraws;else ++c.excludedHudDraws;}return false;}
  if(active_==NoSlot){++summary_.orphanDraws;return false;}if(!running(i,thread,true))return false;auto&slot=slots_[active_];auto&s=slot.sealed;
  if(slot.excludedDepth){++summary_.excludedDraws;if(slot.excludedPhases[slot.excludedDepth-1]==MirrorPhase)++s.counts.excludedMirrorDraws;else ++s.counts.excludedHudDraws;return false;}
  if(!draw||draw<=slot.lastDraw){++s.counts.rejectedDraws;invalidate(DuplicateDraw);return false;}slot.lastDraw=draw;
  if(known&&(!s.counts.queryAttached||!s.counts.epochBound)){++s.counts.rejectedDraws;invalidate(!s.counts.queryAttached?MissingQuery:MissingEpoch);return false;}
  if(s.counts.observedDraws==maxDraws_){++s.counts.rejectedDraws;invalidate(Overflow);return false;}
  auto&key=slot.draws[s.counts.observedDraws++];key={draw,program,producer,proof,node,pass,U32(known),unknown};
  if(known)++s.counts.knownDraws;else{++s.counts.unknownDraws;s.counts.unknownReasonMask|=unknown;s.reasonBits|=UnknownDraw;}return true;
 }
 Seal close(bool missing)noexcept{
  if(active_==NoSlot)return {};auto&slot=slots_[active_];auto&s=slot.sealed;if(missing)s.reasonBits|=MissingEnd;if(slot.excludedDepth)s.reasonBits|=ExcludedUnclosed;
  const U64 hard=s.reasonBits&~U64(UnknownDraw);s.quality=hard?Quality::Invalid:s.counts.unknownDraws?Quality::PartialDiagnostic:Quality::CompleteDiagnostic;
  s.xrSubmittable=0; // Full scene completeness is not certified by this module.
  s.xrPreviewSubmittable=s.quality!=Quality::Invalid&&s.counts.knownDraws&&xrProofValid(s.owner);
  s.owner.unknownCommands=s.counts.unknownDraws;if(s.quality==Quality::PartialDiagnostic)s.owner.known|=nfs5_live::Partial;
  if(s.quality!=Quality::Invalid)s.owner.known|=nfs5_live::Closed;slot.state=State::Ready;slot.sealOrder=++sealCounter_;active_=NoSlot;++summary_.sealed;if(s.quality==Quality::Invalid)++summary_.invalid;else if(s.quality==Quality::PartialDiagnostic)++summary_.partial;else ++summary_.complete;return s;
 }
public:
 bool configure(U64 session,U32 thread,U32 maxDraws=nfs5_live::MaxCommands)noexcept{
  if(!session||!thread||!maxDraws||maxDraws>nfs5_live::MaxCommands||active_!=NoSlot)return false;for(const auto&s:slots_)if(s.state!=State::Empty)return false;session_=session;thread_=thread;maxDraws_=maxDraws;lastOwner_=sealCounter_=lastXRFrame_=lastXRSpace_=0;lastXRTime_=0;summary_={};foreignFault_.store(0);return true;
 }
 bool beginMain(const Owner&owner)noexcept{
  if(!checkThread(owner.identity.thread))return false;if(active_!=NoSlot){invalidate(NestedMain|MissingEnd);return false;}
  const U32 beginKnown=nfs5_live::CameraKnown|(owner.rigSource==1?nfs5_live::Diagnostic:nfs5_live::XRLocated);const nfs5_live::XRFrameProof emptyXR{};
  const bool diagnostic=owner.rigSource==1&&owner.rigSerial==owner.identity.ownerSerial&&!owner.physicalScaleKnown&&owner.worldUnitsPerMeter==0&&!std::memcmp(&owner.xr,&emptyXR,sizeof emptyXR);
  const bool runtime=xrProofValid(owner)&&owner.xr.frameSerial>lastXRFrame_&&owner.xr.predictedDisplayTime>lastXRTime_&&owner.xr.spaceGeneration>=lastXRSpace_;
  const bool rig=diagnostic||runtime;
  if(owner.version!=nfs5_live::Version||owner.bytes!=sizeof(Owner)||owner.reserved||owner.identity.session!=session_||!baseValid(owner.identity)||owner.known!=beginKnown||owner.identity.query||owner.identity.epoch||owner.unknownCommands||!rig||!rawCameraValid(owner.rawA)||!eyeValid(owner.eyes[0])||!eyeValid(owner.eyes[1]))return false;
  if(owner.identity.ownerSerial<=lastOwner_)return false;U32 free=NoSlot;for(U32 k=0;k<Slots;++k)if(slots_[k].state==State::Empty){free=k;break;}if(free==NoSlot){++summary_.queueFull;return false;}
  auto&s=slots_[free];++s.generation;s.state=State::Recording;s.lastDraw=0;s.excludedDepth=0;s.sealed={};s.sealed.owner=owner;s.sealed.token={session_,owner.identity.ownerSerial,s.generation,free,0};active_=free;lastOwner_=owner.identity.ownerSerial;if(runtime){lastXRFrame_=owner.xr.frameSerial;lastXRTime_=owner.xr.predictedDisplayTime;lastXRSpace_=owner.xr.spaceGeneration;}++summary_.begun;return true;
 }
 bool originalEntered(const Identity&i,U32 thread)noexcept{if(!checkThread(thread)||!match(i))return false;auto&c=slots_[active_].sealed.counts;if(c.originalEntered||c.originalReturned){invalidate(OriginalCallCount);return false;}c.originalEntered=1;return true;}
 bool attachQuery(const Identity&i,const U32*queryBits,U32 thread)noexcept{
  if(!running(i,thread))return false;auto&s=slots_[active_].sealed;if(s.counts.queryAttached||!ptr(i.query)||i.epoch||!queryCameraSame(queryBits,s.owner.rawA)){invalidate(WrongQuery);return false;}s.owner.identity.query=i.query;s.owner.known|=nfs5_live::QueryKnown;s.counts.queryAttached=1;return true;
 }
 bool bindEpoch(const Identity&i,const U32*rawA,U32 thread)noexcept{
  if(!running(i,thread))return false;auto&s=slots_[active_].sealed;if(!s.counts.queryAttached||i.query!=s.owner.identity.query){invalidate(WrongQuery);return false;}if(!sameA(rawA,s.owner.rawA)){invalidate(CameraChanged);return false;}if(!i.epoch){invalidate(MissingEpoch);return false;}if(s.counts.epochBound&&i.epoch!=s.owner.identity.epoch){invalidate(EpochChanged);return false;}s.owner.identity.epoch=i.epoch;s.owner.known|=nfs5_live::EpochKnown;s.counts.epochBound=1;++s.counts.gateEvents;return true;
 }
 bool appendKnown(const Command&c,bool materialKnown,U32 thread)noexcept{
  if(!checkThread(thread))return false;if(c.owner.phase==MirrorPhase||c.owner.phase==HudPhase)return recordDraw(c.owner,c.drawEvidence,0,0,0,0,0,false,0,thread);
  const bool known=materialKnown&&c.version==nfs5_live::Version&&c.bytes==sizeof(Command)&&c.programSerial&&c.producerSerial&&c.tableProofId&&c.attributeNode&&c.verticesAddress&&c.indicesAddress&&c.vertexCount&&c.vertexCount<=nfs5_live::MaxVertices&&c.indexCount&&c.indexCount<=nfs5_live::MaxIndices;
  if(!known)return appendUnknown(c.owner,c.drawEvidence,materialKnown?UnknownSource:UnknownMaterial,thread);
  if(active_!=NoSlot&&slots_[active_].excludedDepth)return recordDraw(c.owner,c.drawEvidence,c.programSerial,c.producerSerial,c.tableProofId,c.attributeNode,c.passOrdinal,true,0,thread);
  if(active_!=NoSlot&&!sameA(c.rawA,slots_[active_].sealed.owner.rawA)){invalidate(CameraChanged);return false;}
  return recordDraw(c.owner,c.drawEvidence,c.programSerial,c.producerSerial,c.tableProofId,c.attributeNode,c.passOrdinal,true,0,thread);
 }
 bool appendUnknown(const Identity&i,U64 draw,U32 reason,U32 thread)noexcept{return recordDraw(i,draw,0,0,0,0,0,false,reason?reason:UnknownSource,thread);}
 bool originalReturned(const Identity&i,const U32*rawA,U32 thread)noexcept{
  if(!checkThread(thread)||!match(i,true))return false;auto&s=slots_[active_].sealed;if(s.counts.originalEntered!=1||s.counts.originalReturned){invalidate(OriginalCallCount);return false;}if(!sameA(rawA,s.owner.rawA))invalidate(CameraChanged);s.counts.originalReturned=1;return s.reasonBits==0||s.reasonBits==UnknownDraw;
 }
 Seal endMain(const Identity&i,const U32*rawA,bool backendComplete,U32 thread)noexcept{
  if(!checkThread(thread)||active_==NoSlot)return {};auto&s=slots_[active_].sealed;if(!sameFull(s.owner.identity,i))invalidate(WrongIdentity);if(!sameA(rawA,s.owner.rawA))invalidate(CameraChanged);if(s.counts.originalEntered!=1||s.counts.originalReturned!=1)invalidate(OriginalCallCount);if(!s.counts.queryAttached)invalidate(MissingQuery);if(!s.counts.epochBound)invalidate(MissingEpoch);if(!backendComplete)invalidate(BackendIncomplete);return close(false);
 }
 Seal missingEnd(U32 thread)noexcept{if(!checkThread(thread))return {};return close(true);}
 bool enterExcluded(U32 phase,U32 thread)noexcept{if(!checkThread(thread)||active_==NoSlot||(phase!=MirrorPhase&&phase!=HudPhase))return false;auto&s=slots_[active_];if(s.excludedDepth==8){invalidate(ExcludedUnclosed);return false;}s.excludedPhases[s.excludedDepth++]=phase;return true;}
 bool leaveExcluded(U32 thread)noexcept{if(!checkThread(thread)||active_==NoSlot)return false;auto&s=slots_[active_];if(!s.excludedDepth){invalidate(ExcludedUnclosed);return false;}--s.excludedDepth;return true;}
 bool takeReady(U32 thread,Seal&out)noexcept{
  if(!checkThread(thread))return false;U32 pick=NoSlot;for(U32 k=0;k<Slots;++k)if(slots_[k].state==State::Ready&&(pick==NoSlot||slots_[k].sealOrder<slots_[pick].sealOrder))pick=k;if(pick==NoSlot)return false;slots_[pick].state=State::Consuming;out=slots_[pick].sealed;++summary_.taken;return true;
 }
 bool release(const Token&t,U32 thread)noexcept{
  if(!checkThread(thread)||t.slot>=Slots)return false;auto&s=slots_[t.slot];if(s.state!=State::Consuming||s.sealed.token.session!=t.session||s.sealed.token.ownerSerial!=t.ownerSerial||s.generation!=t.generation||t.reserved)return false;s.state=State::Empty;++summary_.released;return true;
 }
 bool active()const noexcept{return active_!=NoSlot;}
 bool excluded()const noexcept{return active_!=NoSlot&&slots_[active_].excludedDepth!=0;}
 bool acceptingMain()const noexcept{if(active_==NoSlot||foreignFault_.load(std::memory_order_acquire))return false;const auto&s=slots_[active_];return !s.excludedDepth&&s.sealed.counts.originalEntered==1&&!s.sealed.counts.originalReturned&&!(s.sealed.reasonBits&~U64(UnknownDraw));}
 const Seal* current()const noexcept{return active_==NoSlot?nullptr:&slots_[active_].sealed;}
 Summary summary()const noexcept{return summary_;}
};
}
