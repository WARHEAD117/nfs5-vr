// SPDX-License-Identifier: GPL-3.0-or-later
// Lab-only observation. Every original program and node executes exactly once.
#include "lab_guard.hpp"
#ifdef near
#undef near
#endif
#include "call_thunks.h"
#include "source_camera.hpp"
#include "format.hpp"
#include "integration_wire.hpp"
#include "patch_transaction.hpp"
#include "../visibility/gate_recorder.hpp"
#include "precision_reference.hpp"
#include "resource_capture.hpp"
#include "world_capture.hpp"
#include "timing_capture.hpp"
#include "eye_capture.hpp"
#include "zero_capture.hpp"
#include "producer_capture.hpp"
#include "../../admission/region_capture.hpp"
#include <new>
#include <array>
#include <cstring>
#ifdef near
#undef near
#endif
using namespace material_capture;
using Flip=void(__stdcall*)();
using SetSource=void(__stdcall*)(std::uint64_t,std::uint32_t);
using CaptureToggle=void(__stdcall*)(std::uint32_t);
using SetEvidence=void(__stdcall*)(std::uint64_t);
static void __stdcall hookFlip();
static Flip originalFlip=nullptr;static SetSource setSource=nullptr;static CaptureToggle setCapture=nullptr;
static SetEvidence setEvidence=nullptr;
static nfw_backend::Observe observeCPU=nullptr;static nfw_backend::QueryTexture queryTexture=nullptr;
static nfw_backend::RetainTexture retainTexture=nullptr;
struct Identity {std::uint32_t program=0,context=0,eagl=0,frame=0,vertexCount=0,programReturn=0;};
static Identity sourceIdentity{};
static std::uint64_t currentEvidence=0,nextEvidence=0;
static integration_capture::Draw*draws=nullptr;static unsigned drawCount=0,drawDropped=0;
static integration_capture::LinkRecord*linkRecords=nullptr;static unsigned linkCount=0,linkDropped=0;
static nfi_link::State<> linkState;
static std::uint64_t nextMain=0,captureId=0;static nfi_link::Pass currentPass{};
static bool linkRead(void*u,std::uint32_t p,void*out,std::size_t n)noexcept{return indexed_lab::read(u,p,out,n);}
static nfi_link::Reader linkReader{nullptr,linkRead};
constexpr unsigned HookCount=21,VtableCount=6,CallCount=15;
struct CallSite {std::uint32_t call,target;};
static constexpr CallSite callSites[CallCount]={{0x466956,0x466db0},{0x466971,0x466db0},{0x466a26,0x466db0},{0x466a41,0x466db0},{0x466af6,0x466db0},{0x466b11,0x466db0},{0x466bc6,0x466db0},{0x466be1,0x466db0},{0x468c7f,0x468ae0},{0x468e04,0x468ae0},{0x47fb6f,0x47f550},{0x47f42e,0x47c2c0},{0x47f491,0x47f310},{0x47f977,0x539480},{0x47f9a9,0x488b50}};
constexpr unsigned ZeroCount=8,CodeCount=CallCount+ZeroCount+1;
static visibility_patch::Patch codePatches[CodeCount]{};
static unsigned char*zeroStubs=nullptr;static volatile std::uint32_t warmEnabled=0,warmContext=0;static std::uint32_t warmCounters[ZeroCount]{};
static zero_capture::Recorder zeroRecorder;static zero_capture::Record*zeroRecords=nullptr;static visibility_patch::Result codeResult;
static volatile std::uint32_t producerEnabled=0,producerContext=0,producerNode=0,producerProgram=0;
static std::uint32_t producerCounter=0;static unsigned char*producerStub=nullptr;
static producer_capture::Recorder producerRecorder;static producer_capture::Record*producerRecords=nullptr;
static nfs5_region_capture::Recorder regionRecorder;static nfs5_region_capture::Record*regionRecords=nullptr;
static bool codeOwned=false,criticalPatch=false,flipRestored=false,detachConfirmed=false;static HANDLE emergency=INVALID_HANDLE_VALUE;static DWORD authorizedPid=0;
static unsigned char *buffer=nullptr,*thunks=nullptr;
static DWORD ownerThread=0;static bool installed=false,stopped=false,armed=false,pendingStop=false;
static unsigned depth=0,records=0,flips=0,armFlip=0,frameCount=0,rejected=0,readFailures=0,dropped=0;
static unsigned rejectionKinds[7]{};
static std::uint32_t frames[3]{};static std::uint64_t usedBytes=0,flushedBytes=0,nextSerial=0,currentSerial=0,programCalls=0,attributeCalls=0;
static std::uint32_t currentAttribute=0;static HANDLE output=INVALID_HANDLE_VALUE;static Footer footer;
static const char*reason="waiting for renderer";
static constexpr wchar_t Root[]=L"D:\\NFS5-Eye-Submission-20261021\\candidate_v2\\capture\\capture_actual\\";
static constexpr wchar_t Enable[]=L"E:\\NFS5-DX11-VR-Lab\\NFS5-DX11-Desktop\\native_material.enabled";
static constexpr wchar_t Arm[]=L"E:\\NFS5-DX11-VR-Lab\\NFS5-DX11-Desktop\\native_material.arm";
struct Hook {std::uint32_t slot,method,vtable;bool owned=false;};
static Hook hooks[]={{0x5b3c98,0x53f1b0,0x5b3c94},{0x5b3900,0x449390,0x5b3900},{0x5bbc60,0x53f620,0x5bbc60},{0x5bbca8,0x53f7a0,0x5bbca8},{0x5b3cf4,0x450de0,0x5b3cf0},{0x5b3cf8,0x450ca0,0x5b3cf0}};
struct Active {unsigned tag;std::uint32_t ret,node,primary,secondary,offset;std::uint64_t previousSerial;std::uint32_t previousAttribute;bool captured;std::uint64_t previousEvidence;Identity previousIdentity;unsigned drawIndex;nfi_link::Token linkToken{};unsigned mainRecord=UINT32_MAX;bool passStarted=false;unsigned gateToken=nfs5_gate::NoEvent;unsigned oracleIndex=UINT32_MAX;unsigned customIndex=UINT32_MAX;unsigned callbackIndex=UINT32_MAX;unsigned timingSubmit=UINT32_MAX,timingPrimitive=UINT32_MAX,zeroIndex=UINT32_MAX;std::uint32_t previousWarm=0,previousWarmContext=0;unsigned producerIndex=UINT32_MAX;std::uint32_t previousProducer=0,previousProducerContext=0,previousProducerNode=0,previousProducerProgram=0;};
static Active active[48]{};
static nfs5_gate::Recorder gateRecorder;
static nfs5_gate::Event*gateEvents=nullptr;
static precision_capture::Record*precisionRecords=nullptr;
static nfs5_gate::Owner gateOwner{};
static SceneSnapshot gateCamera{};
static resource_capture::Recorder resourceRecorder;
static unsigned char*resourceArena=nullptr;
static world_capture::Recorder worldRecorder;static unsigned char*worldArena=nullptr;static unsigned worldResourceCursor=0;
static eye_capture::Recorder eyeRecorder;static nfs5_eye_admission::Record*eyeRecords=nullptr;
static timing_capture::Recorder timingRecorder;static unsigned char*timingArena=nullptr;
static constexpr unsigned TimingArenaBytes=64u*1024u*1024u;
static constexpr unsigned WorldArenaBytes=128u*1024u*1024u;
static constexpr unsigned ResourceArenaBytes=192u*1024u*1024u;
static nfs5_commands::Alias commandAliases[3];
static nfs5_catalog::Scope resourceScope(){return {gateOwner.pass,gateOwner.frame,gateOwner.thread,gateOwner.view,gateOwner.eagl,gateOwner.matrix,gateOwner.phase};}
static nfs5_eye_admission::Scope eyeScope(){return {captureId,gateOwner.pass,gateOwner.frame,gateOwner.thread,gateOwner.phase,gateOwner.view,gateOwner.eagl,gateOwner.matrix,gateRecorder.currentQuery(),indexed_lab::word(0x628c4c)};}
static nfs5_timing::Request timingRequest(nfs5_timing::Phase phase,unsigned object,unsigned item,unsigned ret){
 nfs5_timing::Request r;r.phase=phase;r.originalReturn=ret;auto&i=r.identity;
 i.captureId=captureId;i.ownerPass=gateOwner.pass;i.frame=gateOwner.frame;i.thread=gateOwner.thread;i.viewKind=gateOwner.phase;
 i.view=gateOwner.view;i.eagl=gateOwner.eagl;i.matrix=gateOwner.matrix;i.query=gateRecorder.currentQuery();
 i.epoch=indexed_lab::word(0x628c4c);i.object=object;i.item=item;return r;
}
static unsigned activeOracle(){for(unsigned i=depth;i>0;--i)if(active[i-1].tag==0&&active[i-1].oracleIndex!=UINT32_MAX)return active[i-1].oracleIndex;return UINT32_MAX;}
static bool sameMainCamera(const SceneSnapshot&,const SceneSnapshot&);
static bool gateCameraStable(){
 if(!nfs5_gate::valid(gateOwner))return false;
 SceneSnapshot now{};
 return sceneSnapshotRead(vrdiag::readCurrent,nullptr,0,SCENE_PRE_QUEUE_DRAIN,&now)&&
  sameMainCamera(gateCamera,now)&&now.owner==gateCamera.owner;
}
static nfs5_gate::Saved gateSaved(const NativeSavedFrame&f){nfs5_gate::Saved out;static_assert(sizeof(out)==sizeof(f));std::memcpy(&out,&f,sizeof(out));return out;}
static material_contract::Alias aliases[3];
static depth_capture::MethodAlias depthAliases[3];
static integration_capture::LinkRecord*newLink(unsigned kind,std::uint64_t serial=0){
 if(!linkRecords)return nullptr;if(linkCount==integration_capture::MaxLinks){linkDropped++;pendingStop=true;return nullptr;}
 auto*r=new(linkRecords+linkCount++)integration_capture::LinkRecord;r->kind=kind;r->serial=serial;r->mainSerial=currentPass.mainSerial;r->frame=currentPass.frame;r->thread=ownerThread;return r;
}
static bool sameMainCamera(const SceneSnapshot&a,const SceneSnapshot&b){return a.coherent&&b.coherent&&a.frame_before==b.frame_before&&a.view==b.view&&a.eagl==b.eagl&&a.matrix==b.matrix&&a.view_mode==b.view_mode&&a.mirror_flag==b.mirror_flag&&!std::memcmp(a.matrix_bits,b.matrix_bits,64)&&!std::memcmp(a.projection_bits,b.projection_bits,64)&&!std::memcmp(a.viewport_bits,b.viewport_bits,16);}
// 53F1B0 initializes counts/topology in the existing context; it does not
// replace ContextGlobal. Preserve that natural program's owner for direct and
// indexed command formats alike. No producer output is inferred at this edge.
static void programOwnerIdentity(const NativeSavedFrame&f){
 if(f.ret!=0x450cfe||!currentPass.valid()||!nfs5_gate::valid(gateOwner)||
    f.args[1]<1||f.args[1]>4||!f.args[2]||f.args[2]>65536||!gateCameraStable())return;
 std::uint32_t context=0,eagl=0,again=0;
 if(!linkRead(nullptr,depth_capture::ContextGlobal,&context,4)||!depth_capture::pointer(context)||
    !linkRead(nullptr,context,&eagl,4)||eagl!=gateOwner.eagl||
    !linkRead(nullptr,depth_capture::ContextGlobal,&again,4)||again!=context)return;
 sourceIdentity.context=context;sourceIdentity.eagl=eagl;
 sourceIdentity.frame=gateOwner.frame;sourceIdentity.vertexCount=f.args[2];
}
static void patchFailFast(){
 criticalPatch=true;
 if(emergency!=INVALID_HANDLE_VALUE){DWORD n=0;WriteFile(emergency,&codeResult,sizeof(codeResult),&n,nullptr);FlushFileBuffers(emergency);}
 if(authorizedPid&&GetCurrentProcessId()==authorizedPid)TerminateProcess(GetCurrentProcess(),0xe0000063);for(;;)Sleep(1000);
}
static bool codeTransaction(bool uninstall){
 visibility_patch::Patch changes[CodeCount];std::memcpy(changes,codePatches,sizeof(changes));
 if(uninstall)for(auto&p:changes){unsigned char old[5];std::memcpy(old,p.from,5);std::memcpy(p.from,p.to,5);std::memcpy(p.to,old,5);}
 visibility_patch::Range ranges[]{{reinterpret_cast<std::uintptr_t>(thunks),HookCount*256},{reinterpret_cast<std::uintptr_t>(zeroStubs),ZeroCount*256},{reinterpret_cast<std::uintptr_t>(producerStub),256}};
 codeResult=visibility_patch::apply(changes,CodeCount,ranges,3);
 if(visibility_patch::requiresFailFast(codeResult))patchFailFast();
 if(codeResult.status==visibility_patch::Status::Ok){codeOwned=!uninstall;return true;}
 return false;
}
static void vertexReference(const depth_capture::DepthSnapshot&s,unsigned phase,integration_capture::VertexReference&out){
 out.context=s.context;out.sourceCount=sourceIdentity.vertexCount;out.phase=phase;
 if(!s.complete||!s.coherent||!(s.contextFlags&0x20000u)||!out.sourceCount||out.sourceCount>252||!sourceIdentity.context||s.context!=sourceIdentity.context)return;
 out.bytes=out.sourceCount*32;
 if(std::uint64_t(s.context)+0x434+out.bytes>UINT32_MAX)return;
 out.valid=indexed_lab::read(nullptr,s.context+0x434,out.data,out.bytes)?1:0;
}
static void status(){
 wchar_t path[MAX_PATH];std::swprintf(path,MAX_PATH,L"%lsstatus.json",Root);FILE*f=_wfopen(path,L"w");if(!f)return;
 std::fprintf(f,"{\"pid\":%lu,\"thread\":%lu,\"installed\":%s,\"stopped\":%s,\"armed\":%s,\"records\":%u,\"frames\":%u,\"bytes\":%llu,\"rejected\":%u,\"rejection_kinds\":[%u,%u,%u,%u,%u,%u,%u],\"read_failures\":%u,\"dropped\":%u,\"depth\":%u,\"program_calls\":%llu,\"attribute_calls\":%llu,\"reason\":\"%s\"}\n",GetCurrentProcessId(),ownerThread,installed?"true":"false",stopped?"true":"false",armed?"true":"false",records,frameCount,(unsigned long long)usedBytes,rejected,rejectionKinds[0],rejectionKinds[1],rejectionKinds[2],rejectionKinds[3],rejectionKinds[4],rejectionKinds[5],rejectionKinds[6],readFailures,dropped,depth,(unsigned long long)programCalls,(unsigned long long)attributeCalls,reason);std::fclose(f);
 std::swprintf(path,MAX_PATH,L"%lsintegration_status.json",Root);f=_wfopen(path,L"w");if(f){unsigned owned=0;for(const auto&h:hooks)owned+=h.owned;std::fprintf(f,"{\"pid\":%lu,\"source_records\":%u,\"draws\":%u,\"draw_dropped\":%u,\"links\":%u,\"link_dropped\":%u,\"depth\":%u,\"code_owned\":%s,\"vtable_owned\":%u,\"patch_status\":%u,\"byte_state\":%u,\"threads_resumed\":%s,\"desired_bytes_remain\":%u,\"critical\":%s}\n",GetCurrentProcessId(),records,drawCount,drawDropped,linkCount,linkDropped,depth,codeOwned?"true":"false",owned,unsigned(codeResult.status),unsigned(codeResult.byteState),codeResult.threadsResumed?"true":"false",codeResult.desiredRemain,criticalPatch?"true":"false");std::fclose(f);}
 if(resourceArena){const auto h=resourceRecorder.summary();std::swprintf(path,MAX_PATH,L"%lsresource_status.json",Root);f=_wfopen(path,L"w");if(f){std::fprintf(f,"{\"pid\":%lu,\"configured\":%u,\"catalog_attempted\":%u,\"candidates\":%u,\"programs\":%u,\"oracles\":%u,\"unknown_candidates\":%u,\"unknown_programs\":%u,\"source_failures\":%u,\"partial\":%u,\"pending_oracles\":%u,\"arena_bytes\":%u,\"fixed_arena_bytes\":%u}\n",GetCurrentProcessId(),h.configured,h.catalogAttempted,h.candidates,h.programs,h.oracles,h.unknownCandidates,h.unknownPrograms,h.sourceFailures,h.partial,h.pendingOracles,h.arenaBytes,h.fixedArenaBytes);std::fclose(f);}}
}
static bool acceptFrame(std::uint32_t f){for(unsigned i=0;i<frameCount;i++)if(frames[i]==f)return true;if(frameCount==3){pendingStop=true;return false;}frames[frameCount++]=f;return true;}
static bool payloads(const material_contract::Snapshot&s,Payload*out){
 bool ok=true;for(unsigned i=0;i<s.sourceCount;i++){const auto&v=s.sources[i];if(!v.bytes||v.bytes>MaxBytes-usedBytes){ok=false;pendingStop=true;break;}out[i].offset=static_cast<std::uint32_t>(usedBytes);out[i].bytes=v.bytes;out[i].valid=indexed_lab::read(nullptr,v.pointer,buffer+usedBytes,v.bytes)?1:0;if(!out[i].valid){ok=false;readFailures++;}usedBytes+=v.bytes;}return ok;
}
static bool captureBefore(Active&a){
 SceneSnapshot scene{};if(!sceneSnapshotRead(vrdiag::readCurrent,nullptr,0,SCENE_PRE_QUEUE_DRAIN,&scene)||!scene.coherent){rejected++;rejectionKinds[0]++;return false;}
 nfs5_source::SourceCamera camera;auto pass=nfs5_source::classifySource(scene,scene,{1920,1080},camera);
 if(pass!=nfs5_source::PassKind::PerspectiveRigidMain&&pass!=nfs5_source::PassKind::PerspectiveRigidMirror){rejected++;rejectionKinds[1]++;return false;}
 material_contract::Snapshot s{};bool read=material_contract::readProgram(indexed_lab::read,nullptr,a.node,a.primary,a.secondary,s,aliases,3);
 if(!read||!s.complete||!s.coherent||!s.knownProgram||s.positions.eagl!=scene.eagl||s.positions.program!=sourceIdentity.program){rejected++;rejectionKinds[!read?2:!s.complete?3:!s.coherent?4:!s.knownProgram?5:6]++;return false;}
 if(!acceptFrame(scene.frame_before))return false;
 if(records>=MaxRecords||sizeof(Record)>MaxBytes-usedBytes){pendingStop=true;dropped++;return false;}
 a.offset=static_cast<std::uint32_t>(usedBytes);usedBytes+=sizeof(Record);auto*r=new(buffer+a.offset)Record;
 r->programSerial=currentSerial;r->sequence=records;r->frame=scene.frame_before;r->flip=flips;r->thread=ownerThread;r->node=a.node;r->before=s;r->sceneBefore=scene;r->valid=1;
 sourceIdentity={s.positions.program,s.positions.context,s.positions.eagl,scene.frame_before,s.positions.vertexCount,sourceIdentity.programReturn};
 footer.offsets[records++]=a.offset;if(payloads(s,r->pre))r->valid|=2;return true;
}
static void __cdecl before(unsigned tag,NativeSavedFrame*f){
 vrdiag::KeepLastError keep;if(stopped||!armed||(pendingStop&&!eyeRecorder.active())||GetCurrentThreadId()!=ownerThread||tag>=HookCount)return;
 if(tag>=VtableCount&&f->ret!=callSites[tag-VtableCount].call+5)return;
 if(depth>=std::size(active)){pendingStop=true;dropped++;reason="scope depth limit";return;}
 Active&a=active[depth++];a={tag,f->ret,f->ecx,f->args[0],tag<VtableCount?f->args[1]:0,0,currentSerial,currentAttribute,false,currentEvidence,sourceIdentity,UINT32_MAX};
 a.previousWarm=warmEnabled;a.previousWarmContext=warmContext;warmEnabled=0;warmContext=0;
 a.previousProducer=producerEnabled;a.previousProducerContext=producerContext;a.previousProducerNode=producerNode;a.previousProducerProgram=producerProgram;
 producerEnabled=0;producerContext=0;producerNode=0;producerProgram=0;
 if(tag==14||tag==15){
  if(currentPass.valid()){pendingStop=true;reason="nested main owner unsupported";}
  else{SceneSnapshot scene{};sceneSnapshotRead(vrdiag::readCurrent,nullptr,f->args[0],tag==14?SCENE_MAIN_READY:SCENE_MIRROR_READY,&scene);
   const bool kind=tag==14?(scene.view_mode==2&&!(scene.mirror_flag&0x10)):(scene.view_mode==1&&(scene.mirror_flag&0x10));
   const bool known=scene.coherent&&scene.frame_before&&kind&&scene.view==f->args[0];
   currentPass={captureId,known?++nextMain:0,ownerThread,scene.frame_before};a.passStarted=known&&linkState.beginPass(currentPass);
   if(a.passStarted){gateOwner={currentPass.mainSerial,tag==14?nfs5_gate::MainPhase:nfs5_gate::MirrorPhase,currentPass.frame,ownerThread,scene.view,scene.eagl,scene.matrix};gateCamera=scene;if(!gateRecorder.beginOwner(gateOwner)){pendingStop=true;reason="visibility owner begin failed";}if(gateOwner.phase==nfs5_gate::MainPhase&&!eyeRecorder.begin(eyeScope(),scene.matrix_bits)){pendingStop=true;reason="eye union owner plan rejected";}}
   if(auto*r=newLink(1,currentPass.mainSerial)){a.mainRecord=linkCount-1;r->scene=scene;r->valid=a.passStarted;}
  }
  currentSerial=0;currentAttribute=0;sourceIdentity={};currentEvidence=0;
 }else if(tag==4){a.linkToken=linkState.beginSubmit(f->ecx,f->args,f->ret,linkReader);const auto s=linkState.currentSubmit();if(auto*r=newLink(3,s.serial)){r->object=s.object;r->item=s.item;r->payload.sortKey=s.distanceBits;r->returnAddress=s.returnAddress;r->valid=s.eligible;}if(nfs5_gate::valid(gateOwner))a.gateToken=gateRecorder.begin(nfs5_gate::Kind::Submit,gateSaved(*f),gateOwner,gateCameraStable(),s.serial);}
 else if(tag==5){a.linkToken=linkState.beginDraw(f->ecx,f->args,f->ret,linkReader);a.callbackIndex=worldRecorder.callbackBefore(linkRead,nullptr,resourceScope(),a.linkToken.serial,a.node,a.primary,a.ret);currentSerial=0;currentAttribute=0;sourceIdentity={};currentEvidence=0;}
 else if(tag>=6&&tag<14){a.linkToken=linkState.beginAllocation(callSites[tag-6].call,f->args[0],linkReader);}
 else if(tag>=16&&tag<21&&nfs5_gate::valid(gateOwner)){a.gateToken=gateRecorder.begin(static_cast<nfs5_gate::Kind>(tag-15),gateSaved(*f),gateOwner,gateCameraStable());if(gateRecorder.dropped()){pendingStop=true;reason="visibility event budget or owner failure";}}
 if(tag==19&&resourceArena&&a.gateToken!=nfs5_gate::NoEvent&&gateOwner.phase==nfs5_gate::MainPhase&&gateCameraStable()){
  const auto&e=gateEvents[a.gateToken];
  regionRecorder.captureFirst(linkRead,nullptr,eyeScope(),e.sequence);
  resourceRecorder.captureSphere(resourceScope(),gateRecorder.currentQuery(),a.gateToken,e.object,e.item);
 }
 if(tag==4&&a.gateToken!=nfs5_gate::NoEvent){auto r=timingRequest(nfs5_timing::Phase::SubmitBefore,a.node,a.primary,a.ret);r.identity.submitSerial=a.linkToken.serial;r.identity.gateSequence=a.gateToken;r.distanceBits=f->args[1];a.timingSubmit=timingRecorder.submitBefore(linkRead,nullptr,r,f);}
 if(tag==0){programCalls++;currentSerial=++nextSerial;currentAttribute=0;sourceIdentity={f->ecx,0,0,0,0,f->ret};programOwnerIdentity(*f);currentEvidence=0;
  if(resourceArena&&f->ret==0x450cfe&&currentPass.valid()&&nfs5_gate::valid(gateOwner)){
   const auto link=linkState.currentLink(f->ecx,linkReader);
   if(nfi_link::certified(link))a.oracleIndex=resourceRecorder.captureOracleBefore(f->ecx,f->args[0],f->args[1],f->args[2],currentSerial,resourceScope(),link,f->ret,gateCameraStable());
   if(const auto*o=resourceRecorder.oracle(a.oracleIndex)){worldRecorder.seed(linkRead,nullptr,*o,a.oracleIndex,observeCPU,queryTexture,precision_capture::capture(linkRead,nullptr,f,sourceIdentity.context));a.customIndex=worldRecorder.natural(linkRead,nullptr,*o,a.oracleIndex);}
  }
 }
 // A program may execute several <=252-vertex source blocks. Give each
 // natural producer invocation its own join identity, retained until the next
 // producer or program return. The program's native address stays in Snapshot.
 else if(tag==1&&currentSerial){currentSerial=++nextSerial;currentAttribute=0;sourceIdentity={sourceIdentity.program,0,0,0,0,sourceIdentity.programReturn};currentEvidence=0;a.previousSerial=currentSerial;a.previousAttribute=0;a.previousEvidence=0;}
 else if(tag==2||tag==3){attributeCalls++;currentAttribute=f->ecx;currentEvidence=0;}
 if(tag==1&&currentSerial){a.captured=captureBefore(a);a.previousIdentity=sourceIdentity;}
 if(tag==1&&a.captured&&gateOwner.phase==nfs5_gate::MainPhase&&eyeRecorder.active()){
  const auto oi=activeOracle();if(const auto*o=resourceRecorder.oracle(oi)){
   const auto&r=*reinterpret_cast<const Record*>(buffer+a.offset);const auto&pos=r.before.positions;const auto link=linkState.currentLink(pos.program,linkReader);
   unsigned nodes=0;for(unsigned n=0;n<o->actual.graph.nodeCount&&n<nfs5_commands::MaxNodes;++n)nodes+=o->actual.graph.nodes[n].address==a.node&&o->actual.graph.nodes[n].canonical==0x449390;
   const bool known=(r.valid&3)==3&&material_contract::validate(r.before,aliases,3)&&pos.complete&&pos.coherent&&pos.knownEligible&&pos.vertexCount&&pos.vertexCount<=252&&pos.poolCount&&pos.poolCount<=256&&
    pos.context==o->poseBefore.context&&pos.eagl==gateOwner.eagl&&pos.program==o->actual.request.program&&pos.table==o->actual.tableAddress&&o->actual.complete&&o->actual.coherent&&
    nodes==1&&nfi_link::certified(link)&&nfi_link::sameDraw(link,o->linkBefore)&&link.sourceProgram==pos.program&&
    o->scope.ownerPass==gateOwner.pass&&o->scope.frame==gateOwner.frame&&o->scope.thread==ownerThread&&gateCameraStable();
   if(known){producer_capture::Record q;q.sourceProgramSerial=currentSerial;q.ownerPass=gateOwner.pass;q.tableProofId=o->actual.request.table.proofId;q.oracleId=o->id;
    q.frame=gateOwner.frame;q.thread=ownerThread;q.object=link.object;q.item=link.item;q.node=a.node;q.program=pos.program;q.context=pos.context;q.table=pos.table;q.sourceRecord=records-1;
    a.producerIndex=producerRecorder.begin(q,producerCounter);producerContext=pos.context;producerNode=a.node;producerProgram=pos.program;producerEnabled=1;
   }
  }
 }
 if((tag==2||tag==3)&&currentSerial&&draws){
  if(drawCount<integration_capture::MaxDraws){
   a.drawIndex=drawCount++;auto&d=draws[a.drawIndex];new(&d)integration_capture::Draw;
   d.id=++nextEvidence;d.sourceBlockSerial=currentSerial;d.attributeNode=f->ecx;d.tag=tag;d.frame=sourceIdentity.frame;d.thread=ownerThread;d.programReturn=sourceIdentity.programReturn;currentEvidence=d.id;if(d.programReturn==0x450cfe)d.valid|=128;
   depth_capture::Request request{};request.sourceBlockSerial=currentSerial;request.drawEvidence=d.id;request.frame=d.frame;request.thread=ownerThread;request.node=f->ecx;
   request.phase=tag==2?depth_capture::Phase::Base53F620:depth_capture::Phase::Extended53F7A0;
   request.activeMethod=static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(thunks+tag*256));request.expectedProgram=sourceIdentity.program;request.expectedContext=sourceIdentity.context;request.expectedEagl=sourceIdentity.eagl;
   if(depth_capture::readBefore(indexed_lab::read,nullptr,request,d.before,depthAliases,3))d.valid|=1;
   if(precisionRecords){auto&p=precisionRecords[a.drawIndex];p.drawEvidence=d.id;p.sourceBlockSerial=d.sourceBlockSerial;p.attributeNode=d.attributeNode;p.frame=d.frame;p.thread=d.thread;p.before=precision_capture::capture(linkRead,nullptr,f,d.before.context);}
   vertexReference(d.before,1,d.referenceBefore);
   if(sceneSnapshotRead(vrdiag::readCurrent,nullptr,0,SCENE_PRE_QUEUE_DRAIN,&d.sceneBefore)&&d.sceneBefore.coherent)d.valid|=2;
   if(currentPass.valid()&&currentPass.frame==d.frame){d.linkBefore=linkState.currentLink(sourceIdentity.program,linkReader);if(nfi_link::certified(d.linkBefore))d.valid|=32;}
   const auto oi=activeOracle();if(const auto*o=resourceRecorder.oracle(oi)){
    worldRecorder.edge(linkRead,nullptr,a.drawIndex,false,d,*o,oi,observeCPU,queryTexture);
    if(tag==2){auto r=timingRequest(nfs5_timing::Phase::PrimitiveBefore,o->linkBefore.object,o->linkBefore.item,a.ret);auto&i=r.identity;
     i.drawEvidence=d.id;i.sourceProgramSerial=d.sourceBlockSerial;i.tableProofId=o->actual.request.table.proofId;i.program=o->actual.request.program;i.node=d.attributeNode;i.context=d.before.context;
     a.timingPrimitive=timingRecorder.primitiveBefore(linkRead,nullptr,r,f);
     unsigned matchedPasses=0;for(unsigned pass=0;pass<o->actual.graph.passCount&&pass<nfs5_commands::MaxPasses;++pass)matchedPasses+=o->actual.graph.passes[pass].node==d.attributeNode;
     const bool warmKnown=(d.valid&1)&&d.before.complete&&d.before.coherent&&o->actual.complete&&o->actual.coherent&&
       d.before.program==o->actual.request.program&&d.before.context==o->poseBefore.context&&d.before.eagl==gateOwner.eagl&&
       nfi_link::certified(d.linkBefore)&&nfi_link::sameDraw(d.linkBefore,o->linkBefore)&&d.linkBefore.sourceProgram==o->actual.request.program&&
       matchedPasses==1&&o->scope.ownerPass==gateOwner.pass&&o->scope.frame==gateOwner.frame&&o->scope.thread==ownerThread&&gateCameraStable();
     if(warmKnown&&gateOwner.phase==nfs5_gate::MainPhase&&eyeRecorder.active()){
      zero_capture::Record z;z.drawEvidence=d.id;z.sourceProgramSerial=d.sourceBlockSerial;z.ownerPass=gateOwner.pass;z.tableProofId=i.tableProofId;
      z.frame=d.frame;z.thread=d.thread;z.object=i.object;z.item=i.item;z.node=i.node;z.program=i.program;z.context=i.context;z.enabled=1;
      a.zeroIndex=zeroRecorder.begin(z,warmCounters);warmContext=i.context;warmEnabled=1;
     }
    }
   }
  }else{drawDropped++;pendingStop=true;reason="draw witness budget reached";}
 }
 if(setSource)setSource(currentSerial,currentAttribute);if(setEvidence)setEvidence(currentEvidence);
 f->ret=static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(thunks+tag*256+128));
}
static void __cdecl after(unsigned tag,NativeSavedFrame*f){
 vrdiag::KeepLastError keep;if(!depth||active[depth-1].tag!=tag)TerminateProcess(GetCurrentProcess(),0xe0000043);
 Active a=active[--depth];f->ret=a.ret;warmEnabled=0;warmContext=0;producerEnabled=0;producerContext=0;producerNode=0;producerProgram=0;
 if(tag==1){asm volatile("" ::: "memory");producerRecorder.end(a.producerIndex,producerCounter,f->eax);}
 if(a.gateToken!=nfs5_gate::NoEvent&&!gateRecorder.end(a.gateToken,gateSaved(*f),gateOwner,gateCameraStable())){pendingStop=true;reason="visibility event closure failed";}
 if(tag==16&&a.gateToken!=nfs5_gate::NoEvent&&eyeRecorder.active()){
  const auto&e=gateEvents[a.gateToken];if(!eyeRecorder.attach(eyeScope(),e.queryBits)){pendingStop=true;reason="eye union query binding failed";}
 }
 if(a.gateToken!=nfs5_gate::NoEvent&&tag>=18&&tag<=20&&eyeRecorder.active()){
  if(!eyeRecorder.apply(gateEvents[a.gateToken],f)){pendingStop=true;reason="eye union output write failed";}
 }
 if(tag==20&&a.gateToken!=nfs5_gate::NoEvent){auto r=timingRequest(nfs5_timing::Phase::RegionAfter,f->esi,f->edi&65535,a.ret);r.identity.entryAddress=f->ebp;r.identity.gateSequence=a.gateToken;timingRecorder.region(linkRead,nullptr,r,f);}
 if(tag==4)timingRecorder.submitAfter(linkRead,nullptr,a.timingSubmit,f);
 if(tag==2){timingRecorder.primitiveAfter(linkRead,nullptr,a.timingPrimitive,f);asm volatile("" ::: "memory");zeroRecorder.end(a.zeroIndex,warmCounters);}
 if(tag==16&&resourceArena&&a.gateToken!=nfs5_gate::NoEvent&&gateOwner.phase==nfs5_gate::MainPhase&&gateCameraStable())
  resourceRecorder.captureCatalog(resourceScope(),a.node,a.gateToken);
 if(tag==0&&a.oracleIndex!=UINT32_MAX){
  resourceRecorder.captureOracleAfter(a.oracleIndex,linkState.currentLink(a.node,linkReader),resourceScope(),gateCameraStable());
  worldRecorder.naturalAfter(linkRead,nullptr,a.customIndex);
 }
 if(tag==14&&resourceArena&&a.passStarted&&gateCameraStable()){
  resourceRecorder.finishCatalogResources(resourceScope());
  for(;worldResourceCursor<resourceRecorder.programCount();++worldResourceCursor)if(const auto*p=resourceRecorder.program(worldResourceCursor))if(const auto*c=resourceRecorder.candidateRecord(p->parentCandidate))worldRecorder.resource(linkRead,nullptr,*p,worldResourceCursor,c->scope);
 }
 if(a.drawIndex!=UINT32_MAX){auto&d=draws[a.drawIndex];
  if(depth_capture::readAfter(indexed_lab::read,nullptr,d.before.request,d.after,depthAliases,3))d.valid|=4;
  if(precisionRecords)precisionRecords[a.drawIndex].after=precision_capture::capture(linkRead,nullptr,f,d.after.context);
  vertexReference(d.after,2,d.referenceAfter);
  if(sceneSnapshotRead(vrdiag::readCurrent,nullptr,0,SCENE_POST_QUEUE_DRAIN,&d.sceneAfter)&&d.sceneAfter.coherent)d.valid|=8;
  if(depth_capture::baseAttributeWitness(d.before,d.after,depthAliases,3))d.valid|=16;
  if(currentPass.valid()&&currentPass.frame==d.frame){d.linkAfter=linkState.currentLink(sourceIdentity.program,linkReader);if(nfi_link::certified(d.linkAfter)&&nfi_link::sameDraw(d.linkBefore,d.linkAfter)&&d.linkBefore.sourceProgram==d.linkAfter.sourceProgram)d.valid|=64;}
  const auto oi=activeOracle();if(const auto*o=resourceRecorder.oracle(oi)){
   worldRecorder.edge(linkRead,nullptr,a.drawIndex,true,d,*o,oi,observeCPU,queryTexture);
   if(!worldRecorder.retainAfter(a.drawIndex,retainTexture)){pendingStop=true;reason="observed texture generation retention failed";}
  }
 }
 if(tag==4){const bool ok=linkState.endSubmit(a.linkToken,a.ret);if(auto*r=newLink(4,a.linkToken.serial)){r->object=a.node;r->item=a.primary;r->returnAddress=a.ret;r->valid=ok;}}
 else if(tag==5){worldRecorder.callbackAfter(linkRead,nullptr,a.callbackIndex,resourceScope(),f->eax);const auto out=linkState.endDraw(a.linkToken,a.ret,linkReader);if(auto*r=newLink(6,a.linkToken.serial)){r->link=out;r->object=a.node;r->item=a.primary;r->valid=(out.flags&nfi_link::AfterStable)!=0;}}
 else if(tag>=6&&tag<14){const auto out=linkState.endAllocation(a.linkToken,f->eax,linkReader);if(auto*r=newLink(5,out.serial)){r->parentSerial=out.submitSerial;r->node=out.node;r->callsite=out.callsite;r->queueClass=out.queueClass;r->payload=out.payload;r->object=out.payload.object;r->item=out.payload.item;r->valid=(out.eligible?1u:0u)|(out.visibility?2u:0u);}}
 else if(tag==14||tag==15){SceneSnapshot scene{};sceneSnapshotRead(vrdiag::readCurrent,nullptr,0,SCENE_POST_QUEUE_DRAIN,&scene);bool stable=false;if(a.mainRecord!=UINT32_MAX)stable=sameMainCamera(linkRecords[a.mainRecord].scene,scene);const bool ok=a.passStarted&&linkState.endPass();if(eyeRecorder.active()&&!eyeRecorder.end(eyeScope())){pendingStop=true;reason="eye union owner closure failed";}if(a.passStarted&&!gateRecorder.endOwner(gateOwner)){pendingStop=true;reason="visibility owner closure failed";}if(eyeRecorder.summary().stopRequested){pendingStop=true;reason="eye union evidence or budget incomplete";}gateOwner={};gateCamera={};if(auto*r=newLink(2,currentPass.mainSerial)){r->scene=scene;r->valid=ok&&stable;}currentPass={};}
 if(a.captured){auto&r=*reinterpret_cast<Record*>(buffer+a.offset);r.returnEax=f->eax;r.valid|=4;
  if(material_contract::readProgram(indexed_lab::read,nullptr,a.node,a.primary,a.secondary,r.after,aliases,3)&&r.after.complete&&r.after.coherent&&r.after.knownProgram){r.valid|=8;if(payloads(r.after,r.post))r.valid|=16;if(material_contract::sameSources(r.before,r.after))r.valid|=32;}
  if(sceneSnapshotRead(vrdiag::readCurrent,nullptr,0,SCENE_POST_QUEUE_DRAIN,&r.sceneAfter)&&r.sceneAfter.coherent)r.valid|=64;r.bytes=static_cast<std::uint32_t>(usedBytes-a.offset);
 }
 producerEnabled=a.previousProducer;producerContext=a.previousProducerContext;producerNode=a.previousProducerNode;producerProgram=a.previousProducerProgram;
 warmEnabled=a.previousWarm;warmContext=a.previousWarmContext;
 currentSerial=a.previousSerial;currentAttribute=a.previousAttribute;sourceIdentity=a.previousIdentity;currentEvidence=a.previousEvidence;if(setSource)setSource(currentSerial,currentAttribute);if(setEvidence)setEvidence(currentEvidence);
}
static bool install(){
 if(!IsProcessorFeaturePresent(PF_XMMI64_INSTRUCTIONS_AVAILABLE))return false;
 for(auto&h:hooks)if(indexed_lab::word(h.slot)!=h.method)return false;
 wchar_t emergencyPath[MAX_PATH];std::swprintf(emergencyPath,MAX_PATH,L"%lsintegration_emergency_%lu.bin",Root,GetCurrentProcessId());emergency=CreateFileW(emergencyPath,GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);if(emergency==INVALID_HANDLE_VALUE)return false;
 buffer=static_cast<unsigned char*>(VirtualAlloc(nullptr,MaxBytes,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));thunks=static_cast<unsigned char*>(VirtualAlloc(nullptr,HookCount*256,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));draws=static_cast<integration_capture::Draw*>(VirtualAlloc(nullptr,sizeof(integration_capture::Draw)*integration_capture::MaxDraws,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));linkRecords=static_cast<integration_capture::LinkRecord*>(VirtualAlloc(nullptr,sizeof(integration_capture::LinkRecord)*integration_capture::MaxLinks,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));if(!buffer||!thunks||!draws||!linkRecords)return false;
 gateEvents=static_cast<nfs5_gate::Event*>(VirtualAlloc(nullptr,sizeof(nfs5_gate::Event)*nfs5_gate::MaxEvents,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));precisionRecords=static_cast<precision_capture::Record*>(VirtualAlloc(nullptr,sizeof(precision_capture::Record)*integration_capture::MaxDraws,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));if(!gateEvents||!precisionRecords)return false;gateRecorder.configure(linkRead,nullptr,gateEvents,nfs5_gate::MaxEvents);
 resourceArena=static_cast<unsigned char*>(VirtualAlloc(nullptr,ResourceArenaBytes,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));if(!resourceArena)return false;
 worldArena=static_cast<unsigned char*>(VirtualAlloc(nullptr,WorldArenaBytes,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));if(!worldArena)return false;
 for(unsigned i=0;i<HookCount;i++){nativeBuildThunk(thunks+i*256,i,reinterpret_cast<std::uintptr_t>(before),i<VtableCount?hooks[i].method:callSites[i-VtableCount].target,0);nativeBuildThunk(thunks+i*256+128,i,reinterpret_cast<std::uintptr_t>(after),0,1);}
 DWORD old=0;if(!VirtualProtect(thunks,HookCount*256,PAGE_EXECUTE_READ,&old))return false;FlushInstructionCache(GetCurrentProcess(),thunks,HookCount*256);
 for(unsigned i=0;i<3;i++){aliases[i]={hooks[i+1].vtable,hooks[i+1].method,static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(thunks+(i+1)*256))};depthAliases[i]={aliases[i].vtable,aliases[i].originalMethod,aliases[i].activeMethod};commandAliases[i]={aliases[i].vtable,aliases[i].originalMethod,aliases[i].activeMethod};}
 for(unsigned i=0;i<CallCount;i++){
  auto&p=codePatches[i];p.address=callSites[i].call;p.from[0]=p.to[0]=0xe8;
  const std::int32_t from=static_cast<std::int32_t>(callSites[i].target-p.address-5),to=static_cast<std::int32_t>(reinterpret_cast<std::uintptr_t>(thunks+(i+VtableCount)*256)-p.address-5);
  std::memcpy(p.from+1,&from,4);std::memcpy(p.to+1,&to,4);
 }
 zeroStubs=static_cast<unsigned char*>(VirtualAlloc(nullptr,ZeroCount*256,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));if(!zeroStubs)return false;
 for(unsigned i=0;i<ZeroCount;++i){const auto&site=nfs5_zero_material::Sites[i];unsigned char actual[6]{};
  if(!indexed_lab::read(nullptr,site.patch,actual,6)||std::memcmp(actual,site.original,6))return false;
  nfs5_zero_material::Targets t;t.stub=static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(zeroStubs+i*256));
  t.warmEnabledWord=static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&warmEnabled));t.materialCall=0x536240;
  t.counterWord=static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&warmCounters[i]));t.ownerThreadValue=ownerThread;
  t.expectedContextWord=static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&warmContext));nfs5_zero_material::Bytes bytes;
  if(!nfs5_zero_material::emit(site,t,bytes))return false;std::memcpy(zeroStubs+i*256,bytes.value.data(),bytes.size);
  auto&p=codePatches[CallCount+i];p.address=site.patch;std::memcpy(p.from,site.original,5);auto to=nfs5_zero_material::patch(site.patch,t.stub);std::memcpy(p.to,to.data(),5);
 }
 if(!VirtualProtect(zeroStubs,ZeroCount*256,PAGE_EXECUTE_READ,&old))return false;FlushInstructionCache(GetCurrentProcess(),zeroStubs,ZeroCount*256);
 producerStub=static_cast<unsigned char*>(VirtualAlloc(nullptr,256,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));if(!producerStub)return false;
 {unsigned char original[6]{};if(!indexed_lab::read(nullptr,nfs5_producer_continue::Patch,original,6)||std::memcmp(original,nfs5_producer_continue::Original,6))return false;
  nfs5_producer_continue::Targets t;t.stub=static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(producerStub));
  t.enabledWord=static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&producerEnabled));t.counterWord=static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&producerCounter));t.ownerThreadValue=ownerThread;
  t.expectedContextWord=static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&producerContext));t.expectedNodeWord=static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&producerNode));t.expectedProgramWord=static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&producerProgram));
  nfs5_producer_continue::Bytes b;if(!nfs5_producer_continue::emit(t,b))return false;std::memcpy(producerStub,b.value.data(),b.size);
  auto&p=codePatches[CallCount+ZeroCount];p.address=nfs5_producer_continue::Patch;std::memcpy(p.from,original,5);const auto to=nfs5_producer_continue::patch(t.stub);std::memcpy(p.to,to.data(),5);
 }
 if(!VirtualProtect(producerStub,256,PAGE_EXECUTE_READ,&old))return false;FlushInstructionCache(GetCurrentProcess(),producerStub,256);
 FILETIME ft;GetSystemTimeAsFileTime(&ft);captureId=(std::uint64_t(ft.dwHighDateTime)<<32)|ft.dwLowDateTime;
 if(!resourceRecorder.configure(linkRead,nullptr,resourceArena,ResourceArenaBytes,GetCurrentProcessId(),captureId,vrdiag::EXE_SHA,MATERIAL_DRIVER_SHA)||
    !resourceRecorder.setAliases(commandAliases,3))return false;
 if(!worldRecorder.configure(worldArena,WorldArenaBytes,GetCurrentProcessId(),ownerThread,captureId,vrdiag::EXE_SHA,MATERIAL_DRIVER_SHA))return false;
 timingArena=static_cast<unsigned char*>(VirtualAlloc(nullptr,TimingArenaBytes,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
 if(!timingArena||!timingRecorder.configure(timingArena,TimingArenaBytes,GetCurrentProcessId(),ownerThread,captureId,vrdiag::EXE_SHA,MATERIAL_DRIVER_SHA))return false;
 eyeRecords=static_cast<nfs5_eye_admission::Record*>(VirtualAlloc(nullptr,sizeof(nfs5_eye_admission::Record)*eye_capture::MaxRecords,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
 if(!eyeRecords||!eyeRecorder.configure(eyeRecords,GetCurrentProcessId(),ownerThread,captureId))return false;
 zeroRecords=static_cast<zero_capture::Record*>(VirtualAlloc(nullptr,sizeof(zero_capture::Record)*integration_capture::MaxDraws,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
 if(!zeroRecords)return false;zeroRecorder.configure(zeroRecords,GetCurrentProcessId(),ownerThread,captureId);
 producerRecords=static_cast<producer_capture::Record*>(VirtualAlloc(nullptr,sizeof(producer_capture::Record)*material_capture::MaxRecords,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
 if(!producerRecords)return false;producerRecorder.configure(producerRecords,GetCurrentProcessId(),ownerThread,captureId);
 regionRecords=static_cast<nfs5_region_capture::Record*>(VirtualAlloc(nullptr,sizeof(nfs5_region_capture::Record)*nfs5_region_capture::MaxSnapshots,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
 if(!regionRecords||!regionRecorder.configure(regionRecords,nfs5_region_capture::MaxSnapshots,GetCurrentProcessId(),ownerThread,captureId))return false;
 if(!codeTransaction(false))return false;
 for(unsigned i=0;i<VtableCount;i++){auto&h=hooks[i];h.owned=indexed_lab::swapSlot(h.slot,reinterpret_cast<void*>(h.method),thunks+i*256);if(!h.owned){for(unsigned j=0;j<i;j++)if(hooks[j].owned)hooks[j].owned=!indexed_lab::swapSlot(hooks[j].slot,thunks+j*256,reinterpret_cast<void*>(hooks[j].method));codeTransaction(true);return false;}}
 installed=true;return true;
}
static bool openOutput(){
 if(output!=INVALID_HANDLE_VALUE)return true;wchar_t path[MAX_PATH];std::swprintf(path,MAX_PATH,L"%lsnative_material_%lu.bin",Root,GetCurrentProcessId());output=CreateFileW(path,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);if(output==INVALID_HANDLE_VALUE)return false;
 Header h;h.recordBytes=sizeof(Record);h.pid=GetCurrentProcessId();h.thread=ownerThread;std::memcpy(h.aliases,aliases,sizeof(aliases));std::strcpy(h.exeSha,vrdiag::EXE_SHA);std::strcpy(h.driverSha,MATERIAL_DRIVER_SHA);std::strcpy(h.scope,"original indexed XYZ/UV/color dependencies; state joins by programSerial/attribute node");DWORD n=0;return WriteFile(output,&h,sizeof(h),&n,nullptr)&&n==sizeof(h);
}
static bool fileSha(const wchar_t*path,char*out){
 BCRYPT_ALG_HANDLE alg=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;HANDLE file=INVALID_HANDLE_VALUE;bool ok=false;
 if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)==0&&BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0)==0){
  file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
  if(file!=INVALID_HANDLE_VALUE){unsigned char buffer[8192],digest[32];DWORD bytes=0;ok=true;
   for(;;){if(!ReadFile(file,buffer,sizeof(buffer),&bytes,nullptr)){ok=false;break;}if(!bytes)break;if(BCryptHashData(hash,buffer,bytes,0)!=0){ok=false;break;}}
   if(ok&&BCryptFinishHash(hash,digest,sizeof(digest),0)==0)for(unsigned i=0;i<32;++i)std::snprintf(out+2*i,3,"%02x",digest[i]);else ok=false;
  }
 }
 if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);if(hash)BCryptDestroyHash(hash);if(alg)BCryptCloseAlgorithmProvider(alg,0);return ok;
}
static void writeExtraWitnesses(){
 wchar_t source[MAX_PATH],witness[MAX_PATH],path[MAX_PATH];char sourceSha[65]{},witnessSha[65]{};
 std::swprintf(source,MAX_PATH,L"%lsnative_material_%lu.bin",Root,GetCurrentProcessId());std::swprintf(witness,MAX_PATH,L"%lsdraw_witness_%lu.bin",Root,GetCurrentProcessId());
 const bool bound=fileSha(source,sourceSha)&&fileSha(witness,witnessSha);
 const bool complete=bound&&!dropped&&!drawDropped&&!linkDropped&&!installed&&!criticalPatch&&detachConfirmed&&gateRecorder.complete();
 if(resourceArena){std::swprintf(path,MAX_PATH,L"%lsresource_witness_%lu.bin",Root,GetCurrentProcessId());if(!resourceRecorder.writeSidecar(path,sourceSha,witnessSha,complete))reason="resource witness write failed";}
 if(worldArena){char resourceSha[65]{};std::swprintf(path,MAX_PATH,L"%lsresource_witness_%lu.bin",Root,GetCurrentProcessId());const bool resourceBound=fileSha(path,resourceSha);std::swprintf(path,MAX_PATH,L"%lsworld_witness_%lu.bin",Root,GetCurrentProcessId());if(!worldRecorder.write(path,sourceSha,witnessSha,resourceSha,complete&&resourceBound))reason="world witness write failed";}
 if(gateEvents){
  std::swprintf(path,MAX_PATH,L"%lsvisibility_witness_%lu.bin",Root,GetCurrentProcessId());HANDLE file=CreateFileW(path,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
  if(file!=INVALID_HANDLE_VALUE){nfs5_gate::Header h;h.recordBytes=sizeof(nfs5_gate::Event);h.pid=GetCurrentProcessId();h.thread=ownerThread;h.records=gateRecorder.count();h.complete=complete;h.dropped=gateRecorder.dropped();std::strcpy(h.exeSha,vrdiag::EXE_SHA);std::strcpy(h.driverSha,MATERIAL_DRIVER_SHA);std::strcpy(h.sourceSha,sourceSha);std::strcpy(h.witnessSha,witnessSha);DWORD n=0;
   bool ok=WriteFile(file,&h,sizeof(h),&n,nullptr)&&n==sizeof(h);const DWORD bytes=h.records*sizeof(nfs5_gate::Event);ok=ok&&WriteFile(file,gateEvents,bytes,&n,nullptr)&&n==bytes;CloseHandle(file);if(!ok)reason="visibility witness write failed";
  }else reason="cannot create unique visibility witness";
 }
 if(eyeRecords){char gateSha[65]{},worldSha[65]{};
  std::swprintf(path,MAX_PATH,L"%lsvisibility_witness_%lu.bin",Root,GetCurrentProcessId());bool all=fileSha(path,gateSha);
  std::swprintf(path,MAX_PATH,L"%lsworld_witness_%lu.bin",Root,GetCurrentProcessId());all=all&&fileSha(path,worldSha);
  std::swprintf(path,MAX_PATH,L"%lseye_witness_%lu.bin",Root,GetCurrentProcessId());if(!eyeRecorder.write(path,sourceSha,witnessSha,gateSha,worldSha,complete&&all))reason="eye union witness write failed";
 }
 if(timingArena){char resourceSha[65]{},gateSha[65]{};
  std::swprintf(path,MAX_PATH,L"%lsresource_witness_%lu.bin",Root,GetCurrentProcessId());bool all=fileSha(path,resourceSha);
  std::swprintf(path,MAX_PATH,L"%lsvisibility_witness_%lu.bin",Root,GetCurrentProcessId());all=all&&fileSha(path,gateSha);
  std::swprintf(path,MAX_PATH,L"%lstiming_witness_%lu.bin",Root,GetCurrentProcessId());if(!timingRecorder.write(path,sourceSha,witnessSha,resourceSha,gateSha,complete&&all))reason="timing witness write failed";
 }
 if(zeroRecords){char worldSha[65]{},timingSha[65]{};
  std::swprintf(path,MAX_PATH,L"%lsworld_witness_%lu.bin",Root,GetCurrentProcessId());bool all=fileSha(path,worldSha);
  std::swprintf(path,MAX_PATH,L"%lstiming_witness_%lu.bin",Root,GetCurrentProcessId());all=all&&fileSha(path,timingSha);
  std::swprintf(path,MAX_PATH,L"%lszero_witness_%lu.bin",Root,GetCurrentProcessId());if(!zeroRecorder.write(path,sourceSha,witnessSha,worldSha,timingSha,warmCounters,complete&&all))reason="zero material witness write failed";
 }
 if(regionRecords){char eyeSha[65]{},gateSha[65]{};
  std::swprintf(path,MAX_PATH,L"%lseye_witness_%lu.bin",Root,GetCurrentProcessId());bool all=fileSha(path,eyeSha);
  std::swprintf(path,MAX_PATH,L"%lsvisibility_witness_%lu.bin",Root,GetCurrentProcessId());all=all&&fileSha(path,gateSha);
  std::swprintf(path,MAX_PATH,L"%lsregion_witness_%lu.bin",Root,GetCurrentProcessId());if(!regionRecorder.write(path,sourceSha,witnessSha,eyeSha,gateSha,complete&&all))reason="region witness write failed";
 }
 if(producerRecords){char worldSha[65]{},eyeSha[65]{};
  std::swprintf(path,MAX_PATH,L"%lsworld_witness_%lu.bin",Root,GetCurrentProcessId());bool all=fileSha(path,worldSha);
  std::swprintf(path,MAX_PATH,L"%lseye_witness_%lu.bin",Root,GetCurrentProcessId());all=all&&fileSha(path,eyeSha);
  std::swprintf(path,MAX_PATH,L"%lsproducer_witness_%lu.bin",Root,GetCurrentProcessId());if(!producerRecorder.write(path,sourceSha,witnessSha,worldSha,eyeSha,producerCounter,complete&&all))reason="producer continuation witness write failed";
 }
 if(precisionRecords){
  std::swprintf(path,MAX_PATH,L"%lsprecision_witness_%lu.bin",Root,GetCurrentProcessId());HANDLE file=CreateFileW(path,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
  if(file!=INVALID_HANDLE_VALUE){precision_capture::Header h;h.pid=GetCurrentProcessId();h.thread=ownerThread;h.records=drawCount;h.complete=complete;std::strcpy(h.sourceSha,sourceSha);std::strcpy(h.witnessSha,witnessSha);DWORD n=0;
   bool ok=WriteFile(file,&h,sizeof(h),&n,nullptr)&&n==sizeof(h);const DWORD bytes=drawCount*sizeof(precision_capture::Record);ok=ok&&WriteFile(file,precisionRecords,bytes,&n,nullptr)&&n==bytes;CloseHandle(file);if(!ok)reason="precision witness write failed";
  }else reason="cannot create unique precision witness";
 }
}
static void stop(){
 stopped=true;armed=false;warmEnabled=0;warmContext=0;producerEnabled=0;producerContext=0;producerNode=0;producerProgram=0;if(setCapture)setCapture(0);if(setSource)setSource(0,0);if(setEvidence)setEvidence(0);
 for(unsigned i=0;i<VtableCount;i++)if(hooks[i].owned)hooks[i].owned=!indexed_lab::swapSlot(hooks[i].slot,thunks+i*256,reinterpret_cast<void*>(hooks[i].method));if(codeOwned)codeTransaction(true);installed=codeOwned;for(auto&h:hooks)installed|=h.owned;
 if(installed){reason="uninstall incomplete; retaining pageflip for retry";status();return;}
 if(!flipRestored){flipRestored=indexed_lab::swapSlot(indexed_lab::FlipSlot,reinterpret_cast<void*>(hookFlip),reinterpret_cast<void*>(originalFlip));if(!flipRestored){reason="pageflip restore pending";status();return;}}
 unsigned restoredCalls=0,restoredSlots=0;for(const auto&p:codePatches){unsigned char actual[5];restoredCalls+=indexed_lab::read(nullptr,static_cast<std::uint32_t>(p.address),actual,5)&&!std::memcmp(actual,p.from,5);}for(const auto&h:hooks)restoredSlots+=indexed_lab::word(h.slot)==h.method;
 detachConfirmed=restoredCalls==CodeCount&&restoredSlots==VtableCount&&indexed_lab::word(indexed_lab::FlipSlot)==reinterpret_cast<std::uintptr_t>(originalFlip);
 {wchar_t path[MAX_PATH];std::swprintf(path,MAX_PATH,L"%lsdetach_%lu.json",Root,GetCurrentProcessId());FILE*f=_wfopen(path,L"w");if(f){std::fprintf(f,"{\"pid\":%lu,\"confirmed\":%s,\"original_calls\":%u,\"original_zero_branches\":%u,\"original_producer_branches\":%u,\"original_code_sites\":%u,\"original_vtable_slots\":%u,\"flip_restored\":%s,\"threads_resumed\":%s,\"patch_status\":%u,\"depth\":%u}\n",GetCurrentProcessId(),detachConfirmed?"true":"false",restoredCalls>=CallCount?CallCount:restoredCalls,restoredCalls>=CallCount+ZeroCount?ZeroCount:0,restoredCalls==CodeCount?1:0,restoredCalls,restoredSlots,flipRestored?"true":"false",codeResult.threadsResumed?"true":"false",unsigned(codeResult.status),depth);std::fclose(f);}}
 if(output!=INVALID_HANDLE_VALUE){if(flushedBytes==usedBytes){footer.records=records;footer.payloadBytes=usedBytes;footer.programCalls=programCalls;footer.attributeCalls=attributeCalls;DWORD n=0;if(!WriteFile(output,&footer,sizeof(footer),&n,nullptr)||n!=sizeof(footer))reason="footer write failed";}CloseHandle(output);output=INVALID_HANDLE_VALUE;}
 if(draws&&drawCount){wchar_t path[MAX_PATH];std::swprintf(path,MAX_PATH,L"%lsdraw_witness_%lu.bin",Root,GetCurrentProcessId());HANDLE f=CreateFileW(path,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);if(f!=INVALID_HANDLE_VALUE){integration_capture::Header h;h.version=2;h.recordBytes=sizeof(integration_capture::Draw);h.pid=GetCurrentProcessId();h.thread=ownerThread;h.records=drawCount;h.sourceRecords=records;h.complete=!dropped&&!drawDropped&&!linkDropped&&!installed&&!criticalPatch&&detachConfirmed;h.linkRecords=linkCount;h.linkRecordBytes=sizeof(integration_capture::LinkRecord);h.linksDropped=linkDropped;std::strcpy(h.exeSha,vrdiag::EXE_SHA);std::strcpy(h.driverSha,MATERIAL_DRIVER_SHA);DWORD n=0;bool ok=WriteFile(f,&h,sizeof(h),&n,nullptr)&&n==sizeof(h);const DWORD total=drawCount*sizeof(integration_capture::Draw);ok=ok&&WriteFile(f,draws,total,&n,nullptr)&&n==total;const DWORD linkBytes=linkCount*sizeof(integration_capture::LinkRecord);ok=ok&&WriteFile(f,linkRecords,linkBytes,&n,nullptr)&&n==linkBytes;CloseHandle(f);if(!ok)reason="draw witness write failed";}else reason="cannot create unique draw witness";}
 writeExtraWitnesses();status();
}
static void __stdcall hookFlip(){
 {vrdiag::KeepLastError keep;
 if(!ownerThread){ownerThread=GetCurrentThreadId();if(!install()){stopped=true;reason="slot ownership or initialization failed";}else reason="installed; waiting for arm marker";status();}
 if(GetCurrentThreadId()==ownerThread){flips++;
 if(!stopped&&!indexed_lab::exists(Enable)){pendingStop=true;reason="enable marker removed";}
 if(!stopped&&!armed&&indexed_lab::exists(Arm)){armed=true;armFlip=flips;setCapture(1);reason="capturing bounded natural scene frames";}
 if(armed&&(flips-armFlip>=600||frameCount>=3)){pendingStop=true;reason=frameCount>=3?"three scene frames captured":"armed flip budget reached";}
 if(!depth&&usedBytes>flushedBytes){if(!openOutput()){pendingStop=true;reason="cannot create unique capture";}else{DWORD n=static_cast<DWORD>(usedBytes-flushedBytes),written=0;if(!WriteFile(output,buffer+flushedBytes,n,&written,nullptr)||written!=n){pendingStop=true;reason="capture write failed";}else flushedBytes=usedBytes;}}
 if(!depth&&(pendingStop||stopped)){stop();}
 if(!(flips%60))status();
 }}originalFlip();
}
static DWORD WINAPI initialize(void*){
 wchar_t exe[MAX_PATH]{};if(!GetModuleFileNameW(nullptr,exe,MAX_PATH)||!vrdiag::labPathAllowed(exe)||!vrdiag::imageAllowed()||!vrdiag::imageHashAllowed(exe)||!indexed_lab::exists(Enable))return 0;
 for(unsigned n=0;n<1200;n++){Sleep(100);if(!indexed_lab::exists(Enable))return 0;HMODULE m=GetModuleHandleW(L"dx7z.dll");if(!m)continue;wchar_t path[MAX_PATH]{};GetModuleFileNameW(m,path,MAX_PATH);
 if(_wcsicmp(path,L"E:\\NFS5-DX11-VR-Lab\\NFS5-DX11-Desktop\\Drivers\\dx7\\dx7z.dll")||!materialRendererMatches(path))continue;
 auto flip=vrdiag::getFunction<Flip>(m,"_THRASH_pageflip@0");setSource=vrdiag::getFunction<SetSource>(m,"NFM_SetSource");setCapture=vrdiag::getFunction<CaptureToggle>(m,"NFM_Capture");if(!flip||!setSource||!setCapture||indexed_lab::word(indexed_lab::FlipSlot)!=reinterpret_cast<std::uintptr_t>(flip))continue;
 setEvidence=vrdiag::getFunction<SetEvidence>(m,"NFI_SetEvidence");if(!setEvidence)continue;
 observeCPU=vrdiag::getFunction<nfw_backend::Observe>(m,"NFW_ObserveCPU");queryTexture=vrdiag::getFunction<nfw_backend::QueryTexture>(m,"NFW_QueryTexture");
 retainTexture=vrdiag::getFunction<nfw_backend::RetainTexture>(m,"NFW_RetainTexture");if(!observeCPU||!queryTexture||!retainTexture)continue;
 authorizedPid=GetCurrentProcessId();originalFlip=flip;if(indexed_lab::swapSlot(indexed_lab::FlipSlot,reinterpret_cast<void*>(flip),reinterpret_cast<void*>(hookFlip)))return 0;
 }return 0;
}
#ifndef MATERIAL_OBSERVER_TEST
BOOL WINAPI DllMain(HINSTANCE m,DWORD why,LPVOID){if(why==DLL_PROCESS_ATTACH){DisableThreadLibraryCalls(m);wchar_t path[MAX_PATH]{};auto n=GetModuleFileNameW(nullptr,path,MAX_PATH);if(n&&n<MAX_PATH&&vrdiag::labPathAllowed(path)){HANDLE t=CreateThread(nullptr,0,initialize,nullptr,0,nullptr);if(t)CloseHandle(t);}}return TRUE;}
#endif

