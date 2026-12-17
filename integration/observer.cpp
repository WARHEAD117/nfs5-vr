// SPDX-License-Identifier: GPL-3.0-or-later
// Lab-only live original-source submission. Every engine method executes ONCE.
#include "live_guard.hpp"
#ifdef near
#undef near
#endif
#include "call_thunks.h"
#include "patch_transaction.hpp"
#include "source_camera.hpp"
#include "vendor/candidate_v2/capture/submission_link/object_link.hpp"
#include "vendor/candidate_v2/capture/visibility/gate_recorder.hpp"
#include "vendor/material/zero_material_stub.hpp"
#include "vendor/material/producer_continue_stub.hpp"
#include "../producer/live_command.hpp"
#include "../lifecycle/live_owner.hpp"
#include "../lifecycle/live_union.hpp"
#include "unknown_inventory.hpp"
#include "owner_camera.hpp"
#include "program_proof.hpp"
#include "../presentation/ui_scope.hpp"
#include "graph_reason.hpp"
#include "game_pose.hpp"
#include "vr_input.hpp"
#include "dinput_fix.hpp"
#include "eye_points_table.hpp"
#include "mirror_points_table.hpp"
#include "dash_points_table.hpp"
#include "side_mirrors.hpp"
#include <cmath>
#include <utility>
#include <cstdlib>
#include <array>
#include <new>
using U32=std::uint32_t;using U64=std::uint64_t;
using Flip=void(__stdcall*)();
using OwnerFn=U32(__stdcall*)(const nfs5_live::Owner*,U32);
using ConfigFn=U32(__stdcall*)(const nfs5_live::Config*,U32);
using AppendFn=U32(__stdcall*)(const nfs5_live::Command*,U32);
using AbortFn=U32(__stdcall*)(U64,U64);
using CountFn=U32(__stdcall*)(nfs5_live::Counters*,U32);
static OwnerFn nlBegin=nullptr,nlBind=nullptr,nlEnd=nullptr;
static nfs5_live::PresentationFn nlPresentation=nullptr;static U32 presentationDomain=0;static U64 presentationSerial=0,nextPresentation=0;static U64 hudPrograms=0,hudFailures=0;
static nfs5_live::LocateOwnerFn nlLocate=nullptr;static nfs5_live::ActionFn nlRecenter=nullptr,nlStopXR=nullptr,nlSnapshot=nullptr;
static ConfigFn nlConfigure=nullptr;static AppendFn nlAppend=nullptr;static AbortFn nlAbort=nullptr;static CountFn nlCounters=nullptr;
static Flip originalFlip=nullptr;static void __stdcall hookFlip();
static wchar_t Root[MAX_PATH]{},RunBase[MAX_PATH]{},Enable[MAX_PATH]{},Arm[MAX_PATH]{},Ini[MAX_PATH]{},Driver[MAX_PATH]{}; // files in the game folder (setPaths)
constexpr unsigned HookCount=21,VtableCount=6,CallCount=15,ZeroCount=8,CodeCount=24;
struct CallSite{U32 call,target;};
static constexpr CallSite callSites[CallCount]={{0x466956,0x466db0},{0x466971,0x466db0},{0x466a26,0x466db0},{0x466a41,0x466db0},{0x466af6,0x466db0},{0x466b11,0x466db0},{0x466bc6,0x466db0},{0x466be1,0x466db0},{0x468c7f,0x468ae0},{0x468e04,0x468ae0},{0x47fb6f,0x47f550},{0x47f42e,0x47c2c0},{0x47f491,0x47f310},{0x47f977,0x539480},{0x47f9a9,0x488b50}};
struct Hook{U32 slot,method,vtable;bool owned=false;};
static Hook hooks[]={{0x5b3c98,0x53f1b0,0x5b3c94},{0x5b3900,0x449390,0x5b3900},{0x5bbc60,0x53f620,0x5bbc60},{0x5bbca8,0x53f7a0,0x5bbca8},{0x5b3cf4,0x450de0,0x5b3cf0},{0x5b3cf8,0x450ca0,0x5b3cf0}};
static visibility_patch::Patch codePatches[CodeCount]{};static visibility_patch::Result codeResult;
static unsigned char *thunks=nullptr,*zeroStubs=nullptr,*producerStub=nullptr;
static volatile U32 warmEnabled=0,warmContext=0,producerEnabled=0,producerContext=0,producerNode=0,producerProgram=0;
static U32 warmCounters[ZeroCount]{},producerCounter=0;
static bool codeOwned=false,criticalPatch=false,flipRestored=false,detachConfirmed=false;
static HANDLE emergency=INVALID_HANDLE_VALUE;static DWORD authorizedPid=0,ownerThread=0;
static bool installed=false,stopped=false,armed=false,pendingStop=false,proofsWritten=false;
static unsigned depth=0,flips=0,armFlip=0,owners=0,programDepth=0;
static U64 captureId=0;
static unsigned configuredMode=0,captureOwners=12,previewSeconds=0,snapshotOwner=0;
static bool autoArm=false,stopXRPending=false,ownerSourceStable=true;static ULONGLONG armedAt=0,lastStatus=0;
static U64 partAccepted=0,partRejected=0,sourceReads=0,sourceBytes=0;static LARGE_INTEGER clockFrequency{},mainStart{},mainEnd{},flipStart{},flipEnd{};static double lastMainMs=0,lastFlipMs=0;
// Per read-mode cumulative timing (index = fast_read::enabled) so one session gives an A/B comparison.
// Flip/frame/hook figures only count race frames: flips whose interval closed at least one Main owner.
constexpr unsigned PerfTags=21;
constexpr unsigned FlipStages=5;using FlipStagesFn=U32(__stdcall*)(double*,U32);static FlipStagesFn nlFlipStages=nullptr;
// Main-camera pinhole for the driver's TL reprojection (same formula as source_camera.hpp).
using TlCameraFn=U32(__stdcall*)(const float*,U32);static TlCameraFn nlSetTlCamera=nullptr;
// Rear-view mirror inset: its viewport (x,y,w,h in game TL pixels) is read at the mirror pass
// and composited from the desktop frame into the HUD layer.
using MirrorRectFn=U32(__stdcall*)(const float*,U32);static MirrorRectFn nlSetMirrorRect=nullptr;static MirrorRectFn nlSetMirrorCamera=nullptr,nlSetEnvCapture=nullptr; /* same signature */static float mainPin[6]{};static U32 mainPinValid=0; // fx,fy,cx,cy, then main TL depth dc,e0
static float mainAspect=0; // main viewport width/height, for the FOV coverage test
static bool fovEnabled=false,fovDllWrite=false; // [VR] WidenFov (TL mode only). WidenFovDll=1 also writes the widescreen patch (nfs5.dll+0x6080) FOV: not needed for the projection, and it corrupts the pause-menu layout (shrinks it; misplaced after restore)
// Side mirrors ([VR] SideMirrors, default 1): their glasses this render in game world space (placeSideGlass, from the
// static table side_mirrors.hpp) and the driver's entry for them; sideMirrorRenders: passes run for them.
static void placeSideGlass();static void placeHudObstacles();static bool sideMirrorsBoth=false,sideMirrors=true,sideWorldValid[2]{};static double sideMirrorZoom=2.5; /* nfs5_enhanced.ini [Dx11] VrSideMirrorZoom, as the driver */static float sideWorld[2][12]{},sideNormal[2][3]{};static U64 sideMirrorRenders=0;using SideMirrorFn=U32(__stdcall*)(U32,const float*,U32);static SideMirrorFn nlSetSideMirror=nullptr;using SideMaskFn=U32(__stdcall*)(U32,const unsigned char*,U32);static SideMaskFn nlSetSideMask=nullptr;
static bool showcaseSkip=false;static U64 showcaseNull=0,showcaseDisabled=0;static unsigned showcasePatched=0; /* showcase guard (installShowcaseGuard) */
static unsigned preloadPatched=0;static U64 preloadSkips=0; /* transition wait (installPreloadWait) */
static bool mouseLook=false; /* [Preview] MouseLook (see updateMouseLook) */static bool camFollow=false;static float simYaw=0,simPitch=0,simHead[3]{},nearTarget=.38f;static bool simMotion=false,tickTrace=false,uncapEnabled=true,interpTest=false,interpEnabled=true,watchCameraIni=false,mirrorOnCar=false;static float mirrorCenter[3]{0,.4655f,-.7104f},mirrorSize[2]{.1205f,.0431f},mirrorPitch=-8.4f; /* measured on the 356 cockpit (glass +4 mm toward the driver) */static U64 interpToggles=0;static int interpTestMode=0,watchMode=0;static U32 rotTestCar=0;static float rotTestSaved[9]{};static bool interpActive=false,camWritten=false; // render hook: cars / camera fields currently overridden
static unsigned paceHz=0; // [VR] PaceHz (Mode 2 diagnostic, see paceFlip)
static bool cockpitLevel=true; // [VR] CockpitLevel (see seatAdjust)
static bool autoEyePoint=true; // [VR] AutoEyePoint (see loadSeat)
static float lodScale=4.f; // [VR] LodScale (see applyLod): the flat-screen switch points (L3->L4 16 m, L5->L6 35 m) are plain to see in VR
static float mirrorDistK=1.f/3,viewDistK=1.5f,sceneLodK=2.f; // [VR] MirrorDistance (see applyMirrorDist), ViewDistance (applyViewDist)
static int reflectionSides=0,sidePass=0,reflectionUpSign=-1;static U64 sideRenders=0,sidePasses=0,sideTags=0,sideSnaps=0,sideCams=0;static double sideMs=0; // [VR] ReflectionSides (see nl_mirror_passes)
static bool reflectionFaces=false;static U64 facePasses=0,faceBoots=0,facePerFace[6]{};static unsigned faceCoveredMask=0;static double faceMs[6]{}; // [Dx11] VrReflectionFaces (nl_mirror_passes)
static bool fixReflections=true,envActive=false,envMirrorPass=false;static float envK[9]{};static U64 chaseHeadRender=0,envCalls=0,envFixed=0; // [VR] FixReflections (see nl_env_view)
static bool chaseLookAt=true; // [VR] ChaseLookAt: chase views aimed by the game every render (nl_lookat_thunk)
static unsigned joySlots=0;static bool controllersOn=false,simController=false;static int simControllerMode=0; // vr_input joystick
// Tests: [VR] SimController=5 drives straight ahead for SimDriveSeconds once the race is under way, then holds the
// handbrake (the pad's handbrake button); 6 creeps: SimDriveSeconds of throttle, SimHoldSeconds of handbrake, again; 7 drives
// SimDriveMeters from the start, then the handbrake; 8 steps SimStepMeters, SimHoldSeconds on the handbrake, again;
// [VR] SimCommand=k puts the game's one-shot command k (1..18, the record's bits 3..7, see nl_input_override; 13 =
// lights) in every SimCommandSeconds (3), -1 goes through all of them in turn.
static int simCommand=0,simCommandLast=0;static int simLightsAfterStop=0;static float simMaxSpeed=4.f;static float simCommandSeconds=3.f,simHoldSeconds=7.f,simDriveMeters=30.f,simStepMeters=5.f;static volatile LONG simCommandOnce=0,simHold=0;static float simDriveSeconds=2.5f;static unsigned long long simCommandsSent=0;
static unsigned long long cockpitSettled=0; // renders kept out of the eyes at a change into the cockpit
static unsigned long long lastStepChange=0; // GetTickCount64 of the last 64 Hz sim step seen by the render hook
struct PadKeys{unsigned up=0x148,down=0x150,left=0x14b,right=0x14d,enter=0x1c,esc=0x01,shiftUp=0x1e,shiftDown=0x2c,handbrake=0x39,camera=0x2e;};
static PadKeys padKeys;static bool driveJoystick=false;static U64 padPresses=0,pointerMoves=0,pointerClicks=0,windowRaises=0;static WNDPROC testBelow=nullptr; /* testSubclassAbove */static float padValues[20]{};static char padProfile[96]{};static U32 padValid=0;
static int snapFly=0;static U32 snapFlyStep=0; // test command snapfly
using MirrorNeedFn=U32(__stdcall*)(float*);static MirrorNeedFn nlMirrorNeed=nullptr;static bool mirrorOpen=true; /* see openMirrorView; test command `set mirroropen 0`: as the game has it */
static float mirrorSeen[5]{}; /* degrees, the largest: both eyes' need across, up; the game's half view across, up; the widest given */static U64 mirrorShort=0,mirrorOpened=0;
static volatile LONG analogLive=0,analogSteer=0,analogThrottle=0,analogBrake=0,analogWrites=0;static bool testControlOn=false,testHead=false,testNoPanels=false; /* test command `set panels 0`: no HUD panels in the cockpit (a clear view for snapshots) */ /* [Test] Head=1: Mode 2 has a head at yaw 0, pitch 0 too (level, as the headset), not the game's flat view */static unsigned testLines=0;static int testLast=0; /* [Test] Control (see testControl) */static bool analogDrive=true,inputHooked=false;static float steerExpo=1.f;
static void loadPadKeys(); // SimMotion: Mode2 sinusoidal head swing for camera-follow measurements // nearTarget: [VR] CockpitNearBase // [VR] CameraFollow; SimYaw/SimPitch drive Mode2 tests
static bool mainPinhole(const SceneSnapshot&s,float pin[4]){float p[16],v[4];std::memcpy(p,s.projection_bits,64);std::memcpy(v,s.viewport_bits,16);
 for(unsigned i:{1u,2u,3u,4u,6u,7u,11u,12u,13u})if(p[i]!=0)return false;if(p[15]!=1||p[0]<=0||p[5]>=0||p[10]!=-1||p[14]!=0||!(v[0]>0)||!(v[1]>0))return false;mainAspect=v[0]/v[1];
 const double d[4]={v[0]*.5*p[0],-v[1]*.5*p[5],v[2]+v[0]*.5*(1-p[8])+.01,v[3]+v[1]*.5*(1-p[9])+.01};for(unsigned i=0;i<4;++i){if(!std::isfinite(d[i]))return false;pin[i]=float(d[i]);}return true;}
// Stereo mirror: the mirror pass camera for the driver. Its view matrix is the Main camera's with the forward
// axis reversed, placed near the mirror (row-vector world->camera matrices, translation in row 3). TL points
// of the mirror pass rebuilt with its pinhole map into Main source coordinates (x right, y up, z ahead) by
// A*p + b (A, b from inv(M_mirror)*M_main); the driver reflects them across the car's glass for each eye.
// Out: fx, fy, cx, cy, TL depth dc, e0, then A|b row-major 3x4.
static bool mirrorCamera(const SceneSnapshot&mainS,const SceneSnapshot&m,float out[18]){float p[16],v[4],a[16],b[16];std::memcpy(p,m.projection_bits,64);std::memcpy(v,m.viewport_bits,16);std::memcpy(a,m.matrix_bits,64);std::memcpy(b,mainS.matrix_bits,64);
 for(unsigned i:{1u,2u,3u,4u,6u,7u,11u,12u,13u})if(p[i]!=0)return false;if(p[15]!=1||p[0]<=0||p[5]>=0||!(v[0]>0)||!(v[1]>0))return false;
 const double pin[4]={v[0]*.5*p[0],-v[1]*.5*p[5],v[2]+v[0]*.5*(1-p[8])+.01,v[3]+v[1]*.5*(1-p[9])+.01};
 // inv(M_mirror) for row vectors: [R^-1 0; -T R^-1 1]
 double R[3][3],Ri[3][3];for(int r=0;r<3;++r)for(int c=0;c<3;++c)R[r][c]=a[r*4+c];
 const double det=R[0][0]*(R[1][1]*R[2][2]-R[1][2]*R[2][1])-R[0][1]*(R[1][0]*R[2][2]-R[1][2]*R[2][0])+R[0][2]*(R[1][0]*R[2][1]-R[1][1]*R[2][0]);if(!(std::fabs(det)>1e-6))return false;
 for(int r=0;r<3;++r)for(int c=0;c<3;++c){const int r1=(c+1)%3,r2=(c+2)%3,c1=(r+1)%3,c2=(r+2)%3;Ri[r][c]=(R[r1][c1]*R[r2][c2]-R[r1][c2]*R[r2][c1])/det;}
 double inv[4][4]{};for(int r=0;r<3;++r)for(int c=0;c<3;++c)inv[r][c]=Ri[r][c];for(int c=0;c<3;++c){double s=0;for(int k=0;k<3;++k)s-=a[12+k]*Ri[k][c];inv[3][c]=s;}inv[3][3]=1;
 double rel[4][4]{};for(int r=0;r<4;++r)for(int c=0;c<4;++c){double s=0;for(int k=0;k<4;++k)s+=inv[r][k]*b[k*4+c];rel[r][c]=s;}
 float depth[2]{};if(!fast_read::copy(depth,m.eagl+0xdc,8))return false;
 for(int i=0;i<4;++i)out[i]=float(pin[i]);out[4]=depth[0];out[5]=depth[1];
 // Column form A = rel^T, b = row 3, in the matrices' camera space (looking down -z); TL source space has +z ahead,
 // so A_src = D A D, b_src = D b with D = diag(1, 1, -1).
 const double sgn[3]={1,1,-1};for(int r=0;r<3;++r){for(int c=0;c<3;++c)out[6+r*4+c]=float(sgn[r]*rel[c][r]*sgn[c]);out[6+r*4+3]=float(sgn[r]*rel[3][r]);}
 for(int i=0;i<18;++i)if(!std::isfinite(out[i]))return false;return true;}
struct PerfAcc{U64 owners=0,flips=0,frames=0,reads=0,hookTicks=0,backendTicks=0,tagTicks[PerfTags]{},tagCalls[PerfTags]{};double mainMs=0,flipMs=0,frameMs=0,stageMs[FlipStages]{};};
static PerfAcc perf[2];static U64 mainReadStart=0,tscStart=0;static LARGE_INTEGER qpcStart{},lastFlipEntry{};
static graph_reason::Tally graphTally;
// An owner whose frame had no recognised geometry is skipped, not treated as a backend failure.
static U64 ownerAppended=0,emptyOwners=0;
// Main-closure failure counts: camera, link, gate, union, backend owner, bound, source, lifecycle.
static U64 closureFail[8]{};
// Preview (modes 1, 2): a Main the backend cannot take is only left out of the eyes (the headset holds the last image, then
// shows the game on the 2D panel) and the next Main starts afresh: its begin refused, a gate/union/query hook of it failing,
// its End refused, its closure invalid, its End missing at Flip, a Main inside it. The diagnostic (mode 0) stops at the first
// such fault, as do faults of the hook bookkeeping itself (scope depth, program stack) in every mode. drops[]: how often each.
enum Drop:unsigned{DropBeginLifecycle,DropBeginGate,DropBeginUnion,DropBeginBackend,DropGateClosure,DropGateBudget,DropQueryCamera,DropUnionQuery,DropUnionWrite,DropBackendEnd,DropClosure,DropMissingEnd,DropNestedMain,DropCount};
static const char*const DropNames[DropCount]{"owner begin rejected (lifecycle)","owner begin rejected (gate)","owner begin rejected (union)","owner begin rejected (backend)","gate closure failed","gate budget exceeded","query camera mismatch","union query mismatch","union write failed","backend end rejected","owner closure invalid","owner missing End before Flip","nested main owner"};
static U64 drops[DropCount]{};static float nearestOpponent=-1; // last Main: the nearest opponent's centre from the car's (game units), -1 none
static unsigned dropStreak=0,dropStreakMax=0;static bool ownerDropped=false;static const char*lastDrop="";
static void dropOwner(Drop why);
// TL reprojection mode ([Dx11] VrTlEyes): the driver redraws final TL batches, so the
// whitelist program/producer/base/link proofs are skipped; Main, HUD and visibility gates stay.
static bool tlMode=false,flatMode=false; // flatMode: [Preview] Mode=3, the flat game with dynamic reflections (no eyes, the game keeps its camera)

static U64 pendHook=0,pendBackend=0,pendTag[PerfTags]{},pendCalls[PerfTags]{};static unsigned ownersAtFlip=0;static bool raceFlip=false;
static unsigned perfMode(){return fast_read::enabled?1u:0u;}
static U64 tsc(){return __builtin_ia32_rdtsc();}
static nfs5_live::Config runtimeConfig;static nfs5_owner_camera::Key cameraKey{};
static bool foreground(){DWORD p=0;GetWindowThreadProcessId(GetForegroundWindow(),&p);return p==GetCurrentProcessId();}
static bool keyEdge(unsigned key){static bool was[256]{};const SHORT state=GetAsyncKeyState(key);const bool active=foreground();const bool down=active&&(state&0x8000);const bool edge=active&&((state&1)||(down&&!was[key]));was[key]=down;return edge;}
static float profileFloat(const wchar_t*key,float fallback,float low,float high){wchar_t value[64]{};GetPrivateProfileStringW(L"VR",key,L"",value,64,Ini);if(!value[0])return fallback;wchar_t*end=nullptr;const float result=std::wcstof(value,&end);return end&&!*end&&std::isfinite(result)&&result>=low&&result<=high?result:fallback;}
static bool configureBackend(){configuredMode=GetPrivateProfileIntW(L"Preview",L"Mode",0,Ini);flatMode=configuredMode==3;if(configuredMode>3)return false;captureOwners=GetPrivateProfileIntW(L"Preview",L"CaptureOwners",12,Ini);previewSeconds=GetPrivateProfileIntW(L"Preview",L"Seconds",0,Ini);snapshotOwner=GetPrivateProfileIntW(L"Preview",L"SnapshotOwner",0,Ini);autoArm=GetPrivateProfileIntW(L"Preview",L"AutoArm",0,Ini)!=0;
 fovEnabled=GetPrivateProfileIntW(L"VR",L"WidenFov",1,Ini)!=0;camFollow=GetPrivateProfileIntW(L"VR",L"CameraFollow",1,Ini)!=0;fovDllWrite=GetPrivateProfileIntW(L"VR",L"WidenFovDll",0,Ini)!=0;simYaw=profileFloat(L"SimYaw",0,-90,90);for(int i=0;i<3;++i){static const wchar_t*const k[3]{L"SimHeadX",L"SimHeadY",L"SimHeadZ"};simHead[i]=profileFloat(k[i],0,-5,5);} /* desktop tests: the simulated head position (m; x right, y up, z back) */simMotion=GetPrivateProfileIntW(L"VR",L"SimMotion",0,Ini)!=0;tickTrace=GetPrivateProfileIntW(L"VR",L"TickTrace",0,Ini)!=0;uncapEnabled=GetPrivateProfileIntW(L"VR",L"Uncap",1,Ini)!=0;interpTestMode=GetPrivateProfileIntW(L"VR",L"InterpTest",0,Ini);interpTest=interpTestMode==1;interpEnabled=GetPrivateProfileIntW(L"VR",L"Interpolate",1,Ini)!=0;watchMode=GetPrivateProfileIntW(L"VR",L"WatchCamera",0,Ini);paceHz=GetPrivateProfileIntW(L"VR",L"PaceHz",0,Ini);cockpitLevel=GetPrivateProfileIntW(L"VR",L"CockpitLevel",1,Ini)!=0;autoEyePoint=GetPrivateProfileIntW(L"VR",L"AutoEyePoint",1,Ini)!=0;lodScale=profileFloat(L"LodScale",4.f,.5f,8.f);mirrorDistK=profileFloat(L"MirrorDistance",1.f,.1f,2.f);viewDistK=profileFloat(L"ViewDistance",1.5f,1.f,3.f);sceneLodK=profileFloat(L"SceneLod",2.f,1.f,4.f);fixReflections=GetPrivateProfileIntW(L"VR",L"FixReflections",1,Ini)!=0;mouseLook=GetPrivateProfileIntW(L"Preview",L"MouseLook",0,Ini)!=0;reflectionSides=int(GetPrivateProfileIntW(L"VR",L"ReflectionSides",0,Ini));reflectionUpSign=int(GetPrivateProfileIntW(L"VR",L"ReflectionUpSign",-1,Ini))<0?-1:1;chaseLookAt=GetPrivateProfileIntW(L"VR",L"ChaseLookAt",1,Ini)!=0;watchCameraIni=watchMode!=0;mirrorOnCar=GetPrivateProfileIntW(L"VR",L"MirrorOnCar",0,Ini)!=0;{const int sm=GetPrivateProfileIntW(L"VR",L"SideMirrors",1,Ini);sideMirrors=sm!=0;sideMirrorsBoth=sm==2;wchar_t enhanced[MAX_PATH]{},z[32]{};GetPrivateProfileStringW(L"Dx11",L"VrSideMirrorZoom",L"",z,32,vrdiag::gameFile(enhanced,L"nfs5_enhanced.ini"));const double zoom=z[0]?_wtof(z):2.5;sideMirrorZoom=zoom>=1&&zoom<=8?zoom:2.5;} /* manual placement; by default the driver tracks the glass ([Dx11] VrCarMirror) */
 {wchar_t s[96]{};GetPrivateProfileStringW(L"VR",L"MirrorCenter",L"",s,96,Ini);float v[3];if(swscanf(s,L"%f,%f,%f",v,v+1,v+2)==3)std::memcpy(mirrorCenter,v,12);
  GetPrivateProfileStringW(L"VR",L"MirrorSize",L"",s,96,Ini);if(swscanf(s,L"%f,%f",v,v+1)==2)std::memcpy(mirrorSize,v,8);mirrorPitch=profileFloat(L"MirrorPitch",-8.4f,-60,60);}nearTarget=profileFloat(L"CockpitNearBase",.38f,.36f,.5f);simPitch=profileFloat(L"SimPitch",0,-60,60);fast_read::enabled=GetPrivateProfileIntW(L"Preview",L"FastRead",1,Ini)!=0&&fast_read::install();tlMode=GetPrivateProfileIntW(L"Dx11",L"VrTlEyes",0,vrdiag::gamePaths().ini)!=0;reflectionFaces=GetPrivateProfileIntW(L"Dx11",L"VrReflectionFaces",1,vrdiag::gamePaths().ini)!=0;if(!GetPrivateProfileIntW(L"Dx11",L"VrDynamicReflections",1,vrdiag::gamePaths().ini))reflectionSides=0; /* reflections off: no side passes either */QueryPerformanceCounter(&qpcStart);tscStart=__builtin_ia32_rdtsc();
 if(flatMode){QueryPerformanceFrequency(&clockFrequency);return true;} // no eyes: the consumer stays unconfigured
 runtimeConfig={};runtimeConfig.enabled=1;runtimeConfig.mode=configuredMode;runtimeConfig.width=GetPrivateProfileIntW(L"Preview",L"EyeWidth",768,Ini);runtimeConfig.height=GetPrivateProfileIntW(L"Preview",L"EyeHeight",576,Ini); /* Mode 2 eye size (headset-like GPU load tests) */runtimeConfig.samples=GetPrivateProfileIntW(L"VR",L"EyeSamples",2,Ini);if(runtimeConfig.samples!=1&&runtimeConfig.samples!=2)runtimeConfig.samples=4; /* eye MSAA ([VR] EyeSamples 1/2/4): 2 saves GPU on heavy tracks */runtimeConfig.maxRenderedOwners=12;runtimeConfig.session=captureId;
 runtimeConfig.positionUnitsPerMeter=profileFloat(L"PositionUnitsPerMeter",1,.0001f,10000);runtimeConfig.eyeNear=profileFloat(L"Near",.05f,.001f,10);runtimeConfig.eyeFar=profileFloat(L"Far",3000,100,100000);runtimeConfig.renderScale=profileFloat(L"RenderScale",.75f,.25f,1.5f);runtimeConfig.hudWidthMeters=profileFloat(L"HUDWidth",2,.3f,4);runtimeConfig.hudDistanceMeters=profileFloat(L"HUDDistance",1.5f,.5f,5);
 static_assert(sizeof(runtimeConfig.outputDirectory)==sizeof(Root));std::memcpy(runtimeConfig.outputDirectory,Root,sizeof(Root));QueryPerformanceFrequency(&clockFrequency);return nlConfigure(&runtimeConfig,sizeof(runtimeConfig))==nfs5_live::Ok;
}
static const char*reason="waiting for renderer";
static U64 nextMain=0,nextProgram=0,nextProducer=0,nextProof=0,nextDraw=0;
static U64 knownPrograms=0,unknownPrograms=0,knownProducers=0,unknownProducers=0,knownBases=0,unknownBases=0;
static U64 failures[12]{},appendStatus[12]{},gateTotal=0,unionPromoted=0;
static nfi_link::State<> linkState;static nfi_link::Pass currentPass{};
static bool linkRead(void*u,U32 p,void*out,std::size_t n)noexcept{++sourceReads;sourceBytes+=n;return indexed_lab::read(u,p,out,n);}
static nfi_link::Reader linkReader{nullptr,linkRead};
static nfs5_gate::Recorder gateRecorder;static nfs5_gate::Event*gateEvents=nullptr;
static nfs5_gate::Owner gateOwner{};static SceneSnapshot gateCamera{};static SceneSnapshot mainScene{};static bool mainSceneValid=false; // this frame's Main camera (mirror portal)
static nfs5_live_lifecycle::Controller lifecycle;static nfs5_live_union::Recorder unionRecorder;
static nfs5_live::Owner liveOwner{};static bool backendOwner=false,backendBound=false;
// The current Main is not shown (once per Main: its backend owner is aborted, nothing more goes to it).
static void dropOwner(Drop why){++drops[why];lastDrop=DropNames[why];if(configuredMode==0){pendingStop=true;reason=DropNames[why];}if(ownerDropped)return;ownerDropped=true;if(backendOwner&&nlAbort)nlAbort(captureId,liveOwner.identity.ownerSerial);backendOwner=backendBound=false;}
// FOV widening: the game rebuilds its perspective every frame from these current/target/
// baseline half-angles (degrees; same fields the earlier OpenGL prototype drove), and the
// widescreen patch keeps its source half-FOV at nfs5.dll+0x6080. Widened to cover both eyes only while the head turns
// the camera (cockpit, chase views): cameras the game directs (replays and the like) keep the game's own window, zooms
// included, and what lies in it is drawn in stereo.
static constexpr U32 FovFields[4]={0x627eb8,0x627ec0,0x627ed8,0x627ef8};
static float fovOriginal[5]{},fovWritten[5]{};static bool fovOwned=false;static U32 fovDll=0;
static float eyeNeedTan(){if(!mainAspect)return 0;float need=0;for(const auto&e:liveOwner.eyes){const float*c=e.clipFromEye;if(!(c[0]>0)||!(c[5]>0))return 0;
 const float x=std::fmax(std::fabs((-1-c[2])/c[0]),std::fabs((1-c[2])/c[0])),y=std::fmax(std::fabs((1-c[6])/c[5]),std::fabs((-1-c[6])/c[5]));need=std::fmax(need,std::fmax(x,y*mainAspect));}
 return std::isfinite(need)?need:0;}
// The front end's REPLAY variable (0x657424): non-zero while a replay plays (2 for a saved one), 0 in a race.
static bool replay(){return indexed_lab::word(0x657424)!=0;}
static bool camOwned=false;static bool chaseView();static void restoreFov();
static float*fovField(unsigned i){return reinterpret_cast<float*>(std::uintptr_t(i<4?FovFields[i]:fovDll));}
static void applyFov(){if(!fovEnabled||!armed||stopped||indexed_lab::word(0x627e80)<0x10000)return;if(!(camOwned||chaseView())){restoreFov();return;}const float need=eyeNeedTan();if(need<=0)return;
 const float half=std::fmin(80.f,float(std::atan(need)*57.29577951308232)+1.f);if(!fovDll&&fovDllWrite){const auto m=GetModuleHandleW(L"nfs5.dll");fovDll=m?U32(reinterpret_cast<std::uintptr_t>(m))+0x6080:0;}
 for(unsigned i=0;i<5;++i){if(i==4&&!fovDll)break;float current=0;if(!fast_read::copy(&current,U32(reinterpret_cast<std::uintptr_t>(fovField(i))),4)||!std::isfinite(current)||current<10||current>89)return;
  if(!fovOwned||current!=fovWritten[i])fovOriginal[i]=current;}
 for(unsigned i=0;i<5;++i){if(i==4&&!fovDll)break;*reinterpret_cast<volatile float*>(fovField(i))=half;fovWritten[i]=half;}fovOwned=true;}
// Camera follow (TL mode): the game builds its own camera from these per-frame inputs, so
// visibility, sky and sound all follow the head (same fields the OpenGL prototype drove):
// car 0x627E80, mode 0x627F3C (1 = externally driven), angles 0x627ECC (pitch,yaw,roll deg),
// position offset 0x5CF620. Eyes are then located against the committed pose by the backend.
static constexpr U32 CarSlot=0x627e80,CameraMode=0x627f3c,CameraAngles=0x627ecc,CameraOffset=0x5cf620;
using CameraHeadFn=U32(__stdcall*)(float*,U32);using CameraCommitFn=U32(__stdcall*)();using CameraUsedFn=U32(__stdcall*)(U32);static CameraHeadFn nlCameraHead=nullptr;static CameraCommitFn nlCameraCommit=nullptr;static CameraUsedFn nlSetHudRacing=nullptr;using PreviewHeadFn=U32(__stdcall*)(const float*);static PreviewHeadFn nlSetPreviewHead=nullptr; // desktop check: the simulated head, so the cockpit HUD panels stay in the car // same signature: U32(U32)
static CameraUsedFn nlCameraUsed=nullptr;
// C key: index 0x627F3E steps through the 4-entry view table {0 cockpit,1,2 chase,3 far chase};
// 0x465A60(player) is the game's own view switch. View 1 is the view camera follow drives.
static constexpr U32 ViewIndex=0x627f3e,CycleView=0x465a60;using CycleViewFn=void(__cdecl*)(int);
static U32 camCar=0,lastMainFlip=0;static short camOldMode=0,camIndex=0;static U64 viewSkips=0,viewRestores=0;
static short viewIndex(){short i=0;fast_read::copy(&i,ViewIndex,2);return i;}
static float camBase[3]{},camBaseOffset[3]{},camAngles[3]{},camOffset[3]{};
// VR cockpit: the car's base view angles tilt a flat-screen view onto the dash (356 4.2, 550 9.6 degrees
// down); with a headset they tilt the world, so head angles start from level ([VR] CockpitLevel). The
// base position stays (each car's eye point); a per-car seat adjustment (right grip + right stick,
// up/down = height, left/right = back/forward) is kept in [VR] Seat <car name>=up,forward metres.
// Without a saved seat it starts from the offline eye point of the car (eye_points_table.hpp: the driver
// model's head height, the 356_1's distance behind the wheel, over a low open-car screen), since the game's
// offsets sit 5-8 cm off the driver on some cars; [VR] AutoEyePoint=0 keeps the game's.
// The car is known by its name (car+0x760: the .sim file's first field, e.g. "1991 965 T coupe 3.3L"; tools/car_list.py
// maps it to its model and body style); a car without one in the tables (a mod) goes by its base offset as before:
// [VR] Seat<base offset>, which is also read when a named car has no seat of its own yet (seats saved before names).
static float seatAdjust[2]{};static char seatKey[96]{},carName[64]{};static float carHalf[3]{};
static bool readCarName(U32 car,char out[64]){out[0]=0;U32 p=0;if(car<0x10000||!fast_read::copy(&p,car+0x760,4)||p<0x10000||!fast_read::copy(out,p,63))return false;out[63]=0;
 for(unsigned i=0;out[i];++i)if(static_cast<unsigned char>(out[i])<32||static_cast<unsigned char>(out[i])>126){out[0]=0;return false;}return out[0]!=0;}
static bool readSeat(const char*k,float&up,float&fwd){wchar_t key[96]{},value[64]{};MultiByteToWideChar(CP_ACP,0,k,-1,key,96);GetPrivateProfileStringW(L"VR",key,L"",value,64,Ini);return swscanf(value,L"%f,%f",&up,&fwd)==2&&std::isfinite(up)&&std::isfinite(fwd);}
static void loadSeat(){const U32 car=indexed_lab::word(CarSlot);const bool named=readCarName(car,carName);if(!fast_read::copy(carHalf,car+0x3a8,12)||!std::isfinite(carHalf[1]))carHalf[0]=carHalf[1]=carHalf[2]=0;
 char offsetKey[64];std::snprintf(offsetKey,sizeof offsetKey,"Seat%+.3f%+.3f%+.3f",camBaseOffset[0],camBaseOffset[1],camBaseOffset[2]);
 const auto*namedEye=named?eye_points::FindNamed(carName,carHalf[1]):nullptr;
 if(namedEye){std::snprintf(seatKey,sizeof seatKey,"Seat %s",carName);for(size_t n=std::strlen(seatKey);n&&seatKey[n-1]==' ';)seatKey[--n]=0;}else std::snprintf(seatKey,sizeof seatKey,"%s",offsetKey); // ini keys lose trailing spaces
 seatAdjust[0]=seatAdjust[1]=0;float up=0,fwd=0;const bool saved=readSeat(seatKey,up,fwd)||(namedEye&&readSeat(offsetKey,up,fwd)); // a saved seat always wins
 bool eye=false;if(!saved&&autoEyePoint){if(namedEye){eye_points::NamedSeat(*namedEye,camBaseOffset,carHalf[1],up,fwd);eye=true;}else if(const auto*e=eye_points::Find(camBaseOffset)){up=e->up;fwd=e->forward;eye=true;}}
 if(saved||eye){seatAdjust[0]=std::fmax(-.3f,std::fmin(.3f,up));seatAdjust[1]=std::fmax(-.3f,std::fmin(.3f,fwd));}}
static void saveSeat(){if(!seatKey[0])return;wchar_t key[96]{},value[64]{};MultiByteToWideChar(CP_ACP,0,seatKey,-1,key,96);std::swprintf(value,64,L"%.3f,%.3f",seatAdjust[0],seatAdjust[1]);WritePrivateProfileStringW(L"VR",key,value,Ini);}
static short cameraMode(){short m=0;fast_read::copy(&m,CameraMode,2);return m;}
static bool readFloats(U32 a,float*out){return fast_read::copy(out,a,12)&&std::isfinite(out[0])&&std::isfinite(out[1])&&std::isfinite(out[2]);}
static void writeFloats(U32 a,const float*v){for(unsigned i=0;i<3;++i)reinterpret_cast<volatile float*>(std::uintptr_t(a))[i]=v[i];}
static void releaseCamera(){if(!camOwned)return;camOwned=false;float a[3],o[3];
 if(indexed_lab::word(CarSlot)!=camCar||cameraMode()!=1||!readFloats(CameraAngles,a)||!readFloats(CameraOffset,o)||std::memcmp(a,camAngles,12)||std::memcmp(o,camOffset,12))return; // game owns it again
 writeFloats(CameraAngles,camBase);writeFloats(CameraOffset,camBaseOffset);*reinterpret_cast<volatile short*>(std::uintptr_t(CameraMode))=camOldMode;}
static bool ownCamera(){const U32 car=indexed_lab::word(CarSlot);const short mode=cameraMode();
 if(car<0x10000||(mode!=0&&mode!=1)||!readFloats(CameraAngles,camBase)||!readFloats(CameraOffset,camBaseOffset))return false;
 for(float v:camBaseOffset)if(std::fabs(v)>10)return false;
 if(car!=camCar||!seatKey[0])loadSeat();camCar=car;camOldMode=mode;camIndex=viewIndex();std::memcpy(camAngles,camBase,12);std::memcpy(camOffset,camBaseOffset,12);*reinterpret_cast<volatile short*>(std::uintptr_t(CameraMode))=1;camOwned=true;return true;}
struct Written{U32 serial=0;float angles[3]{};bool valid=false;};static Written written[4];static unsigned writtenNext=0;static U32 simSerial=0;
static void recordWritten(U32 serial,const float*a){auto&w=written[writtenNext++%4];w.serial=serial;std::memcpy(w.angles,a,12);w.valid=true;}
// Head pose for camera follow, relative to the seated anchor (x,y,z,w quaternion, metres; XR axes):
// the headset in Mode 1, the Sim* settings in Mode 2 tests.
// Mouse look for the desktop check mode ([Preview] MouseLook, Mode 2): hold the right button and move the mouse to
// turn the head, with Shift to move it sideways and up/down; the middle button resets. The cursor is held in place.
static bool lookHeld=false,lookMiddle=false;static float lookYaw=0,lookPitch=0,lookX=0,lookY=0,lookZ=0;static POINT lookAnchor{};
static void updateMouseLook(){HWND wnd=GetForegroundWindow();DWORD pid=0;GetWindowThreadProcessId(wnd,&pid);const bool ours=pid==GetCurrentProcessId();
 const bool right=ours&&(GetAsyncKeyState(VK_RBUTTON)&0x8000),middle=ours&&(GetAsyncKeyState(VK_MBUTTON)&0x8000);
 if(middle&&!lookMiddle)lookYaw=lookPitch=lookX=lookY=lookZ=0;lookMiddle=middle;
 POINT p{};if(!GetCursorPos(&p)){lookHeld=false;return;}
 if(!right){lookHeld=false;return;}if(!lookHeld){RECT rc{};if(GetClientRect(wnd,&rc)){POINT c{(rc.left+rc.right)/2,(rc.top+rc.bottom)/2};ClientToScreen(wnd,&c);SetCursorPos(c.x,c.y);lookAnchor=c;}else lookAnchor=p;lookHeld=true;return;} /* from the window centre: never stuck at a screen edge */
 const float dx=float(p.x-lookAnchor.x),dy=float(p.y-lookAnchor.y);if(dx==0&&dy==0)return;
 if((GetAsyncKeyState(VK_SHIFT)&0x8000)&&(GetAsyncKeyState(VK_CONTROL)&0x8000))lookZ=std::fmax(-.6f,std::fmin(.6f,lookZ+dy*.0008f)); /* Ctrl+Shift: forward (drag up) / back; head z is backward */
 else if(GetAsyncKeyState(VK_SHIFT)&0x8000){lookX=std::fmax(-.4f,std::fmin(.4f,lookX+dx*.0008f));lookY=std::fmax(-.3f,std::fmin(.3f,lookY-dy*.0008f));}
 else{lookYaw=std::fmax(-120.f,std::fmin(120.f,lookYaw+dx*.12f));lookPitch=std::fmax(-80.f,std::fmin(80.f,lookPitch-dy*.12f));}
 SetCursorPos(lookAnchor.x,lookAnchor.y);}
static bool currentHead(float head[7]){head[0]=head[1]=head[2]=head[4]=head[5]=head[6]=0;head[3]=1;
 if(configuredMode==1)return nlCameraHead&&nlCameraHead(head,7)==nfs5_live::Ok;
 if(mouseLook)updateMouseLook();
 const bool look=mouseLook&&(lookYaw!=0||lookPitch!=0||lookX!=0||lookY!=0||lookZ!=0);
 if(!testHead&&!simMotion&&simYaw==0&&simPitch==0&&simHead[0]==0&&simHead[1]==0&&simHead[2]==0&&!look)return false;float yaw=simYaw+lookYaw,pitch=simPitch+lookPitch;head[4]=lookX+simHead[0];head[5]=lookY+simHead[1];head[6]=lookZ+simHead[2];if(simMotion){const float s=float(GetTickCount64()-armedAt)/1000.f;yaw=25*std::sin(6.2831853f*s/3.f);pitch=10*std::sin(6.2831853f*s/2.3f);head[4]=.1f*std::sin(6.2831853f*s/2.7f);}
 const auto q=game_pose::mul(game_pose::axis(1,yaw*.017453292519943295f),game_pose::axis(0,pitch*.017453292519943295f));head[0]=q.x;head[1]=q.y;head[2]=q.z;head[3]=q.w;return true;}
// The head pose as the game camera takes it. Mirror mode (0x65742C, a mirrored track) draws the world with its x negated
// (Mf = diag(-1,1,1)): a camera turned left shows what lies to the right. So the camera gets Mf H Mf, the head mirrored -
// yaw and roll negated (the quaternion's y and z), x negated - and shows what lies where the head looks. The eyes keep the
// head pose itself: they are located against the image, which is already mirrored.
static void cameraHead(const float head[7],float out[7]){std::memcpy(out,head,28);if(!indexed_lab::word(0x65742c))return;out[1]=-out[1];out[2]=-out[2];out[4]=-out[4];}
static void applyCamera(){if(!camFollow||!armed||stopped)return;if(flips-lastMainFlip>30||replay()){releaseCamera();return;} // replays: the game's cameras, bumper (0) included
 if(camOwned){float a[3],o[3];const bool ours=indexed_lab::word(CarSlot)==camCar&&readFloats(CameraAngles,a)&&readFloats(CameraOffset,o)&&!std::memcmp(a,camAngles,12)&&!std::memcmp(o,camOffset,12);
  const short mode=cameraMode(),index=viewIndex();
  if(!ours||mode!=1||index!=camIndex){camOwned=false;
   // Never leave head-adjusted angles/offset behind: the next view or a later re-own would take them as the base.
   if(ours){writeFloats(CameraAngles,camBase);writeFloats(CameraOffset,camBaseOffset);++viewRestores;}
   // C pressed in the cockpit lands on view 1, which is what camera follow already shows: switch once more (chase).
   if(ours&&mode==1&&index!=camIndex){reinterpret_cast<CycleViewFn>(std::uintptr_t(CycleView))(0);++viewSkips;}
   return;}}
 if(!camOwned&&!ownCamera())return;
 float head[7];const bool have=currentHead(head);
 float angles[3],offset[3];std::memcpy(angles,camBase,12);std::memcpy(offset,camBaseOffset,12);
 if(have){float h[7];cameraHead(head,h);const float zero[3]{},meters[3]{h[4],h[5]+seatAdjust[0],h[6]-seatAdjust[1]};const float*base=cockpitLevel?zero:camBase;float o[3];game_pose::toGameAngles({h[0],h[1],h[2],h[3]},0,base,angles);game_pose::toGameOffset(meters,zero,0,base,o);
  const float reach=configuredMode==1?.75f:5.f; // desktop tests may set the simulated head (SimHeadX/Y/Z) further than a seated player reaches
  for(unsigned i=0;i<3;++i)offset[i]=camBaseOffset[i]+std::fmax(-reach,std::fmin(reach,o[i]*runtimeConfig.positionUnitsPerMeter));}
 for(unsigned i=0;i<3;++i)if(!std::isfinite(angles[i])||!std::isfinite(offset[i]))return;
 writeFloats(CameraAngles,angles);writeFloats(CameraOffset,offset);std::memcpy(camAngles,angles,12);std::memcpy(camOffset,offset,12);
 U32 serial=0;if(have)serial=configuredMode==1?(nlCameraCommit?nlCameraCommit():0):++simSerial;recordWritten(serial,angles);if(configuredMode!=1&&nlSetPreviewHead)nlSetPreviewHead(have?head:nullptr);}
// The game rebuilds its camera from the angle fields only on some frames (about 1 in 9 Mains
// still use the previous flip's angles), so the head pose the eyes must be located against
// is the one the camera was actually built from. Measured: camera rotation relative to the car
// = Rz(-roll)*Ry(yaw)*Rx(pitch)*diag(1,1,-1), view R[r][c]=A[c*4+r], car C row-major at
// car+0x364 (read at an earlier Main by up to two frames, so recent car frames are searched).
static float carFrames[3][9]{};static bool carValid[3]{};static unsigned carNext=0;static Written heldWritten{};static U64 camMatch[7]{}; // lag 0..3, held (paused), none, intro (not owned)
static void gameCameraRotation(const float*a,double out[3][3]){const double d=.017453292519943295,p=a[0]*d,y=a[1]*d,r=-a[2]*d;const double cp=std::cos(p),sp=std::sin(p),cy=std::cos(y),sy=std::sin(y),cr=std::cos(r),sr=std::sin(r);
 const double X[3][3]{{1,0,0},{0,cp,-sp},{0,sp,cp}},Y[3][3]{{cy,0,sy},{0,1,0},{-sy,0,cy}},Z[3][3]{{cr,-sr,0},{sr,cr,0},{0,0,1}};double zy[3][3]{};
 for(int i=0;i<3;++i)for(int j=0;j<3;++j)for(int k=0;k<3;++k)zy[i][j]+=Z[i][k]*Y[k][j];
 for(int i=0;i<3;++i)for(int j=0;j<3;++j){double s=0;for(int k=0;k<3;++k)s+=zy[i][k]*X[k][j];out[i][j]=j==2?-s:s;}}
// One-shot (InterpTest): the Main view matrix next to the camera block 0x627E80..0x628280 and the
// player car, to find which camera fields the renderer builds its view from.
static void dumpCameraBlock(const SceneSnapshot&s){static unsigned n=0;if(!interpTest||camOwned||!camWritten||++n!=300)return;wchar_t path[MAX_PATH];std::swprintf(path,MAX_PATH,L"%lscamera_block.bin",Root);FILE*f=_wfopen(path,L"wb");if(!f)return;
 unsigned char block[0x400]{};fast_read::copy(block,0x627e80,sizeof block);const U32 car=indexed_lab::word(CarSlot);unsigned char carBytes[0x400]{};if(car)fast_read::copy(carBytes,car+0x300,sizeof carBytes);
 std::fwrite(s.matrix_bits,64,1,f);std::fwrite(s.projection_bits,64,1,f);std::fwrite(block,sizeof block,1,f);std::fwrite(carBytes,sizeof carBytes,1,f);std::fclose(f);}
static void matchCamera(const SceneSnapshot&s){if(!camOwned){++camMatch[6];return;}float a[16],c[9];std::memcpy(a,s.matrix_bits,64);const U32 car=indexed_lab::word(CarSlot);
 if(car&&fast_read::copy(c,car+0x364,36)){std::memcpy(carFrames[carNext%3],c,36);carValid[carNext%3]=true;++carNext;}
 double best=1e9;int bestLag=-1;for(unsigned cl=0;cl<3&&cl<carNext;++cl){const unsigned ci=(carNext-1-cl)%3;if(!carValid[ci])continue;const float*C=carFrames[ci];double rel[3][3];
  for(int i=0;i<3;++i)for(int j=0;j<3;++j){double v=0;for(int k=0;k<3;++k)v+=double(a[k*4+i])*C[j*3+k];rel[i][j]=v;}
  for(unsigned lag=0;lag<4&&lag<writtenNext;++lag){const auto&w=written[(writtenNext-1-lag)%4];if(!w.valid)continue;double h[3][3];gameCameraRotation(w.angles,h);double tr=0;for(int i=0;i<3;++i)for(int k=0;k<3;++k)tr+=rel[i][k]*h[i][k];
   const double e=std::acos(std::fmax(-1.,std::fmin(1.,(tr-1)/2)));if(e<best){best=e;bestLag=int(lag);}}
  // Paused: the camera stays frozen on the last matched angles however many flips pass.
  if(heldWritten.valid){double h[3][3];gameCameraRotation(heldWritten.angles,h);double tr=0;for(int i=0;i<3;++i)for(int k=0;k<3;++k)tr+=rel[i][k]*h[i][k];
   const double e=std::acos(std::fmax(-1.,std::fmin(1.,(tr-1)/2)));if(e<best){best=e;bestLag=4;}}}
 if(bestLag<0||best>.0035){++camMatch[5];return;} // 0.2 degree
 ++camMatch[bestLag];if(bestLag<4)heldWritten=written[(writtenNext-1-unsigned(bestLag))%4];if(configuredMode==1&&heldWritten.serial&&nlCameraUsed)nlCameraUsed(heldWritten.serial);}
// Cockpit near plane: the camera updater loads its near base with `fld [0x5B23F0]` at
// 0x462B8E (shared 0.5 constant) and caches it at 0x627EDC; the cockpit wrapper uses
// base-0.35. Only the instruction's address operand is redirected to cockpitNear (as in the
// verified OpenGL prototype), so the shared constant is never written. 0.38 -> near 0.03.
static constexpr U32 NearInstruction=0x462b8e,NearOperand=0x462b90,NearConstant=0x5b23f0,NearCache=0x627edc;
static float cockpitNear=.5f,nearOriginalCache=0;static bool nearOwned=false;
static bool redirectNear(bool install){unsigned char opcode[2]{};if(!fast_read::copy(opcode,NearInstruction,2)||opcode[0]!=0xd9||opcode[1]!=0x05)return false;
 const LONG original=LONG(NearConstant),replacement=LONG(reinterpret_cast<std::uintptr_t>(&cockpitNear));const LONG from=install?original:replacement,to=install?replacement:original;
 auto*operand=reinterpret_cast<volatile LONG*>(std::uintptr_t(NearOperand));if(*operand!=from)return false;DWORD protection=0,unused=0;
 if(!VirtualProtect(const_cast<LONG*>(operand),4,PAGE_EXECUTE_READWRITE,&protection))return false;const LONG old=InterlockedCompareExchange(operand,to,from);
 VirtualProtect(const_cast<LONG*>(operand),4,protection,&unused);FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(std::uintptr_t(NearInstruction)),6);return old==from;}
// Car light glows (0x43CDD0): per lamp a CARG and a SPIK sprite, one quad facing the camera at the lamp, sent by
// `call 0x59F1D0` at 0x43D46B. The quad is lit * a1 wide and lit * (a1 + L * (a2 / a1 - 1)) long, the long side laid along the
// lamp's second axis as it lies on the screen (lit: how far the lamp faces the camera, times its brightness, [ebp+0x10];
// a1, a2: the lengths of the lamp record's two axes; L: the on-screen distance from the lamp to lamp + axis 2, in metres
// at the lamp's depth). Two things went wrong with it beside the head, and either drew the quad over the whole view for a
// frame (the red flash next to opponents' brake lights):
// 1. The near plane. The renderer adds the sprite's depth key to its vertices' z: z = 1 - near/depth + key/32768, key =
//    -20000 * lit * near / distance^2 (distance to the lamp), and draws nothing whose z falls below 0 - with the game's
//    near plane, no glow nearer than 0.15 m in the cockpit, and less near still for lamps straight ahead. The cockpit
//    near (applyNear: 0.15 -> 0.03 m) let glows 3-15 cm in front of the camera plane through (caught at depths 0.13,
//    0.10, 0.05 m). While the near is ours a glow is sent only if its z with the game's own near would be at least 0, as
//    in the flat game.
// 2. The length L. A lamp a few metres to the side and just in front of the camera plane has its image far outside the
//    picture, where a flat picture stretches without limit, and the half of the lamp that points at the camera plane
//    stretches most: L came to 14 m (a lamp 5.7 m to the side, 16 cm ahead: caught 2026-12-13, past the first rule) and
//    to hundreds of metres, and the quad, as long to both sides of the lamp, came back across the whole view. The game
//    measures that one half only, from the lamp to lamp + axis 2. Here the other half, from the lamp to lamp - axis 2, is
//    measured the same way and the shorter of the two counts: the half that points away from the camera plane stays
//    short. For a lamp in the picture the two halves are nearly one length, so its glow stays as the game made it
//    (tools/glow_check.py: the numbers of a run, and the run that puts the camera at such a place).
static constexpr U32 GlowSubmitCall=0x43d46b,SpriteSubmit=0x59f1d0;static bool glowPatched=false;static U64 glowSkips=0,glowLimits=0,glowHalved=0,glowOdd=0;static float glowLimitMin=1; // status "glowLimits": quads shortened at all / the strongest factor / quads not as read here / quads shortened to less than half
static U64 mainOutcomes[2][9]{};static double cameraSkew[2]{}; // see noteMain
// The glow function's frame, from the sprite object it submits (its [ebp-0x16c]): the lamp and lamp + axis 2 in view space
// ([ebp-0x50], [ebp-0x40]; ahead -z), lit ([ebp+0x10]), the game's own length of axis 1 ([ebp+8]), the lamp in the world
// ([ebp-0x90]), the camera's right and up ([ebp-0xa0], [ebp-0xb0]: they carry view x and y), the quad's corners
// ([ebp-0x1ec], four of x y z w), the depth key ([ebp-0x14]) and the lamp record ([ebp-0x18] - 0x40: axis 1 at +0x10, axis 2
// at +0x20, type at +0x4c).
struct GlowShape{float kept=1,factor=1,along[4]{},axis[3]{};bool limit=false,odd=false,broken=false;};
// The game's square root there (0x43D23B: the float's bits halved, plus 0x1fc00000); both halves are measured with it.
static float glowRoot(float v){std::int32_t b;std::memcpy(&b,&v,4);b=(b>>1)+0x1fc00000;std::memcpy(&v,&b,4);return v;}
static GlowShape glowShape(const char*s){GlowShape g;
 const float*p1=reinterpret_cast<const float*>(s+0x11c),*p2=reinterpret_cast<const float*>(s+0x12c),*lampW=reinterpret_cast<const float*>(s+0xdc),*right=reinterpret_cast<const float*>(s+0xcc),*up=reinterpret_cast<const float*>(s+0xbc),*corner=reinterpret_cast<const float*>(s-0x80);
 const float z1=p1[2],z2=p2[2],z3=2*z1-z2;if(!(z1<0))return g; // a lamp behind the camera plane: the renderer drops it
 if(z2==0){g.broken=true;return g;}
 const float gx=p2[0]/z2-p1[0]/z1,gy=p2[1]/z2-p1[1]/z1,n=std::sqrt(gx*gx+gy*gy);if(!std::isfinite(n)){g.broken=true;return g;}if(!(n>0))return g;
 if(z3<0){const float ox=(2*p1[0]-p2[0])/z3-p1[0]/z1,oy=(2*p1[1]-p2[1])/z3-p1[1]/z1,mine=glowRoot(gx*gx+gy*gy),other=glowRoot(ox*ox+oy*oy);if(other<mine)g.kept=other/mine;}
 if(g.kept>=1)return g; // the other half is no shorter (or lies behind the camera plane)
 // The corners' offsets from the lamp, along the on-screen axis and across it: 4 * (long side)^2 and 4 * (short side)^2 summed.
 float across[3];for(int k=0;k<3;++k){g.axis[k]=(right[k]*gx+up[k]*gy)/n;across[k]=(up[k]*gx-right[k]*gy)/n;}
 double sa=0,sc=0;for(int i=0;i<4;++i){double a=0,c=0;for(int k=0;k<3;++k){const double d=double(corner[i*4+k])-lampW[k];a+=d*g.axis[k];c+=d*across[k];}g.along[i]=float(a);sa+=a*a;sc+=c*c;}
 if(!std::isfinite(sa)||!std::isfinite(sc)){g.broken=true;return g;}
 const double sx=std::sqrt(sa/4),sy=std::sqrt(sc/4),lit=*reinterpret_cast<const float*>(s+0x17c),a1=*reinterpret_cast<const float*>(s+0x174);
 if(std::fabs(sy-lit*a1)>.02*sy+1e-4){g.odd=true;return g;} // not the quad described above: left as it is
 if(!(sx>sy))return g;g.factor=float((sy+g.kept*(sx-sy))/sx);g.limit=g.factor<1;return g;}
// [Test] GlowTrace=1 (test copy only): every glow the game sends, one row in VRLogs\glow_trace.csv - what the glow function
// worked with, the corners as offsets from the lamp along the camera's right and up, and what is done with it here (known:
// the near is ours; flatZ: the z with the game's own near; zNow: the z the renderer will give it; kept: the share of L that
// stays; factor: what the long side is multiplied by). In the flat game ([Preview] Mode=3) the rows are written and nothing
// is changed.
static bool glowTrace=false,glowLimitOn=true;static FILE*glowTraceFile=nullptr; // [Test] GlowLimit=0: the second rule off, to compare
static void glowTraceRow(const char*s,int key,bool known,float flatZ,float zNow,const GlowShape&g){
 if(!glowTraceFile){wchar_t path[MAX_PATH];std::swprintf(path,MAX_PATH,L"%lsglow_trace.csv",RunBase);glowTraceFile=_wfopen(path,L"w");if(!glowTraceFile){glowTrace=false;return;}
  std::fprintf(glowTraceFile,"ms,type,lit,a1,a2,x1,y1,z1,x2,y2,z2,key,flatZ,fov,u0x,u0y,u1x,u1y,u2x,u2y,u3x,u3y,known,zNow,kept,factor,state\n");}
 const float*p1=reinterpret_cast<const float*>(s+0x11c),*p2=reinterpret_cast<const float*>(s+0x12c),*lampW=reinterpret_cast<const float*>(s+0xdc),*right=reinterpret_cast<const float*>(s+0xcc),*up=reinterpret_cast<const float*>(s+0xbc),*corner=reinterpret_cast<const float*>(s-0x80);
 const float lit=*reinterpret_cast<const float*>(s+0x17c);const U32 lamp=*reinterpret_cast<const U32*>(s+0x154)-0x40;float ax[2][3]{};unsigned char type=255;
 if(lamp>=0x10000){fast_read::copy(ax[0],lamp+0x10,12);fast_read::copy(ax[1],lamp+0x20,12);fast_read::copy(&type,lamp+0x4c,1);}
 auto len=[](const float*v){return std::sqrt(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]);};
 std::fprintf(glowTraceFile,"%llu,%u,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%d,%.5f,%.2f",(unsigned long long)GetTickCount64(),unsigned(type),lit,len(ax[0]),len(ax[1]),p1[0],p1[1],p1[2],p2[0],p2[1],p2[2],key,flatZ,fovOwned?fovWritten[0]:0.f);
 for(int i=0;i<4;++i){float d[3],u=0,v=0;for(int k=0;k<3;++k){d[k]=corner[i*4+k]-lampW[k];u+=d[k]*right[k];v+=d[k]*up[k];}std::fprintf(glowTraceFile,",%.4f,%.4f",u,v);}
 std::fprintf(glowTraceFile,",%d,%.5f,%.5f,%.5f,%d\n",known?1:0,zNow,g.kept,g.factor,g.broken?3:g.odd?2:g.limit?1:0);
 static unsigned long long flushed=0;const unsigned long long now=GetTickCount64();if(now-flushed>250){flushed=now;std::fflush(glowTraceFile);}}
static void __fastcall nl_glow_submit(void*sprite,void*,int a,int b){
 // The camera the glow is drawn with is [0x628130]+0x10, near plane at +0x18 (cockpitNear-0.35 in the cockpit, cockpitNear
 // in other views), the key's near at [0x628130]+0xc: both moved by nearOriginalCache-cockpitNear from the game's.
 char*s=static_cast<char*>(sprite);const float depth=-*reinterpret_cast<const float*>(s+0x124);const int key=*reinterpret_cast<const int*>(s+0x158);
 const auto submit=[&]{reinterpret_cast<void(__thiscall*)(void*,int,int)>(std::uintptr_t(SpriteSubmit))(sprite,a,b);};
 const U32 r3d=indexed_lab::word(0x628130),cam=r3d>=0x10000?indexed_lab::word(r3d+0x10):0;float near=0,keyNear=0;
 const auto ours=[](float v){return std::fabs(v-(cockpitNear-.35f))<1e-4f||std::fabs(v-cockpitNear)<1e-4f;};
 const bool read=cam>=0x10000&&fast_read::copy(&near,cam+0x18,4)&&fast_read::copy(&keyNear,r3d+0xc,4),known=nearOwned&&read&&ours(near)&&ours(keyNear);
 const float shift=nearOriginalCache-cockpitNear,flatZ=known&&depth>0?1.f-(near+shift)/depth+float(key)*((keyNear+shift)/keyNear)/32768.f:1.f;
 const GlowShape g=glowShape(s);
 if(glowTrace)glowTraceRow(s,key,known,flatZ,read&&depth>0?1.f-near/depth+float(key)/32768.f:1.f,g);
 if(flatMode){submit();return;} // the flat game: traced only
 if(flatZ<0.f||g.broken){++glowSkips;return;}
 if(g.odd)++glowOdd;
 if(!g.limit||!glowLimitOn){submit();return;}
 ++glowLimits;if(g.factor<.5f)++glowHalved;glowLimitMin=std::fmin(glowLimitMin,g.factor);
 // The long side shortened about the lamp; the function sends the same corners for its second sprite, so they are put back.
 float*corner=reinterpret_cast<float*>(s-0x80),saved[16];std::memcpy(saved,corner,sizeof saved);
 for(int i=0;i<4;++i)for(int k=0;k<3;++k)corner[i*4+k]-=(1-g.factor)*g.along[i]*g.axis[k];
 submit();std::memcpy(corner,saved,sizeof saved);}
static bool patchCall(U32 site,U32 target,const void*hook,bool install);
// The glow hook: with the eyes (armed), whichever camera shows the race; in the flat game only to trace.
static void applyGlow(bool want){if(want==glowPatched)return;if(patchCall(GlowSubmitCall,SpriteSubmit,reinterpret_cast<const void*>(&nl_glow_submit),want))glowPatched=want;}
static void releaseNear(){
 if(!nearOwned)return;nearOwned=false;float cached=0;fast_read::copy(&cached,NearCache,4);
 if(cached==cockpitNear)*reinterpret_cast<volatile float*>(std::uintptr_t(NearCache))=nearOriginalCache;cockpitNear=.5f;redirectNear(false);}
static void applyNear(){if(!camOwned){releaseNear();return;}float cached=0,constant=0;if(!fast_read::copy(&cached,NearCache,4)||!fast_read::copy(&constant,NearConstant,4))return;
 if(!nearOwned){if(constant!=.5f||!std::isfinite(cached)||cached<.35f||cached>2)return;nearOriginalCache=cached;cockpitNear=constant;if(!redirectNear(true))return;nearOwned=true;}
 if(*reinterpret_cast<volatile LONG*>(std::uintptr_t(NearOperand))!=LONG(reinterpret_cast<std::uintptr_t>(&cockpitNear))){nearOwned=false;return;} // changed externally: leave it
 if(cached!=cockpitNear&&cached!=nearOriginalCache)return;cockpitNear=nearTarget;*reinterpret_cast<volatile float*>(std::uintptr_t(NearCache))=nearTarget;}
// Car LOD ([VR] LodScale): 0x439F90 picks each car's LOD (and culls it) from its projected size,
// normalised by `fdivr [0x5B2A8C]` (640.0, shared by 18 other users) at 0x43A2DD. The widened VR FOV
// shrinks every car on screen (focal 417 -> 231 px), so LODs switched and cars vanished at 55% of the
// flat-screen distances. The operand is redirected to our own base * tan(written)/tan(original) * LodScale,
// base being what it pointed at: another patch (SilentPatch's widescreen fix) may already redirect it to its own
// value, which is kept as the base and restored on release (only the original 640 used to be accepted, so the
// scale never applied with that patch installed).
static constexpr U32 LodInstruction=0x43a2dd,LodOperand=0x43a2df; // original operand: 0x5B2A8C
static float lodK=640.f;static bool lodOwned=false;static U32 lodBase=0;
static bool redirectLod(bool install){unsigned char opcode[2]{};if(!fast_read::copy(opcode,LodInstruction,2)||opcode[0]!=0xd8||opcode[1]!=0x3d)return false;
 auto*operand=reinterpret_cast<volatile LONG*>(std::uintptr_t(LodOperand));const LONG ours=LONG(reinterpret_cast<std::uintptr_t>(&lodK)),now=*operand;
 if(install&&now==ours)return true;if(!install&&now!=ours)return false;const LONG to=install?ours:LONG(lodBase);if(install)lodBase=U32(now);
 DWORD protection=0,unused=0;if(!VirtualProtect(const_cast<LONG*>(operand),4,PAGE_EXECUTE_READWRITE,&protection))return false;const LONG old=InterlockedCompareExchange(operand,to,now);
 VirtualProtect(const_cast<LONG*>(operand),4,protection,&unused);FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(std::uintptr_t(LodInstruction)),6);return old==now;}
static void releaseLod(){if(lodOwned&&redirectLod(false))lodOwned=false;}
static void applyLod(){const U32 at=lodOwned?lodBase:indexed_lab::word(LodOperand);float base=0;if(at<0x10000||!fast_read::copy(&base,at,4)||!std::isfinite(base)||base<320.f||base>4000.f)return;
 // (Widescreen needs nothing here: SilentPatch already puts 480*aspect in place of 640 for nfs5.dll's wider FOV.)
 const double fov=fovOwned&&fovOriginal[0]>10&&fovWritten[0]>10?std::tan(fovWritten[0]*.017453292519943295)/std::tan(fovOriginal[0]*.017453292519943295):1.0;
 const float k=float(base*lodScale*fov);if(std::isfinite(k)&&k>=320.f&&k<=40000.f)lodK=k;if(!lodOwned&&redirectLod(true))lodOwned=true;}
// Mirror distance ([VR] MirrorDistance): the mirror view (0x468CA0) draws scenery out to view distance * 1/3
// (min 50 m) via `fmul [0x5B2680]` at 0x468D4B (1/3 is shared by 16 users), so the mirror ended 50-200 m
// back. The operand points at our factor instead (1/3 stock, 1 = as far as the windscreen view).
static constexpr U32 MirrorDistInstruction=0x468d4b,MirrorDistOperand=0x468d4d,MirrorDistConstant=0x5b2680;
static bool mirrorDistOwned=false;
static bool redirectMirrorDist(bool install){unsigned char opcode[2]{};if(!fast_read::copy(opcode,MirrorDistInstruction,2)||opcode[0]!=0xd8||opcode[1]!=0x0d)return false;
 const LONG original=LONG(MirrorDistConstant),replacement=LONG(reinterpret_cast<std::uintptr_t>(&mirrorDistK));const LONG from=install?original:replacement,to=install?replacement:original;
 auto*operand=reinterpret_cast<volatile LONG*>(std::uintptr_t(MirrorDistOperand));if(*operand!=from)return false;DWORD protection=0,unused=0;
 if(!VirtualProtect(const_cast<LONG*>(operand),4,PAGE_EXECUTE_READWRITE,&protection))return false;const LONG old=InterlockedCompareExchange(operand,to,from);
 VirtualProtect(const_cast<LONG*>(operand),4,protection,&unused);FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(std::uintptr_t(MirrorDistInstruction)),6);return old==from;}
static void releaseMirrorDist(){if(mirrorDistOwned&&redirectMirrorDist(false))mirrorDistOwned=false;}
static void applyMirrorDist(){if(!mirrorDistOwned&&mirrorDistK!=1.f/3&&redirectMirrorDist(true))mirrorDistOwned=true;}
// Uncapped rendering: the game simulates at a fixed 64 Hz and its main loop renders only when a
// new 64 Hz tick arrived; otherwise `mov [0x606AAC],edi` at 0x415BB0 sets "skip render" and the
// loop spins (about half the thread). With it removed every loop pass renders the latest sim
// state (the game already does such zero-step renders), so the XR runtime's xrWaitFrame paces
// frames and every frame gets a fresh head pose. Only patched while camera follow owns the race.
static constexpr U32 SkipRenderStore=0x415bb0;static constexpr unsigned char SkipRenderBytes[6]{0x89,0x3d,0xac,0x6a,0x60,0x00},Nops[6]{0x90,0x90,0x90,0x90,0x90,0x90};static bool uncapOwned=false;
static bool patchSkipRender(bool install){unsigned char now[6]{};if(!fast_read::copy(now,SkipRenderStore,6)||std::memcmp(now,install?SkipRenderBytes:Nops,6))return false;
 auto*code=reinterpret_cast<unsigned char*>(std::uintptr_t(SkipRenderStore));DWORD protection=0,unused=0;if(!VirtualProtect(code,6,PAGE_EXECUTE_READWRITE,&protection))return false;
 std::memcpy(code,install?Nops:SkipRenderBytes,6);VirtualProtect(code,6,protection,&unused);FlushInstructionCache(GetCurrentProcess(),code,6);return true;}
static void releaseUncap(){if(uncapOwned&&patchSkipRender(false))uncapOwned=false;}
static bool chaseView(){if(!camFollow||!armed||stopped||camOwned||flips-lastMainFlip>30||indexed_lab::word(CarSlot)<0x10000||replay())return false;const short m=cameraMode();return m>=2&&m<=7;}
static void applyUncap(){if(!uncapEnabled||!(camOwned||chaseView())){releaseUncap();return;}if(!uncapOwned&&patchSkipRender(true))uncapOwned=true;}
// Render hook: the main loop renders through `call 0x4689C0` (thiscall) at 0x415C7A. While
// camera follow owns the race the call goes through nl_render_thunk, so per-frame state can be
// set just before the game builds the frame and restored right after (sim steps run outside).
extern "C" void __cdecl nl_pre_render();extern "C" void __cdecl nl_post_render();extern "C" char nl_render_thunk[];
__asm__(".text\n.globl _nl_render_thunk\n_nl_render_thunk:\n  pushl %ecx\n  call _nl_pre_render\n  popl %ecx\n  movl $0x4689c0, %eax\n  call *%eax\n  call _nl_post_render\n  ret\n");
static constexpr U32 RenderCall=0x415c7a,RenderFunction=0x4689c0;static bool renderHooked=false;static U64 renders=0;
// Redirects the rel32 call at `site` from `target` to `hook` (or back); refuses unexpected bytes.
static bool patchCall(U32 site,U32 target,const void*hook,bool install){unsigned char now[5]{};if(!fast_read::copy(now,site,5)||now[0]!=0xe8)return false;const LONG original=LONG(target-(site+5)),hooked=LONG(reinterpret_cast<std::uintptr_t>(hook)-(site+5));
 LONG rel;std::memcpy(&rel,now+1,4);if(rel!=(install?original:hooked))return false;auto*operand=reinterpret_cast<volatile LONG*>(std::uintptr_t(site+1));DWORD protection=0,unused=0;
 if(!VirtualProtect(const_cast<LONG*>(operand),4,PAGE_EXECUTE_READWRITE,&protection))return false;*operand=install?hooked:original;VirtualProtect(const_cast<LONG*>(operand),4,protection,&unused);FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(std::uintptr_t(site)),5);return true;}
static bool patchRenderCall(bool install){return patchCall(RenderCall,RenderFunction,nl_render_thunk,install);}
static bool inMirrorPass=false; // the game's mirror pass or ours is running (nl_mirror_passes)
// Lens flare (sun object [0x627E5C], 0x460290): the sun is projected by `call 0x539700` at 0x460306 into +0x12C x, +0x130 y,
// +0x134 z, its sprite drawn and, once, a 4x4 reference block of the game's frame read at it; 0x460460 reads the block again
// after the world and the pixels still equal to the reference set the flare's strength. Batches drawn into the eyes do not
// reach that frame (VrDesktopWorld auto), so the flare came and went with whatever the frame last held - through rock, or not
// at all. The driver gets this frame's block (NL_SetSunRect) and draws the batches over it into the frame too, and reads the
// reference exactly. The sky drawn before the sun counts (the reference is the sun over its sky, a canopy or band in front
// of it changes the pixels): the block is sent already before the sky dome (`call 0x45D2E0` at 0x45D695, after the sky's
// own near/far), from the same projection as the game's, and again at the game's own (sunMismatch: frames they differed).
using SunRectFn=U32(__stdcall*)(int,int,U32);static SunRectFn nlSetSunRect=nullptr;
static constexpr U32 SunProjectCall=0x460306,SunProject=0x539700,SkyDomeCall=0x45d695,SkyDome=0x45d2e0;static bool sunPatched=false,skyDomePatched=false;
static int sunEarly[3]{};static U64 sunFrames=0,sunMismatch=0,sunSeen[18]{}; // sunSeen: renders by the sun pixels the game last found unhidden (0..16), [17] off screen
// The reflection and side mirror passes (nl_mirror_passes, sidePass) are the mod's, not the game's, and run the sun too: its
// projection, its reference read (taken there it was the cube's sky, the frame not drawn) and its glare reads. They leave the
// sun object's flare state (+0x12C..+0x1A0) as they found it, and send no block.
struct SunState{U32 sun=0;unsigned char bytes[0x74]{};};
static void saveSun(SunState&s){s.sun=indexed_lab::word(0x627e5c);if(s.sun<0x10000||!fast_read::copy(s.bytes,s.sun+0x12c,sizeof s.bytes))s.sun=0;}
static void restoreSun(const SunState&s){if(s.sun&&indexed_lab::word(0x627e5c)==s.sun)std::memcpy(reinterpret_cast<void*>(std::uintptr_t(s.sun+0x12c)),s.bytes,sizeof s.bytes);}
static void sendSun(U32 sun,const float*out,bool exact){
 // the game's own tests: on screen (0x46030B..0x460367: sprite loaded, 0 <= x < width, 0 <= y < height, z < 1) and the
 // reference still to take (0x4603B5..0x4603CA); the block is at the rounded position less 2 (0x4603D5..0x4603FA)
 const float w=float(int(indexed_lab::word(0x619784))),h=float(int(indexed_lab::word(0x619788)));
 const bool on=indexed_lab::word(sun+0x70)!=0&&out[0]>=0&&out[0]<w&&out[1]>=0&&out[1]<h&&out[2]<1;
 const bool reference=exact&&on&&indexed_lab::word(sun+0x144)==0&&indexed_lab::word(0x5deb18)!=0;
 const int x=on?int(std::lrint(out[0]))-2:0,y=on?int(std::lrint(out[1]))-2:0;
 if(exact){++sunFrames;if(sunEarly[0]!=(on?1:0)||(on&&(sunEarly[1]!=x||sunEarly[2]!=y)))++sunMismatch;}else{sunEarly[0]=on?1:0;sunEarly[1]=x;sunEarly[2]=y;}
 nlSetSunRect(x,y,(on?1u:0u)|(reference?2u:0u));}
static void __fastcall nl_sun_project(void*stack,void*,U32 one,const float*in,float*out){
 reinterpret_cast<void(__thiscall*)(void*,U32,const float*,float*)>(std::uintptr_t(SunProject))(stack,one,in,out);
 if(nlSetSunRect&&!sidePass&&GetCurrentThreadId()==ownerThread&&out)sendSun(U32(reinterpret_cast<std::uintptr_t>(out))-0x12c,out,true);}
static void __fastcall nl_sky_dome(void*sky,void*){
 if(nlSetSunRect&&!sidePass&&GetCurrentThreadId()==ownerThread){sunEarly[0]=-1;const U32 sun=indexed_lab::word(0x627e5c),r3d=indexed_lab::word(0x628130),cam=r3d>=0x10000?indexed_lab::word(r3d+0x10):0,stack=cam>=0x10000?indexed_lab::word(cam+0xc):0;
  if(sun>=0x10000&&stack>=0x10000){float out[8]{}; // as at 0x4602EA: the camera's matrix stack, the sun's direction at +0x11C
   reinterpret_cast<void(__thiscall*)(void*,U32,const float*,float*)>(std::uintptr_t(SunProject))(reinterpret_cast<void*>(std::uintptr_t(stack)),1,reinterpret_cast<const float*>(std::uintptr_t(sun+0x11c)),out);sendSun(sun,out,false);}}
 reinterpret_cast<void(__thiscall*)(void*)>(std::uintptr_t(SkyDome))(sky);}
// The main view's glare test (`call 0x460460` at 0x45D25C), not the mirror's or ours: sunSeen counts its outcome each render.
static constexpr U32 SunGlareCall=0x45d25c,SunGlare=0x460460;static bool sunGlarePatched=false;
static void __fastcall nl_sun_glare(void*sun,void*){reinterpret_cast<void(__thiscall*)(void*)>(std::uintptr_t(SunGlare))(sun);
 if(inMirrorPass||sidePass||!sun)return;const U32 o=U32(reinterpret_cast<std::uintptr_t>(sun));float n=0;unsigned char on=0;
 if(fast_read::copy(&on,o+0x18d,1)&&fast_read::copy(&n,o+0x190,4)&&std::isfinite(n))++sunSeen[on?unsigned(std::fmin(16.f,std::fmax(0.f,n))):17u];}
static void applySunHook(){if(!nlSetSunRect)return;if(!sunGlarePatched&&patchCall(SunGlareCall,SunGlare,reinterpret_cast<const void*>(&nl_sun_glare),true))sunGlarePatched=true;if(!sunPatched&&patchCall(SunProjectCall,SunProject,reinterpret_cast<const void*>(&nl_sun_project),true))sunPatched=true;
 if(sunPatched&&!skyDomePatched&&patchCall(SkyDomeCall,SkyDome,reinterpret_cast<const void*>(&nl_sky_dome),true))skyDomePatched=true;}
static void releaseSunHook(){if(sunGlarePatched&&patchCall(SunGlareCall,SunGlare,reinterpret_cast<const void*>(&nl_sun_glare),false))sunGlarePatched=false;if(skyDomePatched&&patchCall(SkyDomeCall,SkyDome,reinterpret_cast<const void*>(&nl_sky_dome),false))skyDomePatched=false;
 if(sunPatched&&patchCall(SunProjectCall,SunProject,reinterpret_cast<const void*>(&nl_sun_project),false))sunPatched=false;}
extern "C" char nl_lookat_thunk[];
__asm__(".text\n.globl _nl_lookat_thunk\n_nl_lookat_thunk:\n  pushl 20(%esp)\n  pushl 20(%esp)\n  pushl 20(%esp)\n  pushl 20(%esp)\n  pushl 20(%esp)\n  movl $0x464bf0, %eax\n  call *%eax\n  addl $20, %esp\n  pushl %eax\n  pushl 24(%esp)\n  pushl 24(%esp)\n  pushl 24(%esp)\n  pushl 24(%esp)\n  pushl 24(%esp)\n  call _nl_lookat_post\n  addl $20, %esp\n  popl %eax\n  ret\n");
static constexpr U32 LookAtCall=0x46527f,LookAtFunction=0x464bf0;static bool lookAtPatched=false;
// Car reflections (0x445520, R3DSpecularTextureLayer): sphere map of view-space normals, n' = n * Model * View
// with View from `call 0x539F30` at 0x4456CF (returns the top matrix of the view stack in ECX). With the camera
// following the head, reflections turned with the head. That call goes through nl_env_thunk: for the Main view
// (not the mirror pass) it returns View * Mf*H*Mf, the view without the head rotation H (R_live = H*R_base;
// Mf = diag(-1,1,1) on mirrored tracks); projection uses other matrices and is untouched.
extern "C" const float*__cdecl nl_env_view(const void*stack);extern "C" char nl_env_thunk[];
__asm__(".text\n.globl _nl_env_thunk\n_nl_env_thunk:\n  pushl %ecx\n  call _nl_env_view\n  addl $4, %esp\n  ret\n");
static constexpr U32 EnvCall=0x4456cf,EnvFunction=0x539f30;static bool envPatched=false;static float envView[16];
// Dynamic reflection side passes (experimental): the game draws only what its views see, so the reflection cube
// lacks the car's sides. The render (0x4689C0) calls the mirror pass 0x468CA0 (thiscall, no arguments) at
// 0x468AA1; nl_mirror_passes first runs it again with the mirror camera turned 90 degrees left and right
// (0x4611A0(view+0x2C) at 0x468D94 = 0x464F80([+4] player, out +8, [+0] view): out +0 position, +0x0C rotation
// rows, i.e. rows at +0x14 of the argument), then the real mirror pass last, so the
// desktop inset and the glass keep the real one. Side passes only feed the driver's cube (NL_SetMirrorCamera bit 2).
static constexpr U32 MirrorCall=0x468aa1,MirrorFunction=0x468ca0,MirrorCamCall=0x468d94,CameraFunction=0x4611a0;static bool sidesPatched=false,sideCamPatched=false;
// The mirror view's camera block view+0xB8 (written by 0x464F80 with `out`) is what begin-view (0x466F30) and the
// scenery footprint use: R^T (9), -R*pos (3), R rows (9), pos (3); out = arg+8: pos, R rows.
// The sky (0x45D7D0: the dome models around the camera) is drawn from 0x468AE0 at 0x468B0B for every view, but its
// model is drawn only with flag 0x80 (obj+4) set (0x45D470), and the mirror views get nothing. In the mirror-type
// passes (the real mirror and the reflection side passes) the flag is set on the sky's models for the call, so the
// reflection cube (and the mirror) get the game's own sky in those directions.
// The mirror pass runs only in a race under way (0x4275A0 at 0x468CBD: in a race (0x41E840) and race state 3), so in
// the countdown (state 0, 1 at the start) and the pause menu (0, 2 on the way in) the car had no mirror and the
// reflection lacked its side passes, both changing when the race started. The gate passes for states 0..3 in a race
// (later states, the finish and replays, keep the game's rule); side passes always.
// View distance ([VR] ViewDistance): scenery has no detail levels, an object is drawn while it lies within the view
// distance D of the current track section (0x44F1A0: section distance * the menu factor, 1.0 at "very high"; ~370 m at
// Cote d'Azur) and pops in there. D (0x6197CC) also drives the particles, so it stays; only the two loads that hand it to
// the views (main 0x468C05 -> view+0x124, mirror 0x468D45 * MirrorDistance) read our viewDistance = D * k instead,
// capped below the far plane (700) where the game's own clipping would cut objects anyway. Set after each 0x44F1A0.
static constexpr U32 ViewDistCall=0x468a63,ViewDistFunction=0x44f1a0,ViewDistGlobal=0x6197cc;
static constexpr U32 ViewDistLoads[2]{0x468c05,0x468d45};
static float viewDistance=0,viewDistCap=690.f;static bool viewDistOwned[3]{}; // the cap: just inside the far plane (700); test command `set viewcap`
extern "C" float __cdecl nl_view_distance(float section){const float d=reinterpret_cast<float(__cdecl*)(float)>(std::uintptr_t(ViewDistFunction))(section);
 viewDistance=std::fmax(d,std::fmin(d*viewDistK,viewDistCap));return d;}
static bool redirectViewLoad(U32 at,bool install){unsigned char opcode[2]{};if(!fast_read::copy(opcode,at,2)||opcode[0]!=0xd9||opcode[1]!=0x05)return false;
 const LONG original=LONG(ViewDistGlobal),replacement=LONG(reinterpret_cast<std::uintptr_t>(&viewDistance));const LONG from=install?original:replacement,to=install?replacement:original;
 auto*operand=reinterpret_cast<volatile LONG*>(std::uintptr_t(at+2));if(*operand!=from)return false;DWORD protection=0,unused=0;
 if(!VirtualProtect(const_cast<LONG*>(operand),4,PAGE_EXECUTE_READWRITE,&protection))return false;const LONG old=InterlockedCompareExchange(operand,to,from);
 VirtualProtect(const_cast<LONG*>(operand),4,protection,&unused);FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(std::uintptr_t(at)),6);return old==from;}
static void releaseViewDist(){for(int i=1;i>=0;--i)if(viewDistOwned[1+i]&&redirectViewLoad(ViewDistLoads[i],false))viewDistOwned[1+i]=false;
 if(viewDistOwned[0]&&!viewDistOwned[1]&&!viewDistOwned[2]&&patchCall(ViewDistCall,ViewDistFunction,reinterpret_cast<const void*>(&nl_view_distance),false))viewDistOwned[0]=false;}
static void applyViewDist(){if(viewDistK==1.f)return;
 if(!viewDistOwned[0]){viewDistance=0;fast_read::copy(&viewDistance,ViewDistGlobal,4);if(!(viewDistance>=50.f))return; // a race view distance first
  if(!patchCall(ViewDistCall,ViewDistFunction,reinterpret_cast<const void*>(&nl_view_distance),true))return;viewDistOwned[0]=true;}
 for(int i=0;i<2;++i)if(!viewDistOwned[1+i]&&redirectViewLoad(ViewDistLoads[i],true))viewDistOwned[1+i]=true;}
// Scenery detail ([VR] SceneLod): track objects (buildings, trees, terrain patches) carry a list of detail records, each
// with a switch distance in metres (u16); the bundle's draw (RDrawArticleBundle 0x450DE0, animated ones 0x450010) takes
// the first record whose distance squared exceeds the object's squared distance and draws nothing past the last one, so
// houses and far ground pop in and barns change shape well inside the view distance. That squared distance goes through
// _ftol (0x450E39, 0x450058); the thunk scales it by 1/k^2 on the way, which moves every switch (and the last one) k
// times farther out, in the main view and the mirror alike.
extern "C" {float sceneLodInv=1.f,sceneLodDist=0;unsigned sceneLodCalls=0,sceneLodRecs=0,sceneLodSite=0;}
static FILE*occlFile=nullptr;static unsigned occlTraceFlip=0xffffffff,occlSnap=0;static U32 occlLast[2]{}; // the scenery trace (see "Scenery hidden by the track's walls")
// Tally (status "sceneLodTally"): the bundle header (record count +0xC, records +0x64, 12 bytes, switch distance u16 at
// +0x6E) is in edi at 0x450E39 and in ebp at 0x450058 (there edi is the record count: until 2026-12-14 the animated
// bundles were never tallied); counts objects by their last switch distance and how often the scaled distance changed
// the pick. The static draw starts at record 1 when [0x6197E5] is set, the bundle has more than one record and its
// flag 0x10000 is clear. A traced frame (test snapshot, [Test] OcclusionTrace=1) gets an L row per bundle drawn:
// site, header, squared distance, the switch distances, the record the game would take and the one it takes now.
static unsigned sceneLast[6]{},scenePickChanged=0,sceneKept=0,sceneSeen=0;
extern "C" void __cdecl nl_scene_lod_tally(){const U32 h=sceneLodRecs;U32 n=0;if(h<0x10000||!fast_read::copy(&n,h+0xc,4)||!n||n>16)return;
 unsigned short t[16]{};for(U32 i=0;i<n;++i)if(!fast_read::copy(&t[i],h+0x6e + 12*i,2))return;++sceneSeen;
 const float d=sceneLodDist,ds=d*sceneLodInv;int a=-1,b=-1;for(U32 i=0;i<n;++i){const float q=float(t[i])*float(t[i]);if(a<0&&d<q)a=int(i);if(b<0&&ds<q)b=int(i);}
 const unsigned last=t[n-1];++sceneLast[last<50?0:last<100?1:last<200?2:last<400?3:last<700?4:5];if(a!=b)++scenePickChanged;if(a<0&&b>=0)++sceneKept;
 if(occlFile&&flips==occlTraceFlip){U32 flags=0;unsigned char low=0;fast_read::copy(&flags,h,4);fast_read::copy(&low,0x6197e5,1);
  std::fprintf(occlFile,"L,%u,%u,%08x,%.1f,%u,%08x,%u,%08x,%u,%d,%d",occlSnap,sceneLodSite,h,d,unsigned(n),flags,unsigned(low),occlLast[0],occlLast[1],a,b);for(U32 i=0;i<n;++i)std::fprintf(occlFile,",%u",unsigned(t[i]));std::fputc(10,occlFile);}}
extern "C" char nl_scene_lod_ftol[],nl_scene_lod_ftol2[];
__asm__(".text\n.globl _nl_scene_lod_ftol\n_nl_scene_lod_ftol:\n  incl _sceneLodCalls\n  fsts _sceneLodDist\n  movl %edi, _sceneLodRecs\n  movl $0, _sceneLodSite\n  pushal\n  call _nl_scene_lod_tally\n  popal\n  fmuls _sceneLodInv\n  movl $0x5a0f98, %eax\n  jmp *%eax\n"
        ".globl _nl_scene_lod_ftol2\n_nl_scene_lod_ftol2:\n  incl _sceneLodCalls\n  fsts _sceneLodDist\n  movl %ebp, _sceneLodRecs\n  movl $1, _sceneLodSite\n  pushal\n  call _nl_scene_lod_tally\n  popal\n  fmuls _sceneLodInv\n  movl $0x5a0f98, %eax\n  jmp *%eax\n");
static constexpr U32 SceneLodCalls[2]{0x450e39,0x450058},FtolFunction=0x5a0f98;static bool sceneLodSites[2]{},sceneLodPatched=false;
static void releaseSceneLod(){for(int i=0;i<2;++i)if(sceneLodSites[i]&&patchCall(SceneLodCalls[i],FtolFunction,i?nl_scene_lod_ftol2:nl_scene_lod_ftol,false))sceneLodSites[i]=false;sceneLodPatched=sceneLodSites[0]||sceneLodSites[1];}
static void applySceneLod(){if(sceneLodK==1.f||sceneLodPatched)return;sceneLodInv=1.f/(sceneLodK*sceneLodK); // Insert flips it to 1 and back
 for(int i=0;i<2;++i)if(!sceneLodSites[i]&&patchCall(SceneLodCalls[i],FtolFunction,i?nl_scene_lod_ftol2:nl_scene_lod_ftol,true))sceneLodSites[i]=true;sceneLodPatched=sceneLodSites[0]&&sceneLodSites[1];}
// Scenery hidden by the track's walls. The scene gather (0x47F890, once per view, from 0x47FB40) asks the track map
// ([0x628960], 0x488B50, its only call at 0x47F9A9) about every object inside the view: the line from the camera to
// the object's CENTRE is tested in the top view against the track's occlusion walls (map+0x28 count, +0x2c the walls,
// 0x1c bytes each: +0 kind, +4 x, +8 z, +0xc dx, +0x10 dz; +0x30 one byte per wall, non-zero = not used in this view;
// objects flagged 0x400020 are hidden by walls of a kind other than 0 only). Heights play no part: an object whose
// centre lies behind a wall is dropped even where it stands out above the wall. At the call esi = the object set,
// edi = the index in it, ebp = the grid entry (+0 flags). The call site itself belongs to the capture hooks (callSites,
// tag 20), so the function's entry is taken instead: its first two instructions (7 bytes, no relative operand) move to
// a gate that jumps on into the function.
// [Test] OcclusionTrace=1: each test snapshot writes the walls and every object the gather asked about in that frame
// to <game>\VRLogs\occlusion_trace.csv (P a view's gather, W its walls, O its objects). [Test] Occlusion = the rule:
// 0 the game's (default), 1 walls hide nothing. Test command `snapab <a> <b>`: frames under rule a, a snapshot, frames
// under rule b, a snapshot - the same place twice (tools/race_test.py --snap-every, --snap-ab).
static constexpr U32 OcclusionFunction=0x488b50,WallCross=0x489cc0,ViewManager=0x628130;
static int occlRule=0,occlRuleIni=0,occlPair[2]{},occlPairStage=0,objLimitRule=1;static unsigned long long objLimitKept=0;static bool occlTrace=false,occlHooked=false;static unsigned char*occlGate=nullptr;
static unsigned occlPass=0,occlPairFlip=0;static unsigned long long occlTested=0,occlHidden=0,occlKept=0;
static void occlusionRow(const unsigned char*map,const float*sphere,const float*cam,bool flagged,const U32*entry,U32 set,U32 index,bool hid,bool out){
 U32 view=0;{U32 mgr=0;fast_read::copy(&mgr,ViewManager,4);if(mgr>=0x10000)fast_read::copy(&view,mgr+0x10,4);}
 U32 walls=0,wallAt=0,offAt=0;std::memcpy(&walls,map+0x28,4);std::memcpy(&wallAt,map+0x2c,4);std::memcpy(&offAt,map+0x30,4);if(wallAt<0x10000||offAt<0x10000||walls>4096)walls=0;
 const unsigned char*wall=reinterpret_cast<const unsigned char*>(std::uintptr_t(wallAt)),*off=reinterpret_cast<const unsigned char*>(std::uintptr_t(offAt));
 static U32 lastView=0;static float lastCam[3]{};static unsigned lastFlip=0xffffffff;
 if(flips!=lastFlip||view!=lastView||std::memcmp(lastCam,cam,12)){lastFlip=flips;lastView=view;std::memcpy(lastCam,cam,12);++occlPass;
  std::fprintf(occlFile,"P,%u,%u,%u,%llu,%08x,%.3f,%.3f,%.3f,%.2f,%u,%d",occlSnap,occlPass,flips,(unsigned long long)GetTickCount64(),view,cam[0],cam[1],cam[2],cam[0x9c/4],walls,occlRule);
  for(int i=0;i<9;++i)std::fprintf(occlFile,",%.5f",cam[0x78/4+i]);std::fputc(10,occlFile); /* +0x78: the view's rotation, as the gather keeps it */
  for(U32 i=0;i<walls;++i){const unsigned char*w=wall+i*0x1c;float f[4];U32 u[2];std::memcpy(f,w+4,16);std::memcpy(u,w+0x14,8);
   std::fprintf(occlFile,"W,%u,%u,%u,%u,%u,%.3f,%.3f,%.3f,%.3f,%08x,%08x\n",occlSnap,occlPass,i,unsigned(w[0]),unsigned(off[i]),f[0],f[1],f[2],f[3],u[0],u[1]);}}
 int first=-1,count=0;const float line[6]{cam[0],0,cam[2],sphere[0],0,sphere[2]};const auto cross=reinterpret_cast<unsigned char(__cdecl*)(const float*,const float*,int)>(std::uintptr_t(WallCross));
 for(U32 i=0;i<walls;++i){if(off[i])continue;const unsigned char*w=wall+i*0x1c;if(flagged&&!w[0])continue;float f[4];std::memcpy(f,w+4,16);const float span[6]{f[0],0,f[1],f[0]+f[2],0,f[1]+f[3]};
  if(cross(span,line,0)){++count;if(first<0)first=int(i);}}
 std::fprintf(occlFile,"O,%u,%u,%08x,%u,%08x,%.3f,%.3f,%.3f,%.3f,%d,%d,%d,%d\n",occlSnap,occlPass,set,index,entry?*entry:0u,sphere[0],sphere[1],sphere[2],sphere[3],hid?1:0,out?1:0,first,count);}
// How the world moves from one drawn frame to the next: of the frames the main view was gathered for, in how many its
// camera stood somewhere else than in the frame before, and in how many the game's 64 Hz step counter had gone on.
static const float*moveView=nullptr;static U32 moveFlip=~0u,moveStep=0;static float moveLast[3]{};static unsigned long long moveFrames=0,moveMoved=0,moveStepped=0;
extern "C" unsigned __cdecl nl_occlusion(unsigned char*map,const float*sphere,const float*cam,U32 flag,const U32*entry,U32 set,U32 index){
 if(!moveView)moveView=cam;if(cam==moveView&&flips!=moveFlip){moveFlip=flips;++moveFrames;if(cam[0]!=moveLast[0]||cam[1]!=moveLast[1]||cam[2]!=moveLast[2])++moveMoved;moveLast[0]=cam[0];moveLast[1]=cam[1];moveLast[2]=cam[2];
  U32 step=0;if(fast_read::copy(&step,0x606AA0,4)){if(step!=moveStep)++moveStepped;moveStep=step;}}
 const bool flagged=(flag&0xff)!=0,hid=reinterpret_cast<unsigned char(__thiscall*)(void*,const float*,const float*,U32)>(reinterpret_cast<void*>(occlGate))(map,sphere,cam,flag)!=0;
 bool out=hid;if(hid&&occlRule==1)out=false;
 ++occlTested;if(hid)++occlHidden;if(hid&&!out)++occlKept;occlLast[0]=set;occlLast[1]=index;
 if(occlFile&&flips==occlTraceFlip)occlusionRow(map,sphere,cam,flagged,entry,set,index,hid,out);
 // The two object classes with a fixed limit (flag 0x400000: 600 m to the centre, flag 0x20: 700 m, whatever the view
 // distance). With the game's own view distance they show further than the ordinary objects around them; our longer
 // view distance turned that around (a lighthouse's lamp, ordinary, showed from 790 m, its tower from 600 m). One that
 // lies beyond its limit but would be drawn as an ordinary object (its edge within the view distance, 0x47FA72) goes
 // that way: these classes never end before the rest ([VR] FarLandmarks=0: the game's fixed limits alone).
 bool ordinary=false;if(objLimitRule==1&&!out&&entry&&(*entry&0x400020)){const float dx=sphere[0]-cam[0],dy=sphere[1]-cam[1],dz=sphere[2]-cam[2],d2=dx*dx+dy*dy+dz*dz;
  if(!(d2<((*entry&0x400000)?360000.f:490000.f))){const float edge=std::fmax(glowRoot(d2)-sphere[3],0.f);if(edge*edge<cam[0xa0/4]){ordinary=true;++objLimitKept;}}}
 return (out?1u:0u)|(ordinary?0x100u:0u);}
extern "C" void nl_occlusion_thunk();
__asm__(".text\n.globl _nl_occlusion_thunk\n_nl_occlusion_thunk:\n  pushl %edi\n  pushl %esi\n  pushl %ebp\n  pushl 0x18(%esp)\n  pushl 0x18(%esp)\n  pushl 0x18(%esp)\n  pushl %ecx\n  call _nl_occlusion\n  addl $0x1c, %esp\n  testb %ah, %ah\n  jz 1f\n  xorb %bl, %bl\n1:  ret $0xc\n"); /* ah set: the caller's bl (flagged object) cleared, the object takes the ordinary distance rule */
// Decal offsets (car shadows, light glows, marks on the road): the game lifts each off its surface by a distance in
// metres and turns that into whole steps of its z (1/32768) with the depth coefficient of the view being drawn,
// [[0x628130]+0xC] = near*far/(far-near): steps = coefficient * constant / distance^2, ten at most (four places read
// it: 0x43D443, 0x451B02, 0x451FC7, 0x454474; nothing else does). Our cockpit near plane (0.03 m for 0.15 m) made that
// a fifth of the steps: a light 20 m ahead got 6 steps for 10, a mark on the road 1 for 7, and the eyes, which turn
// steps back into distance by the game's own 0.15 m, pulled them a fifth as far as the flat game: what the road's own
// waves then hid came and went all the time, in the eyes only. Where the game stores the coefficient (0x467104 and
// 0x467258, the same twelve bytes) a view that carries our near plane gets the coefficient of the game's own, so the
// steps are the flat game's again. Nothing else uses the number. ([Test] `set decalsteps 0`: as before.)
static int decalStepsRule=1;static bool decalStepsPatched=false;static unsigned long long decalStepsScaled=0;
extern "C" float __cdecl nl_decal_near(float nearPlane){
 if(decalStepsRule==1&&nearOwned&&nearPlane>1e-4f&&nearPlane<.14f){++decalStepsScaled;return .15f;}return nearPlane;}
extern "C" void nl_decal_coefficient();
__asm__(".text\n.globl _nl_decal_coefficient\n_nl_decal_coefficient:\n  movl 0x628130, %eax\n  pushl %eax\n  pushl %ecx\n  pushl %edx\n  fxch %st(1)\n  subl $4, %esp\n  fstps (%esp)\n  call _nl_decal_near\n  addl $4, %esp\n  fxch %st(1)\n  popl %edx\n  popl %ecx\n  popl %eax\n  ret\n"); /* stands for `mov eax, [0x628130]`; on the FPU stack far - near, near, far: near is the one exchanged */
static bool patchDecalSteps(bool install){
 static const U32 sites[2]{0x467104,0x467258};static const unsigned char was[5]{0xa1,0x30,0x81,0x62,0x00};
 unsigned char next[2][5]{};for(unsigned i=0;i<2;++i){unsigned char now[5]{};next[i][0]=0xe8;const LONG to=LONG(reinterpret_cast<std::uintptr_t>(&nl_decal_coefficient)-(sites[i]+5));std::memcpy(next[i]+1,&to,4);
  if(!fast_read::copy(now,sites[i],5)||std::memcmp(now,install?was:next[i],5))return false;if(!install)std::memcpy(next[i],was,5);}
 for(unsigned i=0;i<2;++i){auto*code=reinterpret_cast<unsigned char*>(std::uintptr_t(sites[i]));DWORD protection=0,unused=0;if(!VirtualProtect(code,5,PAGE_EXECUTE_READWRITE,&protection))return false;
  std::memcpy(code,next[i],5);VirtualProtect(code,5,protection,&unused);FlushInstructionCache(GetCurrentProcess(),code,5);}return true;}
static void applyDecalSteps(bool want){if(want==decalStepsPatched)return;if(patchDecalSteps(want))decalStepsPatched=want;}
static bool patchOcclusion(bool install){static const unsigned char head[7]{0x83,0xec,0x3c,0x8b,0x44,0x24,0x44};unsigned char now[7]{},next[7]{0xe9,0,0,0,0,0x90,0x90};if(!fast_read::copy(now,OcclusionFunction,7))return false;
 const LONG to=LONG(reinterpret_cast<std::uintptr_t>(&nl_occlusion_thunk)-(OcclusionFunction+5));std::memcpy(next+1,&to,4);
 if(install){if(std::memcmp(now,head,7))return false;
  if(!occlGate){occlGate=static_cast<unsigned char*>(VirtualAlloc(nullptr,16,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));if(!occlGate)return false;
   std::memcpy(occlGate,head,7);occlGate[7]=0xe9;const LONG back=LONG(OcclusionFunction+7-(reinterpret_cast<std::uintptr_t>(occlGate)+12));std::memcpy(occlGate+8,&back,4);FlushInstructionCache(GetCurrentProcess(),occlGate,16);}}
 else{if(std::memcmp(now,next,7))return false;std::memcpy(next,head,7);}
 auto*code=reinterpret_cast<unsigned char*>(std::uintptr_t(OcclusionFunction));DWORD protection=0,unused=0;if(!VirtualProtect(code,7,PAGE_EXECUTE_READWRITE,&protection))return false;
 std::memcpy(code,next,7);VirtualProtect(code,7,protection,&unused);FlushInstructionCache(GetCurrentProcess(),code,7);return true;}
// The parts of a scenery bundle: its draw (0x450DE0) hands each part of the record it took to one of four sorted
// queues of the view (0x4668F0, 0x4669C0, 0x466A90, 0x466B60; the argument is {item, bundle, 0, index, key}); at the
// first three calls esi is the part (+0 flags, +8 its place). A traced frame gets a Q row per part queued.
static constexpr U32 PartCalls[4]{0x450f4f,0x450f7a,0x450f9b,0x451031},PartQueues[4]{0x4668f0,0x4669c0,0x466a90,0x466b60};static bool partSites[4]{};
extern "C" void __cdecl nl_part_row(U32 site,const U32*part,const U32*item){if(!occlFile||flips!=occlTraceFlip||!item)return;U32 flags[2]{};float at[3]{};
 if(site<3&&reinterpret_cast<std::uintptr_t>(part)>=0x10000){fast_read::copy(flags,U32(reinterpret_cast<std::uintptr_t>(part)),8);fast_read::copy(at,U32(reinterpret_cast<std::uintptr_t>(part))+8,12);}
 std::fprintf(occlFile,"Q,%u,%u,%08x,%08x,%08x,%08x,%.2f,%.2f,%.2f,%08x,%u\n",occlSnap,site,sceneLodRecs,U32(reinterpret_cast<std::uintptr_t>(part)),flags[0],flags[1],at[0],at[1],at[2],item[0],item[3]);}
extern "C" char nl_part_thunk0[],nl_part_thunk1[],nl_part_thunk2[],nl_part_thunk3[];
#define NL_PART_THUNK(n,target) ".globl _nl_part_thunk" #n "\n_nl_part_thunk" #n ":\n  pushal\n  pushl 0x24(%esp)\n  pushl %esi\n  pushl $" #n "\n  call _nl_part_row\n  addl $0xc, %esp\n  popal\n  movl $" #target ", %eax\n  jmp *%eax\n"
__asm__(".text\n" NL_PART_THUNK(0,0x4668f0) NL_PART_THUNK(1,0x4669c0) NL_PART_THUNK(2,0x466a90) NL_PART_THUNK(3,0x466b60));
static void applyParts(bool want){static char*const thunks[4]{nl_part_thunk0,nl_part_thunk1,nl_part_thunk2,nl_part_thunk3};
 for(int i=0;i<4;++i)if(partSites[i]!=want&&patchCall(PartCalls[i],PartQueues[i],thunks[i],want))partSites[i]=want;}
static void applyOcclusion(bool want){if(want==occlHooked)return;if(patchOcclusion(want))occlHooked=want;applyParts(want&&occlTrace);}
static void occlusionArm(){if(!occlTrace||!occlHooked)return; // the frame that starts now: its gathers are written
 if(!occlFile){wchar_t path[MAX_PATH];std::swprintf(path,MAX_PATH,L"%lsocclusion_trace.csv",RunBase);occlFile=_wfopen(path,L"w");if(!occlFile){occlTrace=false;return;}
  std::fprintf(occlFile,"# P,snap,pass,flip,ms,view,camx,camy,camz,distance,walls,rule,r0..r8\n# W,snap,pass,wall,kind,unused,x,z,dx,dz,u14,u18\n# O,snap,pass,set,index,flags,x,y,z,radius,hidden,dropped,firstWall,wallsCrossed\n# L,snap,site,bundle,distance2,records,flags,lowDetail,lastSet,lastIndex,pickGame,pickNow,switch distances\n# Q,snap,queue,bundle,part,flags,flags2,x,y,z,item,key\n");}
 else std::fflush(occlFile);
 ++occlSnap;occlTraceFlip=flips;}
using SetTestFn=U32(__stdcall*)(U32,U32);static SetTestFn nlSetTest=nullptr; // the driver's test switches (key 1: fog)
static constexpr U32 MirrorGateCall=0x468cbd,MirrorGateFunction=0x4275a0;static bool gatePatched=false;
static int raceState(){const U32 o=indexed_lab::word(0x60ca3c);if(o<0x10000)return -1;const U32 vt=indexed_lab::word(o);if(vt<0x10000)return -1;
 return reinterpret_cast<int(__fastcall*)(void*,void*)>(std::uintptr_t(indexed_lab::word(vt+0x18)))(reinterpret_cast<void*>(std::uintptr_t(o)),nullptr);}
extern "C" int __cdecl nl_mirror_gate(){if(sidePass)return 1;{const U32 r=indexed_lab::word(0x657424);if(r==2||r==3)return 0;} // the replay test skipped before the gate (MirrorReplayJumps)
 if(flatMode)return reinterpret_cast<int(__cdecl*)()>(std::uintptr_t(MirrorGateFunction))(); // flat: the game's own mirror as it was
 if((reinterpret_cast<int(__cdecl*)()>(std::uintptr_t(0x41e840))()&0xff)==0)return 0;const int s=raceState();return s>=0&&s<=3?1:0;}
static constexpr U32 SkyCall=0x468b0b,SkyFunction=0x45d7d0;static bool skyPatched=false;static U64 skyCalls[2]{};
// The game's clip-code output pointer (0x69E0D0, set by 0x5381B0) is left on whatever buffer the last setter passed, often
// one on a stack frame long gone; the sun (0x460290 -> 0x539700) transforms through it without setting it. Unhooked, that
// stale slot lies below the live stack; with our frames around the sky and the mirror passes it can hit a live return
// address (crash at 0x1819 = a clip code, 2026-10-29). Before those calls it points at a buffer of our own.
static U32 clipCodes[16384];
static void safeClipCodes(){*reinterpret_cast<volatile U32*>(std::uintptr_t(0x69e0d0))=U32(reinterpret_cast<std::uintptr_t>(clipCodes));}
extern "C" void __cdecl nl_sky(){++skyCalls[inMirrorPass?1:0];safeClipCodes();U32 objs[8]{},flags[8]{},count=0;
 if(inMirrorPass&&(!flatMode||sidePass)){const U32 sky=indexed_lab::word(0x627e48);const U32 n=sky?indexed_lab::word(sky+0x28):0;
  for(U32 i=0;i<n&&i<8;++i){const U32 o=indexed_lab::word(sky+i*4);if(o<0x10000)continue;objs[count]=o;flags[count]=indexed_lab::word(o+4);*reinterpret_cast<volatile U32*>(std::uintptr_t(o+4))=flags[count]|0x80;++count;}}
 reinterpret_cast<void(__cdecl*)()>(std::uintptr_t(SkyFunction))();
 for(U32 i=0;i<count;++i)*reinterpret_cast<volatile U32*>(std::uintptr_t(objs[i]+4))=flags[i];}
// A side mirror's pass (sidePass 10 left, 11 right): the mirror camera moved to the glass centre and turned (the smallest
// rotation of its rows, which keeps the game's mirror-view handedness) to look along the head's line of sight to the
// glass reflected in it. The driver reprojects what it draws onto the glass per eye (DrawMirrorEyes).
static bool sideMirrorAxis(unsigned k,double c[3],double f[3],double n[3],double e[3]){if(k>1||!sideWorldValid[k])return false;float p[3];if(!fast_read::copy(p,0x627ea4,12))return false; /* CamPosition */
 const float*g=sideWorld[k];double ex[3],ey[3],d[3];for(int i=0;i<3;++i){c[i]=0.25*(g[i]+g[3+i]+g[6+i]+g[9+i]);ex[i]=g[3+i]-g[i];ey[i]=g[6+i]-g[i];e[i]=p[i];d[i]=c[i]-p[i];}
 (void)ex;(void)ey;for(int i=0;i<3;++i)n[i]=sideNormal[k][i]; // the aimed mirror plane (placeSideGlass)
 const double dn=d[0]*n[0]+d[1]*n[1]+d[2]*n[2];for(int i=0;i<3;++i)f[i]=d[i]-2*dn*n[i];const double lf=std::sqrt(f[0]*f[0]+f[1]*f[1]+f[2]*f[2]);if(!(lf>1e-6))return false;for(int i=0;i<3;++i)f[i]/=lf;return true;}
// Half field of view (degrees, the view's +0x130) that holds the glass as the head sees it in the mirror, with room for
// head movement: from the head reflected across the glass plane to each corner, against the camera's axis. Convex (the
// driver's VrSideMirrorZoom z): far things come from where that corner ray is f = |head - glass| / (z - 1) past the plane.
static float sideMirrorFov(unsigned k){double c[3],f[3],n[3],e[3];if(!sideMirrorAxis(k,c,f,n,e))return 30.f;const double en=(e[0]-c[0])*n[0]+(e[1]-c[1])*n[1]+(e[2]-c[2])*n[2];double v[3];for(int i=0;i<3;++i)v[i]=e[i]-2*en*n[i];
 double worst=0;const float*g=sideWorld[k];for(int q=0;q<4;++q){double r[3];for(int i=0;i<3;++i)r[i]=g[q*3+i]-v[i];const double lr=std::sqrt(r[0]*r[0]+r[1]*r[1]+r[2]*r[2]);if(!(lr>1e-6))continue;
  if(sideMirrorZoom>1.01){const double h=std::sqrt((e[0]-c[0])*(e[0]-c[0])+(e[1]-c[1])*(e[1]-c[1])+(e[2]-c[2])*(e[2]-c[2])),t=h/(sideMirrorZoom-1)/std::fmax(1e-3,std::fabs(en));
   for(int i=0;i<3;++i)r[i]=g[q*3+i]-c[i]+r[i]*t;}const double l2=std::sqrt(r[0]*r[0]+r[1]*r[1]+r[2]*r[2]);if(!(l2>1e-6))continue;
  worst=std::fmax(worst,std::acos(std::fmin(1.0,std::fabs(r[0]*f[0]+r[1]*f[1]+r[2]*f[2])/l2)));}
 return float(std::fmin(60.0,std::fmax(20.0,worst*57.29577951308232*1.4+6)));}
// Face passes ([Dx11] VrReflectionFaces, sidePass 20 + face): the side cube's faces in the driver's order (+X, -X, +Y,
// -Y, +Z, -Z of the world, y up), each looked through from the car's centre: forward along the axis (the camera's row 2),
// up (row 1) as the cube face has it, the right row signed so the game's own handedness stays.
static constexpr float FaceForward[6][3]{{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}},FaceUp[6][3]{{0,1,0},{0,1,0},{0,0,-1},{0,0,1},{0,1,0},{0,1,0}};
// Whether this frame's Main view holds face f whole (its scene is in the live cube anyway): the face's corner rays, a
// little outside, all in its frustum (world -> view rows, -z forward; half-angle tangents 1/p0, -1/p5).
static bool mainCovers(unsigned f){if(!mainSceneValid||f>5)return false;float p[16],a[16];std::memcpy(p,mainScene.projection_bits,64);std::memcpy(a,mainScene.matrix_bits,64);if(!(p[0]>0)||!(p[5]<0))return false;
 const double th=1.0/p[0],tv=-1.0/p[5];const float*F=FaceForward[f],*U=FaceUp[f];const double R[3]{U[1]*F[2]-U[2]*F[1],U[2]*F[0]-U[0]*F[2],U[0]*F[1]-U[1]*F[0]};
 for(int sx=-1;sx<=1;sx+=2)for(int sy=-1;sy<=1;sy+=2){double d[3],v[3];for(int i=0;i<3;++i)d[i]=F[i]+1.05*(sx*R[i]+sy*U[i]);for(int j=0;j<3;++j)v[j]=d[0]*a[j]+d[1]*a[4+j]+d[2]*a[8+j];
  const double z=-v[2];if(!(z>0)||std::fabs(v[0])>z*th||std::fabs(v[1])>z*tv)return false;}
 return true;}
extern "C" void __cdecl nl_mirror_cam(float*cam){reinterpret_cast<void(__cdecl*)(float*)>(std::uintptr_t(CameraFunction))(cam);
 const U32 view=indexed_lab::word(0x628144);if(!cam||view<0x10000)return;
 if(sidePass>=20&&sidePass<26){float x[24];if(!fast_read::copy(x,view+0xb8,96))return;const unsigned k=unsigned(sidePass-20);const float*F=FaceForward[k],*U=FaceUp[k];
  float r[9]{U[1]*F[2]-U[2]*F[1],U[2]*F[0]-U[0]*F[2],U[0]*F[1]-U[1]*F[0],U[0],U[1],U[2],F[0],F[1],F[2]};
  const auto det=[](const float*m){return m[0]*(m[4]*m[8]-m[5]*m[7])-m[1]*(m[3]*m[8]-m[5]*m[6])+m[2]*(m[3]*m[7]-m[4]*m[6]);};if(det(r)*det(x+12)<0)for(int i=0;i<3;++i)r[i]=-r[i];
  float pos[3]{x[21],x[22],x[23]};{const U32 car=indexed_lab::word(CarSlot);float c[3];if(car>=0x10000&&fast_read::copy(c,car+0x330,12)&&std::isfinite(c[0]+c[1]+c[2]))std::memcpy(pos,c,12);}
  for(int i=0;i<3;++i)for(int j=0;j<3;++j){x[12+i*3+j]=r[i*3+j];x[j*3+i]=r[i*3+j];}
  for(int i=0;i<3;++i)x[21+i]=pos[i];for(int i=0;i<3;++i)x[9+i]=-(r[i*3]*pos[0]+r[i*3+1]*pos[1]+r[i*3+2]*pos[2]);
  auto*b=reinterpret_cast<volatile float*>(std::uintptr_t(view+0xb8));for(int i=0;i<24;++i)b[i]=x[i];for(int i=0;i<3;++i)cam[2+i]=pos[i];for(int i=0;i<9;++i)cam[5+i]=r[i];
  auto*near=reinterpret_cast<volatile float*>(std::uintptr_t(view+0x18));if(*near>.1f)*near=.1f;return;} // the near plane, also after the camera builder (sideViewport restores it)
 if(sidePass>=10){double c[3],f[3],n[3],e[3];float x[24];if(!sideMirrorAxis(unsigned(sidePass-10),c,f,n,e)||!fast_read::copy(x,view+0xb8,96))return;
  double a[3]{x[18],x[19],x[20]};const double la=std::sqrt(a[0]*a[0]+a[1]*a[1]+a[2]*a[2]);if(!(la>1e-6))return;for(double&v:a)v/=la;
  const double w[3]{a[1]*f[2]-a[2]*f[1],a[2]*f[0]-a[0]*f[2],a[0]*f[1]-a[1]*f[0]},co=a[0]*f[0]+a[1]*f[1]+a[2]*f[2],s2=w[0]*w[0]+w[1]*w[1]+w[2]*w[2];
  double R[3][3]{{1,0,0},{0,1,0},{0,0,1}};if(s2>1e-12){const double K[3][3]{{0,-w[2],w[1]},{w[2],0,-w[0]},{-w[1],w[0],0}},h=(1-co)/s2; // Rodrigues: rows axis a onto f
   for(int i=0;i<3;++i)for(int j=0;j<3;++j){double kk=0;for(int m=0;m<3;++m)kk+=K[i][m]*K[m][j];R[i][j]+=K[i][j]+h*kk;}}
  float r[9];for(int q=0;q<3;++q)for(int i=0;i<3;++i){double v=0;for(int j=0;j<3;++j)v+=R[i][j]*x[12+q*3+j];r[q*3+i]=float(v);}
  for(int i=0;i<3;++i)for(int j=0;j<3;++j){x[12+i*3+j]=r[i*3+j];x[j*3+i]=r[i*3+j];}
  for(int i=0;i<3;++i)x[21+i]=float(c[i]);for(int i=0;i<3;++i)x[9+i]=-(r[i*3]*x[21]+r[i*3+1]*x[22]+r[i*3+2]*x[23]);
  auto*b=reinterpret_cast<volatile float*>(std::uintptr_t(view+0xb8));for(int i=0;i<24;++i)b[i]=x[i];for(int i=0;i<3;++i)cam[2+i]=x[21+i];for(int i=0;i<9;++i)cam[5+i]=r[i];return;}
 if(!sidePass||sidePass==3)return;
 float x[24];if(!fast_read::copy(x,view+0xb8,96))return;const float s=sidePass>0?1.f:-1.f,u=float(reflectionUpSign);float r[9];
 if(sidePass==2)for(int i=0;i<3;++i){r[i]=x[12+i];r[3+i]=u*x[18+i];r[6+i]=-u*x[15+i];} // up: turned 90 degrees about its right row
 else for(int i=0;i<3;++i){r[i]=s*x[18+i];r[3+i]=x[15+i];r[6+i]=-s*x[12+i];} // left/right: turned 90 degrees about its up row
 for(int i=0;i<3;++i)for(int j=0;j<3;++j){x[12+i*3+j]=r[i*3+j];x[j*3+i]=r[i*3+j];}
 for(int i=0;i<3;++i)x[9+i]=-(r[i*3]*x[21]+r[i*3+1]*x[22]+r[i*3+2]*x[23]);
 auto*b=reinterpret_cast<volatile float*>(std::uintptr_t(view+0xb8));for(int i=0;i<24;++i)b[i]=x[i];for(int i=0;i<9;++i)cam[5+i]=r[i];}
// Side passes use the whole screen as viewport (view+0x10/+0x14/+0x1C/+0x20 = x0, y0, x1, y1 fractions: 90 degrees
// wide, about 74 high instead of the mirror's flat strip); the view's stamp (+0 against [0x619780]) is spoiled so
// 0x466F30 rebuilds its viewport, before and after. The driver keeps their clears and draws out of the frame.
// The up pass also widens the half-FOV (view+0x130, 45) to 75: down to ~20 degrees of elevation all round, meeting
// the side passes (up to ~37) and, behind, the real mirror (a flat strip up to ~19). The others take 47: 4 degrees
// of overlap between neighbours, so the game's clipping at the view edges leaves no seam in the cubes (the sky's).
// Face passes (square): a square in the middle of the screen (the game's w x h at 0x619784), 47 degrees each way, and
// the near plane (view+0x18, the camera builder's near for Main; the mirror's ~1 m left the road around the car and the
// whole downward face out) at 0.1.
static void sideViewport(bool full,bool wide,bool square=false){static float saved[6];static bool have=false;const U32 view=indexed_lab::word(0x628144);if(view<0x10000)return;
 auto*f=reinterpret_cast<volatile float*>(std::uintptr_t(view));static constexpr unsigned idx[6]{4,5,6,7,8,76};
 if(full){for(int i=0;i<6;++i)saved[i]=f[idx[i]];have=true;f[4]=0;f[5]=0;f[7]=1;f[8]=1;f[76]=wide?75.f:47.f;
  if(square){const U32 w=indexed_lab::word(0x619784),h=indexed_lab::word(0x619788);if(w>0&&h>0&&h<=w){const float a=float(h)/float(w);f[4]=.5f-.5f*a;f[7]=.5f+.5f*a;}if(f[6]>.1f)f[6]=.1f;}}
 else if(have){for(int i=0;i<6;++i)f[idx[i]]=saved[i];have=false;}
 *reinterpret_cast<volatile U32*>(std::uintptr_t(view))=indexed_lab::word(0x619780)^0x80000000u;}
// The car's mirror pass in VR: the game draws its mirror for one fixed eye (half FOV view+0x130, a flat strip), but each
// eye looks into the glass from its own place, and the head moves: at one side the glass then showed bare sky. The
// driver works out what both eyes see through the glass corners (NL_MirrorNeed, last frame's); the view is opened that
// far and a little more for this pass, never less than the game's own. Cars without interior glass: as the game has it.
struct MirrorView{volatile float*view;float was;};
static MirrorView openMirrorView(){const U32 view=flatMode||!nlMirrorNeed?0:indexed_lab::word(0x628144);if(view<0x10000)return{};auto*f=reinterpret_cast<volatile float*>(std::uintptr_t(view));
 static U32 serial=0;static unsigned stale=1000;float need[2]{};const U32 now=nlMirrorNeed(need);if(now!=serial){serial=now;stale=0;}else if(stale<1000)++stale;if(stale>30||!(need[0]>0)||!std::isfinite(need[0]+need[1]))return{};
 const float w=(f[7]-f[4])*float(indexed_lab::word(0x619784)),h=(f[8]-f[5])*float(indexed_lab::word(0x619788)),was=f[76];if(!(w>1&&h>1&&was>5&&was<80))return{};
 const float deg=57.29578f,have=std::tan(was/deg),want=std::fmax(need[0],need[1]*w/h);mirrorSeen[0]=std::fmax(mirrorSeen[0],std::atan(need[0])*deg);mirrorSeen[1]=std::fmax(mirrorSeen[1],std::atan(need[1])*deg);mirrorSeen[2]=was;mirrorSeen[3]=std::atan(have*h/w)*deg;
 if(want<=have)return{};++mirrorShort;if(!mirrorOpen)return{};const float fov=std::fmin(80.f,std::fmax(was,std::atan(want*1.06f)*deg+1.5f));mirrorSeen[4]=std::fmax(mirrorSeen[4],fov);f[76]=fov;++mirrorOpened;return{f,was};}
extern "C" void __fastcall nl_mirror_passes(void*self){const auto pass=reinterpret_cast<void(__fastcall*)(void*)>(std::uintptr_t(MirrorFunction));safeClipCodes();SunState sunBefore;saveSun(sunBefore);
 if(reflectionSides>0&&sideCamPatched&&GetCurrentThreadId()==ownerThread){LARGE_INTEGER q0,q1;QueryPerformanceCounter(&q0);
  // One pass per render, in turn (left, right, up, rear): the driver's side cube is complete once each has run; all
  // of them every render cost ~1.7 ms of game CPU. The rear pass (3: the mirror camera as it is, full viewport) is
  // there because the game's own mirror is a flat strip and does not run in the countdown or the pause menu, and the
  // reflection must not change when it starts. The turn moves on only after a pass really ran.
  // [Dx11] VrReflectionFaces: the six faces of a real cube map instead (sidePass 20 + face, see nl_mirror_cam), the
  // driver keeping each face with the place it was taken from. One face a render, the one waiting longest; a face the
  // Main view holds whole this frame waits four times as long (the live cube has it fresh). All six at once at the
  // start and after a jump (0.5 s without face passes, or the car 20 m on), so nothing is ever filled in.
  if(reflectionFaces){static unsigned age[6]{};static LARGE_INTEGER last{};static float lastCar[3]{};static bool started=false;
   float car[3]{};const U32 cp=indexed_lab::word(CarSlot);const bool carOk=cp>=0x10000&&fast_read::copy(car,cp+0x330,12)&&std::isfinite(car[0]+car[1]+car[2]);
   double moved=0;for(int i=0;i<3;++i)moved+=double(car[i]-lastCar[i])*double(car[i]-lastCar[i]);
   const bool all=!started||double(q0.QuadPart-last.QuadPart)>0.5*double(clockFrequency.QuadPart)||(carOk&&moved>400.0);unsigned mask=63,covered=0;
   if(!all){double best=-1;unsigned pick=0;for(unsigned f=0;f<6;++f){const bool c=mainCovers(f);if(c)covered|=1u<<f;const double s=double(age[f]+1)*(c?.25:1.0);if(s>best){best=s;pick=f;}}mask=1u<<pick;}
   faceCoveredMask=covered;unsigned ran=0;
   for(unsigned f=0;f<6;++f){if(!(mask&(1u<<f)))continue;LARGE_INTEGER t0,t1;QueryPerformanceCounter(&t0);const U64 tagsBefore=sideTags;sidePass=20+int(f);sideViewport(true,false,true);if(nlSetMirrorCamera)nlSetMirrorCamera(nullptr,4);inMirrorPass=true;safeClipCodes();pass(self);inMirrorPass=false;
    if(nlSetMirrorCamera)nlSetMirrorCamera(nullptr,8);sideViewport(false,false);++sidePasses;if(sideTags!=tagsBefore){ran|=1u<<f;++facePerFace[f];++facePasses;QueryPerformanceCounter(&t1);faceMs[f]+=double(t1.QuadPart-t0.QuadPart)*1000.0/double(clockFrequency.QuadPart);}}
   sidePass=0;for(unsigned f=0;f<6;++f)age[f]=ran&(1u<<f)?0:age[f]+1;
   if(ran){last=q0;std::memcpy(lastCar,car,12);if(all&&ran==63u){started=true;++faceBoots;}}}
  else{static unsigned turn=0;
  const int order[4]{-1,1,2,3};const int s=order[turn%(reflectionSides>=3?4u:2u)];const U64 tagsBefore=sideTags;
  {sidePass=s;if(reflectionSides>1)sideViewport(true,s==2);if(nlSetMirrorCamera)nlSetMirrorCamera(nullptr,4);inMirrorPass=true;safeClipCodes();pass(self);inMirrorPass=false;if(sideTags!=tagsBefore)++turn;if(nlSetMirrorCamera)nlSetMirrorCamera(nullptr,8);if(reflectionSides>1)sideViewport(false,false);++sidePasses;}sidePass=0;}
  QueryPerformanceCounter(&q1);
  ++sideRenders;sideMs+=double(q1.QuadPart-q0.QuadPart)*1000.0/double(clockFrequency.QuadPart);}
 // Side mirrors: one per render in turn (each glass every other render; the consumer holds its image meanwhile).
 // [VR] SideMirrors=1: one side a frame, in turn (each 60 Hz at 120); 2: both every frame (one more pass a frame).
 if(sideMirrors&&!flatMode&&sideCamPatched&&GetCurrentThreadId()==ownerThread&&(sideWorldValid[0]||sideWorldValid[1])){static unsigned sideTurn=0;unsigned first=sideTurn++&1u;if(!sideWorldValid[first])first^=1u;
  for(unsigned j=0;j<(sideMirrorsBoth?2u:1u);++j){const unsigned k=first^j;if(!sideWorldValid[k])continue;
  const float fov=sideMirrorFov(k);sidePass=10+int(k);sideViewport(true,false);{const U32 view=indexed_lab::word(0x628144);if(view>=0x10000)reinterpret_cast<volatile float*>(std::uintptr_t(view))[76]=fov;}
  if(nlSetMirrorCamera)nlSetMirrorCamera(nullptr,4);inMirrorPass=true;safeClipCodes();pass(self);inMirrorPass=false;if(nlSetMirrorCamera)nlSetMirrorCamera(nullptr,8);sideViewport(false,false);sidePass=0;++sideMirrorRenders;}}
 restoreSun(sunBefore); // the passes above are ours: the sun's flare state as the game's own passes left it
 // The game slides its mirror inset off the top of the screen in the pause menu (y -0.14..0, racing 0..0.14) and in
 // and out around it: the pass then drew nothing on screen and the car's mirror glass went black. For the pass the
 // viewport (view+0x10/+0x14/+0x1C/+0x20 = x0, y0, x1, y1 fractions) is moved back inside the screen, same size.
 float*vp=nullptr;float saved[4]{};{const U32 view=flatMode?0:indexed_lab::word(0x628144);if(view>=0x10000){ /* flat: the game hides its mirror in the pause menu as it always did */auto*f=reinterpret_cast<float*>(std::uintptr_t(view));
  const float x0=f[4],y0=f[5],x1=f[7],y1=f[8];if(x1>x0&&y1>y0&&x1-x0<=1&&y1-y0<=1&&(x0<0||y0<0||x1>1||y1>1)){vp=f;saved[0]=x0;saved[1]=y0;saved[2]=x1;saved[3]=y1;
   const float dx=x0<0?-x0:x1>1?1-x1:0,dy=y0<0?-y0:y1>1?1-y1:0;f[4]=x0+dx;f[7]=x1+dx;f[5]=y0+dy;f[8]=y1+dy;*reinterpret_cast<volatile U32*>(std::uintptr_t(view))=indexed_lab::word(0x619780)^0x80000000u;}}}
 const MirrorView opened=openMirrorView();
 inMirrorPass=true;safeClipCodes();pass(self);inMirrorPass=false;
 if(opened.view)opened.view[76]=opened.was;
 if(vp){vp[4]=saved[0];vp[5]=saved[1];vp[7]=saved[2];vp[8]=saved[3];*reinterpret_cast<volatile U32*>(vp)=indexed_lab::word(0x619780)^0x80000000u;}}
extern "C" const float*__cdecl nl_env_view(const void*stack){const float*live=*reinterpret_cast<const float*const*>(static_cast<const char*>(stack)+4);++envCalls;
 if(!envActive||envMirrorPass||GetCurrentThreadId()!=ownerThread||!live)return live;
 if(reinterpret_cast<std::uintptr_t>(stack)!=std::uintptr_t(indexed_lab::word(indexed_lab::word(0x69e0d4))))return live; // Main view stack only
 std::memcpy(envView,live,64);for(int r=0;r<3;++r)for(int c=0;c<3;++c){float v=0;for(int k=0;k<3;++k)v+=live[r*4+k]*envK[k*3+c];envView[r*4+c]=v;}++envFixed;return envView;}
// The reflection passes (side cube faces or sides, the sky they need, the mirror gate) and the camera hooks (render
// call, look-at, env view) come and go apart: reflections are built the same way in every view, replays included.
// The mirror function (0x468CA0) returns at once in a replay (REPLAY 0x657424 2 or 3: `je` at 0x468CAE, 0x468CB7),
// before the gate, so the reflection passes never ran there. While the gate is hooked the two jumps are gone and
// nl_mirror_gate applies the same test to everything but our passes: the game's own mirror stays off in replays.
static constexpr U32 MirrorReplayJumps[2]{0x468cae,0x468cb7};static constexpr unsigned char MirrorReplayBytes[2][6]{{0x0f,0x84,0x72,0x01,0x00,0x00},{0x0f,0x84,0x69,0x01,0x00,0x00}};static bool replayJumpsPatched=false;
static bool patchReplayJumps(bool install){for(int i=0;i<2;++i){unsigned char now[6]{};if(!fast_read::copy(now,MirrorReplayJumps[i],6)||std::memcmp(now,install?MirrorReplayBytes[i]:Nops,6))return false;}
 for(int i=0;i<2;++i){auto*code=reinterpret_cast<unsigned char*>(std::uintptr_t(MirrorReplayJumps[i]));DWORD protection=0,unused=0;if(!VirtualProtect(code,6,PAGE_EXECUTE_READWRITE,&protection))return false;
  std::memcpy(code,install?Nops:MirrorReplayBytes[i],6);VirtualProtect(code,6,protection,&unused);FlushInstructionCache(GetCurrentProcess(),code,6);}return true;}
static void releaseReflectionHooks(){if(replayJumpsPatched&&patchReplayJumps(false))replayJumpsPatched=false;if(sidesPatched&&patchCall(MirrorCall,MirrorFunction,reinterpret_cast<const void*>(&nl_mirror_passes),false))sidesPatched=false;if(sideCamPatched&&patchCall(MirrorCamCall,CameraFunction,reinterpret_cast<const void*>(&nl_mirror_cam),false))sideCamPatched=false;if(skyPatched&&patchCall(SkyCall,SkyFunction,reinterpret_cast<const void*>(&nl_sky),false))skyPatched=false;if(gatePatched&&patchCall(MirrorGateCall,MirrorGateFunction,reinterpret_cast<const void*>(&nl_mirror_gate),false))gatePatched=false;}
static void releaseCameraHooks(){if(envPatched&&patchCall(EnvCall,EnvFunction,nl_env_thunk,false))envPatched=false;if(renderHooked&&patchRenderCall(false))renderHooked=false;if(lookAtPatched&&patchCall(LookAtCall,LookAtFunction,nl_lookat_thunk,false))lookAtPatched=false;}
static void releaseRenderHook(){releaseReflectionHooks();releaseCameraHooks();}
// Any race scene being drawn (Main within 30 flips), whoever directs the camera: the game in replays and TV views too.
static void applyReflectionHooks(){if(!armed||stopped||flips-lastMainFlip>30||(flatMode&&reflectionSides<=0)){releaseReflectionHooks();return;}
 const bool sides=reflectionSides>0||(sideMirrors&&!flatMode);
 if(sides&&!skyPatched&&patchCall(SkyCall,SkyFunction,reinterpret_cast<const void*>(&nl_sky),true))skyPatched=true;if(!gatePatched&&patchCall(MirrorGateCall,MirrorGateFunction,reinterpret_cast<const void*>(&nl_mirror_gate),true))gatePatched=true;if(gatePatched&&!replayJumpsPatched&&patchReplayJumps(true))replayJumpsPatched=true;
 if(sides&&!sideCamPatched&&patchCall(MirrorCamCall,CameraFunction,reinterpret_cast<const void*>(&nl_mirror_cam),true))sideCamPatched=true;if(sides&&sideCamPatched&&!sidesPatched&&patchCall(MirrorCall,MirrorFunction,reinterpret_cast<const void*>(&nl_mirror_passes),true))sidesPatched=true;}
static void applyRenderHook(){applyReflectionHooks();if(!(camOwned||chaseView())){releaseCameraHooks();return;}if(!renderHooked&&patchRenderCall(true))renderHooked=true;if(chaseLookAt&&!lookAtPatched&&patchCall(LookAtCall,LookAtFunction,nl_lookat_thunk,true))lookAtPatched=true;if(fixReflections&&!envPatched&&patchCall(EnvCall,EnvFunction,nl_env_thunk,true))envPatched=true;}
// Flat game with dynamic reflections ([Preview] Mode=3): only the reflection side passes (with the sky they need) in every
// race view; the game's camera, FOV, own mirror and frame pacing stay as they are.
static void applyFlatHooks(){applyReflectionHooks();}
// Frame interpolation. The game simulates at a fixed 64 Hz (step counter 0x606AA0) and its
// camera (0x463C30) is updated in the sim step too; uncapped renders between steps would show
// the same world. Around each render every car (array 0x5E8C00, pose at +0x330 position and
// +0x364 3x3 rotation, which the renderer reads directly) is set to its pose one sim step in the
// past, interpolated between the last two observed steps, and the cockpit camera (position
// 0x627EA4, row-major rotation 0x627EFC) is rebuilt from the interpolated player car and the
// newest head angles/offset with the measured composition R = Rz(-roll)Ry(yaw)Rx(pitch)diag(1,1,-1)*C
// (0x627EFC holds R with its third row negated),
// pos = car + C^T*offset. Everything is restored after the render, so the sim never sees it.
static constexpr U32 CarArray=0x5e8c00,CarCountSlot=0x5e8bfc,StepCounter=0x606aa0,CamPosition=0x627ea4,CamRotation=0x627efc;
static constexpr unsigned MaxCars=48;
// Cars to interpolate: the race list 0x5E8B34 (count 0x658080: player and opponents, the list the
// sim's per-car update loop 0x411277 walks), then table 0x5E8C00 ([0] player, [9..] other objects).
static constexpr U32 RaceList=0x5e8b34,RaceCount=0x658080;
static unsigned gatherCars(U32*out){unsigned n=0;auto add=[&](U32 c){if(c<0x10000||n>=MaxCars)return;for(unsigned i=0;i<n;++i)if(out[i]==c)return;out[n++]=c;};
 const U32 race=std::min<U32>(indexed_lab::word(RaceCount),24);for(U32 i=0;i<race;++i)add(indexed_lab::word(RaceList+4*i));for(U32 i=0;i<32;++i)add(indexed_lab::word(CarArray+4*i));return n;}
struct CarPose{float pos[3],rot[9];};
struct CarTrack{U32 car=0;CarPose prev{},cur{},saved{};bool valid=false;float moved=0;};
static CarTrack carTracks[MaxCars];static unsigned carCount=0;static int lastStep=-1,prevStep=-1;static long long stepTime[2]{};static double stepOrigin=0,stepLate=0;static bool originValid=false;
static float savedCamPos[3],savedCamRot[9];static U64 interpFrames=0,interpSteps=0,interpHolds=0,holdGaps=0,carInvalid=0,playerInvalid=0,camResets=0;
static double qpcMs(){LARGE_INTEGER q;QueryPerformanceCounter(&q);return double(q.QuadPart)*1000.0/double(clockFrequency.QuadPart);}
static bool readPose(U32 car,CarPose&p){if(!fast_read::copy(p.pos,car+0x330,12)||!fast_read::copy(p.rot,car+0x364,36))return false;for(float v:p.pos)if(!std::isfinite(v)||std::fabs(v)>1e6f)return false;
 for(int r=0;r<3;++r){const float*a=p.rot+r*3;const float n=a[0]*a[0]+a[1]*a[1]+a[2]*a[2];if(!(std::fabs(n-1)<.02f))return false;} // rows must be unit vectors: a real car frame
 return true;}
static void writePose(U32 car,const CarPose&p){auto*f=reinterpret_cast<volatile float*>(std::uintptr_t(car+0x330));for(unsigned i=0;i<3;++i)f[i]=p.pos[i];auto*r=reinterpret_cast<volatile float*>(std::uintptr_t(car+0x364));for(unsigned i=0;i<9;++i)r[i]=p.rot[i];}
static void blendPose(const CarPose&a,const CarPose&b,float s,CarPose&o){for(unsigned i=0;i<3;++i)o.pos[i]=a.pos[i]+(b.pos[i]-a.pos[i])*s;
 float m[9];for(unsigned i=0;i<9;++i)m[i]=a.rot[i]+(b.rot[i]-a.rot[i])*s;
 // Re-orthonormalize the row-major blend (Gram-Schmidt on rows 0,1; row 2 = row0 x row1, keeping the source handedness).
 auto norm=[](float*v){const float l=std::sqrt(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]);if(l>1e-6f)for(unsigned i=0;i<3;++i)v[i]/=l;};
 float*r0=m,*r1=m+3,*r2=m+6;norm(r0);const float d=r0[0]*r1[0]+r0[1]*r1[1]+r0[2]*r1[2];for(unsigned i=0;i<3;++i)r1[i]-=d*r0[i];norm(r1);
 float c[3]{r0[1]*r1[2]-r0[2]*r1[1],r0[2]*r1[0]-r0[0]*r1[2],r0[0]*r1[1]-r0[1]*r1[0]};const float s2=c[0]*b.rot[6]+c[1]*b.rot[7]+c[2]*b.rot[8]<0?-1.f:1.f;for(unsigned i=0;i<3;++i)r2[i]=c[i]*s2;
 std::memcpy(o.rot,m,36);}
struct CamState{float pos[3],rot[9];}; // rot: view rotation R (0x627EFC with its third row negated back)
// The game moves its chase camera every sim step but turns it only every other step (32 Hz): the
// track keeps the last two *different* rotations with the steps they appeared at, and renders
// interpolate them in time (holding through the unchanged step made the camera stutter against
// the smoothly moving car). Positions blend step to step like the cars. At headset rates two steps
// often run between renders; a turn first seen after such a gap happened on the last step of the
// turning parity (learned from gap-free sightings), not on the step it was seen at.
struct CamTrack{CamState prev{},cur{};float rotPrev[9]{},rotCur[9]{};int prevKey=0,curKey=0;unsigned parityVotes[2]{};short mode=-1;bool valid=false;};static CamTrack camTrack;static U64 chaseFrames=0,chaseUsed=0,chaseIgnored=0;static float chaseWritten[9];
// Render-time look-at: with bit 3 of the camera flags (0x627F40) set, 0x464F80 (render -> 0x468BA0 ->
// 0x4611A0) rebuilds the rotation aiming at the car via 0x464BF0; it is cleared while our camera is written.
static constexpr U32 CamFlags=0x627f40;static unsigned char savedCamFlags=0;static bool flagsCleared=false;
static bool readCam(CamState&c){if(!fast_read::copy(c.pos,CamPosition,12)||!fast_read::copy(c.rot,CamRotation,36))return false;for(unsigned i=6;i<9;++i)c.rot[i]=-c.rot[i];return std::isfinite(c.pos[0])&&std::isfinite(c.rot[0]);}
// Chase views: the game's interpolated chase camera turned and moved by the head pose, through
// the same conversion the cockpit uses (verified there): head -> game angles a and offset o
// relative to zero; since cockpit R(a) = h(a)*C and R(0) = D*C (D = diag(1,1,-1)), the head acts in
// camera rows as R = h(a)*D * R_base, and the offset as world R_base^T * D * o.
// Chase look-at hook. Natively the game re-aims the chase camera at the car every rendered frame:
// 0x4611A0 -> 0x464F80(player, out, view) calls 0x464BF0(player, 0, out, 0x627EFC, 1) at 0x46527F
// when flag bit 3 is set, then copies the rotation into the render camera `out` (+0 position,
// +0x0C rotation); its sim step turns the camera only at 32 Hz. That call goes through
// nl_lookat_thunk: the game aims from the interpolated camera position at the interpolated car,
// then nl_lookat_post turns and moves the result by the head pose before it is copied. If chase
// renders stop reaching the hook, the old way is used instead (head applied before the render,
// look-at disabled).
extern "C" void __cdecl nl_lookat_post(U32 player,U32 zero,float*outPos,float*rotation,U32 one);
static bool lookAtBroken=false,chaseHeadPending=false,chaseHaveHead=false;static double chaseHead[9]{},chaseOffset[3]{};static float chaseS=0;static unsigned lookAtMissRun=0;static U64 lookAtApplied=0,lookAtOther=0,lookAtMissed=0;
static void traceRender(float s);
static void chaseCamera(float s){if(!camTrack.valid)return;CamState base;
 if(s<0)base=camTrack.cur;else{CarPose a,b,o;std::memcpy(a.pos,camTrack.prev.pos,12);std::memcpy(a.rot,camTrack.rotPrev,36);std::memcpy(b.pos,camTrack.cur.pos,12);std::memcpy(b.rot,camTrack.rotCur,36);
  float u=1;if(camTrack.curKey>camTrack.prevKey){const float shown=float(prevStep)+s*float(lastStep-prevStep);u=std::fmin(2.f,std::fmax(0.f,(shown-float(camTrack.prevKey))/float(camTrack.curKey-camTrack.prevKey)));}
  blendPose(a,b,u,o);for(unsigned i=0;i<3;++i)o.pos[i]=a.pos[i]+(b.pos[i]-a.pos[i])*s;std::memcpy(base.pos,o.pos,12);std::memcpy(base.rot,o.rot,36);}
 float head[7];const bool have=currentHead(head);float R[9],P[3];std::memcpy(R,base.rot,36);std::memcpy(P,base.pos,12);
 if(have){float hm[7];cameraHead(head,hm);const float zero[3]{},meters[3]{hm[4],hm[5],hm[6]};float a[3],o[3];game_pose::toGameAngles({hm[0],hm[1],hm[2],hm[3]},0,zero,a);game_pose::toGameOffset(meters,zero,0,zero,o);
  double h[3][3];gameCameraRotation(a,h);for(int i=0;i<3;++i)h[i][2]=-h[i][2];
  for(int i=0;i<3;++i)for(int j=0;j<3;++j){double v=0;for(int k=0;k<3;++k)v+=h[i][k]*base.rot[k*3+j];R[i*3+j]=float(v);}
  double d[3];for(int k=0;k<3;++k)d[k]=(k==2?-1.0:1.0)*std::fmax(-.75,std::fmin(.75,double(o[k])*runtimeConfig.positionUnitsPerMeter));
  for(int i=0;i<3;++i){double v=base.pos[i];for(int k=0;k<3;++k)v+=double(base.rot[k*3+i])*d[k];P[i]=float(v);}
  for(int i=0;i<3;++i){chaseOffset[i]=d[i];for(int j=0;j<3;++j)chaseHead[i*3+j]=h[i][j];}chaseHeadRender=renders;}
 if(lookAtPatched&&!lookAtBroken){ // the game aims first; nl_lookat_post adds the head
  for(unsigned i=0;i<9;++i)if(!std::isfinite(base.rot[i]))return;
  if(!fast_read::copy(savedCamPos,CamPosition,12)||!fast_read::copy(savedCamRot,CamRotation,36))return;
  auto*cp=reinterpret_cast<volatile float*>(std::uintptr_t(CamPosition));auto*cr=reinterpret_cast<volatile float*>(std::uintptr_t(CamRotation));for(unsigned i=0;i<3;++i)cp[i]=base.pos[i];for(unsigned i=0;i<9;++i)cr[i]=i>=6?-base.rot[i]:base.rot[i];
  camWritten=true;++chaseFrames;chaseHaveHead=have;chaseS=s;chaseHeadPending=true;return;}
 for(unsigned i=0;i<9;++i)if(!std::isfinite(R[i]))return;
 if(!fast_read::copy(savedCamPos,CamPosition,12)||!fast_read::copy(savedCamRot,CamRotation,36))return;
 auto*cp=reinterpret_cast<volatile float*>(std::uintptr_t(CamPosition));auto*cr=reinterpret_cast<volatile float*>(std::uintptr_t(CamRotation));for(unsigned i=0;i<3;++i)cp[i]=P[i];for(unsigned i=0;i<9;++i)cr[i]=i>=6?-R[i]:R[i];std::memcpy(chaseWritten,R,36);camWritten=true;++chaseFrames;
 auto*flags=reinterpret_cast<volatile unsigned char*>(std::uintptr_t(CamFlags));savedCamFlags=*flags;if(savedCamFlags&8){*flags=savedCamFlags&~8;flagsCleared=true;}
 if(have&&configuredMode==1&&nlCameraCommit)nlCameraCommit(); // the eyes are located against exactly this head pose
 traceRender(s);
}
extern "C" void __cdecl nl_lookat_post(U32,U32,float*outPos,float*rotation,U32){if(GetCurrentThreadId()!=ownerThread)return;if(!chaseHeadPending||reinterpret_cast<std::uintptr_t>(rotation)!=CamRotation){++lookAtOther;return;}chaseHeadPending=false;lookAtMissRun=0;
 float base[9],pos[3];if(!fast_read::copy(base,CamRotation,36)||!fast_read::copy(pos,U32(reinterpret_cast<std::uintptr_t>(outPos)),12))return;for(unsigned i=6;i<9;++i)base[i]=-base[i];
 if(chaseHaveHead){float R[9],P[3];for(int i=0;i<3;++i)for(int j=0;j<3;++j){double v=0;for(int k=0;k<3;++k)v+=chaseHead[i*3+k]*base[k*3+j];R[i*3+j]=float(v);}
  for(int i=0;i<3;++i){double v=pos[i];for(int k=0;k<3;++k)v+=double(base[k*3+i])*chaseOffset[k];P[i]=float(v);}
  bool ok=true;for(float v:R)ok&=std::isfinite(v);for(float v:P)ok&=std::isfinite(v);
  if(ok){auto*cr=reinterpret_cast<volatile float*>(std::uintptr_t(CamRotation));auto*cp=reinterpret_cast<volatile float*>(std::uintptr_t(CamPosition));auto*op=reinterpret_cast<volatile float*>(outPos);
   for(unsigned i=0;i<9;++i)cr[i]=i>=6?-R[i]:R[i];for(unsigned i=0;i<3;++i){cp[i]=P[i];op[i]=P[i];}std::memcpy(chaseWritten,R,36);}}
 ++lookAtApplied;if(chaseHaveHead&&configuredMode==1&&nlCameraCommit)nlCameraCommit();traceRender(chaseS);}
// Diagnostic ([VR] WatchCamera=1): a hardware write watch on the camera rotation during chase
// renders, recording which instructions rewrite it (armed/disarmed through a private exception).
static bool watchCamera=false;static U32 watchAddr=0;static U32 watchEip[16]{};static U32 watchHits[16]{};static U32 watchStack[16][6]{};static PVOID watchHandler=nullptr;static constexpr DWORD WatchArm=0xE0564331,WatchDisarm=0xE0564330;
static LONG CALLBACK watchVeh(EXCEPTION_POINTERS*e){auto*r=e->ExceptionRecord;auto*c=e->ContextRecord;
 if(r->ExceptionCode==WatchArm){c->Dr0=watchAddr;c->Dr7=(c->Dr7&~0xf0003ul)|1ul|((watchMode==2?3ul:1ul)<<16)|(3ul<<18);return EXCEPTION_CONTINUE_EXECUTION;} // mode 2: reads and writes
 if(r->ExceptionCode==WatchDisarm){c->Dr7&=~0xf0003ul;return EXCEPTION_CONTINUE_EXECUTION;}
 if(r->ExceptionCode==EXCEPTION_SINGLE_STEP&&(c->Dr6&1)){c->Dr6&=~1ul;const U32 eip=c->Eip;for(unsigned i=0;i<16;++i){if(watchEip[i]==eip||!watchEip[i]){if(!watchEip[i]){unsigned n=0;U32 v[64]{};fast_read::copy(v,c->Esp,sizeof v);for(U32 x:v)if(x>0x401000&&x<0x5b0000&&n<6)watchStack[i][n++]=x;}watchEip[i]=eip;++watchHits[i];break;}}return EXCEPTION_CONTINUE_EXECUTION;}
 return EXCEPTION_CONTINUE_SEARCH;}
static void watchArm(bool on){if(!watchCamera)return;if(!watchHandler)watchHandler=AddVectoredExceptionHandler(1,watchVeh);if(watchHandler)RaiseException(on?WatchArm:WatchDisarm,0,0,nullptr);}
// Diagnostic (InterpTest=3): raw dumps of car table entries 9..12 (0x1400 bytes each) at two sim
// steps 300 apart, to find the fields that move for the opponents.
// InterpTest=4: scan +-4 MB around the player car for objects whose first dword matches the player's
// (same class) and log their +0x330 positions at two steps, to locate the opponent cars.
static void scanCars(int step){static int first=-1;static unsigned done=0;if(interpTestMode!=4||done>=2)return;if(first<0)first=step;if(step!=first+600+600*int(done))return;
 const U32 player=indexed_lab::word(CarSlot);if(player<0x10000)return;U32 head=0;fast_read::copy(&head,player,4);
 wchar_t path[MAX_PATH];std::swprintf(path,MAX_PATH,L"%lscarscan_%u.txt",Root,done);FILE*f=_wfopen(path,L"w");if(!f)return;std::fprintf(f,"player %08X head %08X\n",player,head);
 static U32 chunk[0x10000];for(U32 base=(player>0x400000?player-0x400000:0x10000)&~0xfffu;base<player+0x400000;base+=sizeof chunk){if(!fast_read::copy(chunk,base,sizeof chunk))continue;
  for(U32 k=0;k<sizeof chunk/4;++k)if(chunk[k]==head){const U32 obj=base+k*4;CarPose pose;if(readPose(obj,pose))std::fprintf(f,"%08X %.2f %.2f %.2f\n",obj,pose.pos[0],pose.pos[1],pose.pos[2]);}}
 std::fclose(f);++done;}
// InterpTest=5: every 16 sim steps the player car struct (0x2000 bytes) and the arrow-key state, to
// find the fields that carry steering / throttle / brake input.
static void recordInputFields(){static FILE*f=nullptr;static unsigned rows=0;if(interpTestMode!=5||rows>=400)return;const U32 car=indexed_lab::word(CarSlot);if(car<0x10000)return;
 if(!f){wchar_t path[MAX_PATH];std::swprintf(path,MAX_PATH,L"%lsinput_fields.bin",Root);f=_wfopen(path,L"wb");if(!f)return;}
 static unsigned char buf[0x2000];std::memset(buf,0,sizeof buf);fast_read::copy(buf,car,sizeof buf);
 const unsigned keys=(GetAsyncKeyState(VK_LEFT)<0?1u:0)|(GetAsyncKeyState(VK_RIGHT)<0?2u:0)|(GetAsyncKeyState(VK_UP)<0?4u:0)|(GetAsyncKeyState(VK_DOWN)<0?8u:0);
 std::fwrite(&keys,4,1,f);std::fwrite(buf,sizeof buf,1,f);if(++rows%20==0)std::fflush(f);}
static void dumpCarStructs(int step){static int first=-1;static unsigned done=0;if(interpTestMode!=3||done>=2)return;if(first<0)first=step;if(step!=first+600*int(done)+600)return;
 wchar_t path[MAX_PATH];std::swprintf(path,MAX_PATH,L"%lscars_%u.bin",Root,done);FILE*f=_wfopen(path,L"wb");if(!f)return;static unsigned char buf[0x1400];
 for(U32 i=0;i<13;++i){const U32 car=indexed_lab::word(CarArray+4*i);std::memset(buf,0,sizeof buf);if(car>=0x10000)fast_read::copy(buf,car,sizeof buf);std::fwrite(&car,4,1,f);std::fwrite(buf,sizeof buf,1,f);}std::fclose(f);++done;}
// Diagnostic (InterpTest=6): per render, what is drawn: step, blend s, player car and camera poses.
static FILE*renderFile=nullptr;static unsigned renderRows=0;
static void traceRender(float s){if(interpTestMode!=6||renderRows>=20000)return;if(!renderFile){wchar_t path[MAX_PATH];std::swprintf(path,MAX_PATH,L"%lsrender_trace.csv",Root);renderFile=_wfopen(path,L"w");if(!renderFile)return;
  std::fprintf(renderFile,"ms,step,s,chase,px,py,pz,c0,c1,c2,c3,c4,c5,c6,c7,c8,qx,qy,qz,r0,r1,r2,r3,r4,r5,r6,r7,r8,steer,pk,ck,gx,gy,gz,g6,g7,g8,o1x,o1y,o1z,o2x,o2y,o2z\n");}
 const U32 player=indexed_lab::word(CarSlot);float car[12]{},cam[12]{};if(player>=0x10000){fast_read::copy(car,player+0x330,12);fast_read::copy(car+3,player+0x364,36);}fast_read::copy(cam,CamPosition,12);fast_read::copy(cam+3,CamRotation,36);int steer=0;if(player>=0x10000)fast_read::copy(&steer,player+0xd90,4);
 std::fprintf(renderFile,"%.3f,%d,%.4f,%d",qpcMs(),lastStep,s,chaseView()?1:0);for(float v:car)std::fprintf(renderFile,",%.6g",v);for(float v:cam)std::fprintf(renderFile,",%.6g",v);std::fprintf(renderFile,",%d,%d,%d",steer,camTrack.prevKey,camTrack.curKey);for(unsigned i=0;i<3;++i)std::fprintf(renderFile,",%.6g",camTrack.cur.pos[i]);for(unsigned i=6;i<9;++i)std::fprintf(renderFile,",%.6g",camTrack.cur.rot[i]);for(U32 i=1;i<3;++i){float q[3]{};const U32 o=indexed_lab::word(RaceList+4*i);if(o>=0x10000)fast_read::copy(q,o+0x330,12);for(float v:q)std::fprintf(renderFile,",%.6g",v);}std::fputc(10,renderFile);if(++renderRows%500==0)std::fflush(renderFile);}
static void interpolateBegin(){interpActive=false;camWritten=false;const bool chase=chaseView();if(!(camOwned||chase)||!clockFrequency.QuadPart)return;if(!interpEnabled&&!chase)return;
 const int step=int(indexed_lab::word(StepCounter));U32 cars[MaxCars]{};const U32 count=gatherCars(cars);
 const double now=qpcMs(),period=1000.0/64.0;
 if(step!=lastStep){lastStepChange=GetTickCount64();dumpCarStructs(step);scanCars(step);if(step%16==0)recordInputFields();}
 if(step!=lastStep){ // new sim state(s) since the last render
  // A stopped sim (pause menu) shifts the step timeline for good, and the origin below only drifts up 0.02 ms per step:
  // after a pause it stayed the pause length early and every render extrapolated to the cap (motion at 64 Hz only).
  if(stepTime[1]&&now-double(stepTime[1])>4*period)originValid=false;
  if(lastStep>=0&&step>lastStep&&step-lastStep<8){prevStep=lastStep;stepTime[0]=stepTime[1];}else{prevStep=-1;originValid=false;}
  lastStep=step;stepTime[1]=(long long)now;++interpSteps;
  // Step k is due at origin + k*period; renders see it a little later, so the origin tracks the earliest sighting (drifting up 0.02 ms/step).
  // Steps seen more than two periods late eight times in a row: the timeline moved (a stall the game did not catch up on).
  const double o=now-step*period;static int lateRun=0;if(originValid&&o>stepOrigin+2*period){if(++lateRun>=8)originValid=false;}else lateRun=0;
  stepOrigin=originValid?std::min(stepOrigin+.02,o):o;originValid=true;
  // How late steps are seen (a headset's frame wait makes the game run them up to a frame late):
  // a slowly decaying maximum (diagnostic: renders extrapolate up to s = 1.75 meanwhile).
  stepLate=std::fmin(2*period,std::fmax(now-(stepOrigin+step*period),stepLate*.995));
  // Tracks follow their car, not the list slot (the race list may reorder, e.g. by position).
  {static CarTrack previous[MaxCars];std::memcpy(previous,carTracks,sizeof carTracks);for(unsigned i=0;i<MaxCars;++i){carTracks[i]=CarTrack{};if(i<count)for(const auto&p:previous)if(p.valid&&p.car==cars[i]){carTracks[i]=p;break;}}}
  for(unsigned i=0;i<MaxCars;++i){auto&c=carTracks[i];const U32 car=i<count?cars[i]:0;CarPose pose;
   if(car<0x10000||!readPose(car,pose)){c.valid=false;c.car=0;continue;}
   if(c.car!=car||!c.valid){c.car=car;c.prev=pose;c.cur=pose;c.valid=true;}else{c.prev=c.cur;c.cur=pose;const float dx=c.cur.pos[0]-c.prev.pos[0],dy=c.cur.pos[1]-c.prev.pos[1],dz=c.cur.pos[2]-c.prev.pos[2];c.moved+=std::sqrt(dx*dx+dy*dy+dz*dz);}}
  carCount=count;
  // Chase views: the game's camera output itself is the sim-rate state to interpolate.
  CamState cs;const short mode=cameraMode();if(readCam(cs)){auto&c=camTrack;if(!c.valid||c.mode!=mode||prevStep<0){++camResets;c.prev=c.cur=cs;std::memcpy(c.rotPrev,cs.rot,36);std::memcpy(c.rotCur,cs.rot,36);c.prevKey=c.curKey=step;c.valid=true;c.mode=mode;}
   else{c.prev=c.cur;c.cur=cs;if(std::memcmp(cs.rot,c.rotCur,36)){int key=step;if(prevStep==step-1)++c.parityVotes[step&1];else{const unsigned turn=c.parityVotes[1]>2*c.parityVotes[0]?1u:c.parityVotes[0]>2*c.parityVotes[1]?0u:2u;if(turn<2&&unsigned(step&1)!=turn&&step-1>c.curKey)key=step-1;}
     std::memcpy(c.rotPrev,c.rotCur,36);std::memcpy(c.rotCur,cs.rot,36);c.prevKey=c.curKey;c.curKey=key;}
    else if(step-c.curKey>=3){std::memcpy(c.rotPrev,c.rotCur,36);c.prevKey=c.curKey;}} /* not turning: stop extrapolating */}else camTrack.valid=false;}
 float s=1;if(prevStep<0||!interpEnabled){++interpHolds;if(interpEnabled)++holdGaps;s=-1;}
 if(s>=0){
 // Show the world one step in the past: between the previous and the newest observed step.
 const double shown=now-period,t0=stepOrigin+prevStep*period,t1=stepOrigin+lastStep*period;s=float((shown-t0)/(t1-t0));if(!(s>=0))s=0;if(s>1.75f)s=1.75f; // the next step is seen up to a frame late: extrapolate meanwhile instead of holding
 if(s>1&&now-double(stepTime[1])>4*period)s=1; // the sim stopped (pause menu): show its last state, not one extrapolated
 for(unsigned i=0;i<MaxCars;++i){auto&c=carTracks[i];if(!c.valid)continue;CarPose now2;if(!readPose(c.car,now2)||std::memcmp(&now2,&c.cur,sizeof now2)){c.valid=false;++carInvalid;if(c.car==indexed_lab::word(CarSlot))++playerInvalid;continue;} // changed outside a step: leave it
  c.saved=now2;CarPose o;blendPose(c.prev,c.cur,s,o);writePose(c.car,o);}
 interpActive=true;++interpFrames;}
 if(chase){chaseCamera(s);return;}
 if(s<0)return;
 // Cockpit camera from the interpolated player car and the newest head angles/offset.
 const U32 player=indexed_lab::word(CarSlot);CarPose pc;float ang[3],off[3];if(player<0x10000||!readPose(player,pc)||!readFloats(CameraAngles,ang)||!readFloats(CameraOffset,off))return;
 if(!fast_read::copy(savedCamPos,CamPosition,12)||!fast_read::copy(savedCamRot,CamRotation,36))return;
 double h[3][3];gameCameraRotation(ang,h);const float*C=pc.rot;float R[9],P[3];
 for(int i=0;i<3;++i)for(int j=0;j<3;++j){double v=0;for(int k=0;k<3;++k)v+=h[i][k]*C[k*3+j];R[i*3+j]=float(i==2?-v:v);} // stored third row is the view row negated
 for(int i=0;i<3;++i){double v=pc.pos[i];for(int k=0;k<3;++k)v+=double(C[k*3+i])*off[k];P[i]=float(v);}
 auto*cp=reinterpret_cast<volatile float*>(std::uintptr_t(CamPosition));auto*cr=reinterpret_cast<volatile float*>(std::uintptr_t(CamRotation));for(unsigned i=0;i<3;++i)cp[i]=P[i];for(unsigned i=0;i<9;++i)cr[i]=R[i];camWritten=true;traceRender(s);}
static void interpolateEnd(){if(flagsCleared){*reinterpret_cast<volatile unsigned char*>(std::uintptr_t(CamFlags))=savedCamFlags;flagsCleared=false;}if(camWritten){auto*cp=reinterpret_cast<volatile float*>(std::uintptr_t(CamPosition));auto*cr=reinterpret_cast<volatile float*>(std::uintptr_t(CamRotation));for(unsigned i=0;i<3;++i)cp[i]=savedCamPos[i];for(unsigned i=0;i<9;++i)cr[i]=savedCamRot[i];camWritten=false;}
 if(!interpActive)return;interpActive=false;for(auto&c:carTracks)if(c.valid)writePose(c.car,c.saved);}
using XrBeginFn=U32(__stdcall*)();static XrBeginFn nlXrBegin=nullptr;
// Rear-view mirror on the car's mirror ([VR] MirrorOnCar=1): the glass is a rectangle in car-local
// game units (MirrorCenter x,y,z with +x right, +y up, -z forward like the cockpit camera offset;
// MirrorSize w,h; MirrorPitch > 0 tilts its top forward, < 0 toward the driver). Defaults measured
// from the 356 cockpit mesh (glass corners from a TL dump, unprojected with the main pinhole). Every cockpit render its corners go
// to the backend in this frame's source-camera coordinates: world = car + C^T*local, source =
// R*(world - camera) with the camera fields the render is about to use (0x627EFC third row negated).
using MirrorQuadFn=U32(__stdcall*)(const float*,U32);static MirrorQuadFn nlSetMirrorQuad=nullptr;static U64 mirrorQuadFrames=0;static float mirrorLast[12]{};
static void updateCarMirror(){if(!mirrorOnCar||!camOwned||!nlSetMirrorQuad)return;const U32 car=indexed_lab::word(CarSlot);CarPose pc;float pos[3],rot[9];
 if(car<0x10000||!readPose(car,pc)||!fast_read::copy(pos,CamPosition,12)||!fast_read::copy(rot,CamRotation,36))return;for(unsigned i=6;i<9;++i)rot[i]=-rot[i];
 const double a=mirrorPitch*.017453292519943295,up[3]{0,std::cos(a),-std::sin(a)};const double hw=mirrorSize[0]/2,hh=mirrorSize[1]/2;
 const double local[4][3]{{mirrorCenter[0]-hw,mirrorCenter[1]+hh*up[1],mirrorCenter[2]+hh*up[2]},{mirrorCenter[0]+hw,mirrorCenter[1]+hh*up[1],mirrorCenter[2]+hh*up[2]},
                          {mirrorCenter[0]-hw,mirrorCenter[1]-hh*up[1],mirrorCenter[2]-hh*up[2]},{mirrorCenter[0]+hw,mirrorCenter[1]-hh*up[1],mirrorCenter[2]-hh*up[2]}};
 float out[12];for(unsigned v=0;v<4;++v){double w[3];for(int i=0;i<3;++i){w[i]=pc.pos[i];for(int k=0;k<3;++k)w[i]+=double(pc.rot[k*3+i])*local[v][k];}
  for(int i=0;i<3;++i){double s=0;for(int k=0;k<3;++k)s+=double(rot[i*3+k])*(w[k]-pos[k]);out[v*3+i]=float(s);}}
 for(float f:out)if(!std::isfinite(f))return;std::memcpy(mirrorLast,out,48);if(nlSetMirrorQuad(out,1)==nfs5_live::Ok)++mirrorQuadFrames;}
// The car mirror glass, fixed in the car: the offline table (mirror_points_table.hpp, from the car models) gives
// its corners in CRP model coordinates for the cockpit's base camera offset (several glasses on one offset, the
// 959 and 993: the car's half width and length pick one). The car frame is (-x, y - H, -z) with the game's own
// half height H of the car (car+0x3AC, as it counts the roof parts), and every cockpit render the corners go to the
// driver in this render's source-camera coordinates (source = R*(car + C^T*corner - camera), R the rotation at
// 0x627EFC). Cars without an entry (550, 928, GT1: no interior mirror) keep the floating mirror.
using HoldGlassFn=U32(__stdcall*)(const float*,U32);static HoldGlassFn nlSetMirrorHold=nullptr;static HoldGlassFn nlSetMirrorShape=nullptr; /* the visible part of the glass and its outline (mirror_points_table.hpp) */static U64 glassHeldFrames=0;static int mirrorEntryIndex=-1;
static void placeCarGlass(){if(!nlSetMirrorHold||!camOwned)return;const U32 car=indexed_lab::word(CarSlot);CarPose pc;float pos[3],rot[9],half[3];
 if(car<0x10000||!readPose(car,pc)||!fast_read::copy(half,car+0x3a8,12)||!fast_read::copy(pos,CamPosition,12)||!fast_read::copy(rot,CamRotation,36))return; // rows as stored: VrCarMirrorCheck measured +z ahead
 if(!std::isfinite(half[1]))return;const auto*named=carName[0]?mirror_points::FindNamed(carName,half[1]):nullptr;const auto*entry=named?nullptr:mirror_points::Find(camBaseOffset,half); // by the car's name, else its base offset
 if(!named&&!entry)return;const float*corners=named?named->corners:entry->corners;mirrorEntryIndex=named?int(named-mirror_points::kNamed):1000+int(entry-mirror_points::kEntries);
 // Mirror mode (a mirrored track): the game draws the car with its frame's x negated and the picture with x negated, so the
 // car sits on screen as on any track. The driver's source space is the picture's: x negated once more, nothing swapped
 // (VrCarMirrorCheck on a mirrored track: the glass found in the frame at +0.302, this one at -0.302 before).
 const bool mirrored=indexed_lab::word(0x65742c)!=0;float out[12],shape[28+15*mirror_points::MaxMesh];
 const auto toSource=[&](const float*c,float*o,unsigned points=4){for(unsigned v=0;v<points;++v){const float*l=c+3*v;const double local[3]{mirrored?l[0]:-l[0],l[1]-half[1],-l[2]};double w[3];
   for(int i=0;i<3;++i){w[i]=pc.pos[i];for(int k=0;k<3;++k)w[i]+=double(pc.rot[k*3+i])*local[k];}
   for(int i=0;i<3;++i){double s=0;for(int k=0;k<3;++k)s+=double(rot[i*3+k])*(w[k]-pos[k]);o[v*3+i]=float(i==0&&mirrored?-s:s);}}};
 toSource(corners,out);toSource(named?named->visible:entry->visible,shape); // the glass, and the opaque part of its texture the mirror image goes on
 const float*outline=named?named->outline:entry->outline;const int count=named?named->outlineCount:entry->outlineCount;
 for(int j=0;j<8;++j){shape[12+2*j]=outline[2*j];shape[13+2*j]=outline[2*j+1];}
 const int mesh=named?named->mesh:entry->mesh;const unsigned triangles=mesh>=0?unsigned(mirror_points::kMeshes[mesh].count):0; // faceted glass: the image goes on its triangles
 if(triangles){const float*d=mirror_points::kMeshes[mesh].data;toSource(d,shape+28,3*triangles);std::memcpy(shape+28+9*triangles,d+9*triangles,6*triangles*sizeof(float));}
 for(float f:out)if(!std::isfinite(f))return;for(unsigned j=0;j<28+15*triangles;++j)if(!std::isfinite(shape[j]))return;
 const int maskIndex=named?named->mask:entry->mask;
 const bool masked=triangles&&maskIndex>=0&&nlSetSideMask&&nlSetSideMask(2,mirror_points::kMasks[maskIndex],U32(sizeof mirror_points::kMasks[0]))==nfs5_live::Ok; // the glass the game paints: the image goes there
 if(nlSetMirrorShape)nlSetMirrorShape(shape,U32(count)|triangles<<8|U32(masked)<<16);if(nlSetMirrorHold(out,1)==nfs5_live::Ok)++glassHeldFrames;}
// The speedometer and tachometer dials, fixed in the car like the mirror glass: the offline table (dash_points_table.hpp,
// from the car models, by the car's name) gives each dial square in CRP model coordinates; every cockpit render the
// driver gets its corners in this render's source-camera coordinates (TL, TR, BL, BR of the HUD gauge image, lifted in
// front of the 3D needle toward the camera), the image's part on the face and the needle pivot, so it needs no search
// of the frame's vertices. Per dial 20 floats: gauge, corners 12, clip 4, pivot 3. A car without an entry keeps the search.
using DashDialsFn=U32(__stdcall*)(const float*,U32);static DashDialsFn nlSetDashDials=nullptr;static U64 dashPlacedFrames=0;
static void placeDashDials(){if(!nlSetDashDials||!camOwned||!carName[0])return;const U32 car=indexed_lab::word(CarSlot);CarPose pc;float pos[3],rot[9],half[3];
 if(car<0x10000||!readPose(car,pc)||!fast_read::copy(half,car+0x3a8,12)||!fast_read::copy(pos,CamPosition,12)||!fast_read::copy(rot,CamRotation,36)||!std::isfinite(half[1]))return;
 const auto*named=dash_points::FindNamed(carName,camBaseOffset,half[1]);if(!named)return;
 const bool world=indexed_lab::word(0x65742c)!=0; // mirror mode: the car frame's x negated, and the picture's (see placeCarGlass)
 const auto toSource=[&](const double*l,double*o){const double local[3]{world?l[0]:-l[0],l[1]-half[1],-l[2]};double w[3];
   for(int i=0;i<3;++i){w[i]=pc.pos[i];for(int k=0;k<3;++k)w[i]+=double(pc.rot[k*3+i])*local[k];}
   for(int i=0;i<3;++i){double s=0;for(int k=0;k<3;++k)s+=double(rot[i*3+k])*(w[k]-pos[k]);o[i]=i==0&&world?-s:s;}};
 float out[2*20];U32 count=0;
 for(unsigned d=0;d<named->dials&&d<2;++d){const auto&q=named->dial[d];float*o=out+20*count;
  const bool swap=q.mirrored!=0; // the image reads right and down on screen: a mirrored face takes the other side as s = 0
  double c[4][3],pivot[3];const double origin[3]{q.origin[0],q.origin[1],q.origin[2]};toSource(origin,pivot);
  for(unsigned k=0;k<4;++k){const double s=(swap?1-(k&1):(k&1))-.5,t=(k>>1)-.5;double l[3];for(int j=0;j<3;++j)l[j]=q.origin[j]+s*q.a[j]+t*q.b[j];toSource(l,c[k]);}
  double ea[3],eb[3],n[3];for(int j=0;j<3;++j){ea[j]=c[1][j]-c[0][j];eb[j]=c[2][j]-c[0][j];}
  n[0]=ea[1]*eb[2]-ea[2]*eb[1];n[1]=ea[2]*eb[0]-ea[0]*eb[2];n[2]=ea[0]*eb[1]-ea[1]*eb[0];const double ln=std::sqrt(n[0]*n[0]+n[1]*n[1]+n[2]*n[2]);if(!(ln>0))continue;
  const double toward=(n[0]*pivot[0]+n[1]*pivot[1]+n[2]*pivot[2])>0?-1:1; // the normal toward the camera (the source origin)
  if(!(pivot[2]>0.05))continue; // behind the camera (looking back): the HUD gauge stays off this dial
  o[0]=float(q.gauge);for(unsigned k=0;k<4;++k)for(int j=0;j<3;++j)o[1+k*3+j]=float(c[k][j]+toward*q.lift*n[j]/ln);
  o[13]=swap?1-q.clip[2]:q.clip[0];o[14]=q.clip[1];o[15]=swap?1-q.clip[0]:q.clip[2];o[16]=q.clip[3];for(int j=0;j<3;++j)o[17+j]=float(pivot[j]);
  bool finite=true;for(int j=0;j<20;++j)finite&=std::isfinite(o[j]);if(finite)++count;}
 if(count&&nlSetDashDials(out,count)==nfs5_live::Ok)++dashPlacedFrames;}
// The head rotation H of this render for nl_env_view: cockpit h(angles) h(base)^T (the base angles are the car's
// flat-screen view), chase the head rotation applied after the game's look-at; none without a head.
static void updateEnvFix(){envActive=false;if(!fixReflections||!envPatched)return;double H[3][3]{{1,0,0},{0,1,0},{0,0,1}};
 if(camOwned){float ang[3];if(!readFloats(CameraAngles,ang))return;double a[3][3],b[3][3];gameCameraRotation(ang,a);gameCameraRotation(camBase,b);
  for(int i=0;i<3;++i)for(int j=0;j<3;++j){double v=0;for(int k=0;k<3;++k)v+=a[i][k]*b[j][k];H[i][j]=v;}}
 else if(chaseView()){if(chaseHeadRender!=renders)return;for(int i=0;i<3;++i)for(int j=0;j<3;++j)H[i][j]=chaseHead[i*3+j];}else return;
 const double s=indexed_lab::word(0x65742c)?-1:1,sg[3]={s,1,1};for(int i=0;i<3;++i)for(int j=0;j<3;++j)envK[i*3+j]=float(sg[i]*H[i][j]*sg[j]);envActive=true;}
extern "C" void __cdecl nl_pre_render(){++renders;if(GetCurrentThreadId()!=ownerThread||stopped)return;
 if(configuredMode==1&&nlXrBegin)nlXrBegin(); // wait for this display frame first: fresh head pose, stable interpolation time
 applyCamera();interpolateBegin();updateEnvFix();updateCarMirror();if(!mirrorOnCar)placeCarGlass();placeDashDials();placeSideGlass();placeHudObstacles();watchCamera=watchCameraIni;if(watchMode==2){const U32 car=indexed_lab::word(CarSlot);if(car>=0x10000&&(camOwned||chaseView())){watchAddr=car+0x330;watchArm(true);}}else if(camWritten&&!camOwned){watchAddr=CamRotation;watchArm(true);}
 // InterpTest=2: turn the player car 15 degrees about its up axis for the render only (camera untouched),
 // to see which drawn parts follow the +0x364 rotation.
 if(interpTestMode==2){rotTestCar=indexed_lab::word(CarSlot);float r[9];if(rotTestCar>=0x10000&&fast_read::copy(r,rotTestCar+0x364,36)){std::memcpy(rotTestSaved,r,36);const float c=std::cos(.2618f),s=std::sin(.2618f);
  auto*w=reinterpret_cast<volatile float*>(std::uintptr_t(rotTestCar+0x364));for(int j=0;j<3;++j){w[0*3+j]=c*r[j]+s*r[6+j];w[2*3+j]=-s*r[j]+c*r[6+j];}}else rotTestCar=0;}}
extern "C" void __cdecl nl_post_render(){if(GetCurrentThreadId()!=ownerThread)return;watchArm(false);
 if(rotTestCar){auto*w=reinterpret_cast<volatile float*>(std::uintptr_t(rotTestCar+0x364));for(int i=0;i<9;++i)w[i]=rotTestSaved[i];rotTestCar=0;}
 if(chaseHeadPending){chaseHeadPending=false;++lookAtMissed;if(++lookAtMissRun>=10)lookAtBroken=true;}interpolateEnd();}
// Camera trace (SimMotion runs): actual Main view matrix, car frame and the angle/offset inputs,
// to measure how the game composes its camera from what camera follow writes.
static FILE*cameraTrace=nullptr;static unsigned cameraTraceRows=0;
static void traceCamera(const SceneSnapshot&s){if(!(simMotion||tickTrace)||cameraTraceRows>=4000)return;
 if(!cameraTrace){wchar_t path[MAX_PATH];std::swprintf(path,MAX_PATH,L"%lscamera_trace.csv",Root);cameraTrace=_wfopen(path,L"w");if(!cameraTrace)return;
  std::fprintf(cameraTrace,"flip,qpc,a0,a1,a2,a3,a4,a5,a6,a7,a8,a9,a10,a11,a12,a13,a14,a15,c0,c1,c2,c3,c4,c5,c6,c7,c8,px,py,pz,ang0,ang1,ang2,off0,off1,off2,wang0,wang1,wang2,woff0,woff1,woff2,o1x,o1y,o1z,o2x,o2y,o2z\n");}
 float a[16],c[9]{},p[3]{},ang[3]{},off[3]{};std::memcpy(a,s.matrix_bits,64);const U32 car=indexed_lab::word(CarSlot);
 if(car)fast_read::copy(c,car+0x364,36),fast_read::copy(p,car+0x330,12);fast_read::copy(ang,CameraAngles,12);fast_read::copy(off,CameraOffset,12);LARGE_INTEGER q;QueryPerformanceCounter(&q);
 std::fprintf(cameraTrace,"%u,%lld",flips,(long long)q.QuadPart);for(float v:a)std::fprintf(cameraTrace,",%.9g",v);for(float v:c)std::fprintf(cameraTrace,",%.9g",v);for(float v:p)std::fprintf(cameraTrace,",%.9g",v);
 for(float v:ang)std::fprintf(cameraTrace,",%.9g",v);for(float v:off)std::fprintf(cameraTrace,",%.9g",v);for(float v:camAngles)std::fprintf(cameraTrace,",%.9g",v);for(float v:camOffset)std::fprintf(cameraTrace,",%.9g",v);
 for(U32 i=9;i<11;++i){float q[3]{};const U32 other=indexed_lab::word(0x5e8c00+4*i);if(other>=0x10000)fast_read::copy(q,other+0x330,12);for(float v:q)std::fprintf(cameraTrace,",%.9g",v);}
 std::fprintf(cameraTrace,"\n");if(++cameraTraceRows%200==0)std::fflush(cameraTrace);}
static void restoreFov(){if(!fovOwned)return;for(unsigned i=0;i<5;++i){if(i==4&&!fovDll)break;auto*f=reinterpret_cast<volatile float*>(fovField(i));if(*f==fovWritten[i])*f=fovOriginal[i];}fovOwned=false;}
static nfs5_commands::Alias commandAliases[3];
struct ProgramState{nfs5_live_source::Entry entry{};nfs5_live_source::Program program{};nfs5_live_source::Workspace work{};nfi_link::ObjectLinkSnapshot link{};};
static ProgramState programs[8];
struct Active{bool uiExcluded=false;U32 priorDomain=0;U64 priorPresentation=0;nfs5_presentation::Witness ui{};U32 tag=0,ret=0,node=0,primary=0,secondary=0;int programIndex=-1;bool passStarted=false,prepared=false;U64 draw=0;nfi_link::Token linkToken{};unsigned gateToken=nfs5_gate::NoEvent;nfs5_live_source::BaseCall base{};U32 priorWarm=0,priorWarmContext=0,priorProducer=0,priorContext=0,priorNode=0,priorProgram=0;};
static Active active[64];
static SourceProgramProof programProofs[256];static unsigned programProofCount=0;static U64 knownPartDraws=0;
static UnknownDraw unknownDraws[12288]{};static unsigned unknownCount=0,unknownOverflow=0;
static bool sameMainCamera(const SceneSnapshot&a,const SceneSnapshot&b){return a.coherent&&b.coherent&&a.frame_before==b.frame_before&&a.view==b.view&&a.eagl==b.eagl&&a.matrix==b.matrix&&a.view_mode==b.view_mode&&a.mirror_flag==b.mirror_flag&&!std::memcmp(a.matrix_bits,b.matrix_bits,64)&&!std::memcmp(a.projection_bits,b.projection_bits,64)&&!std::memcmp(a.viewport_bits,b.viewport_bits,16);}
static bool gateCameraStable(){return nfs5_gate::valid(gateOwner)&&nfs5_owner_camera::stable(linkRead,nullptr,cameraKey);}
static nfs5_gate::Saved gateSaved(const NativeSavedFrame&f){nfs5_gate::Saved out;static_assert(sizeof(out)==sizeof(f));std::memcpy(&out,&f,sizeof(out));return out;}
static void patchFailFast(){criticalPatch=true;if(emergency!=INVALID_HANDLE_VALUE){DWORD n=0;WriteFile(emergency,&codeResult,sizeof(codeResult),&n,nullptr);FlushFileBuffers(emergency);}if(authorizedPid&&GetCurrentProcessId()==authorizedPid)TerminateProcess(GetCurrentProcess(),0xe0000063);for(;;)Sleep(1000);}
static bool codeTransaction(bool uninstall){visibility_patch::Patch changes[CodeCount];std::memcpy(changes,codePatches,sizeof(changes));if(uninstall)for(auto&p:changes){unsigned char old[5];std::memcpy(old,p.from,5);std::memcpy(p.from,p.to,5);std::memcpy(p.to,old,5);}visibility_patch::Range ranges[]{{reinterpret_cast<std::uintptr_t>(thunks),HookCount*256},{reinterpret_cast<std::uintptr_t>(zeroStubs),ZeroCount*256},{reinterpret_cast<std::uintptr_t>(producerStub),256}};codeResult=visibility_patch::apply(changes,CodeCount,ranges,3);if(visibility_patch::requiresFailFast(codeResult))patchFailFast();if(codeResult.status==visibility_patch::Status::Ok){codeOwned=!uninstall;return true;}return false;}
static void status(){wchar_t path[MAX_PATH];std::swprintf(path,MAX_PATH,L"%lsstatus_%lu.json",Root,GetCurrentProcessId());FILE*f=_wfopen(path,L"w");if(!f)return;nfs5_live::Counters c;if(nlCounters)nlCounters(&c,sizeof(c));const auto q=lifecycle.summary();
 std::fprintf(f,"{\"pid\":%lu,\"thread\":%lu,\"session\":%llu,\"mode\":%u,\"installed\":%u,\"stopped\":%u,\"armed\":%u,\"depth\":%u,\"flips\":%u,\"owners\":%u,\"programs\":[%llu,%llu],\"producers\":[%llu,%llu],\"bases\":[%llu,%llu],\"partScopes\":[%llu,%llu],\"partDraws\":%llu,\"hudPrograms\":%llu,\"hudFailures\":%llu,\"gateEvents\":%llu,\"promotions\":%llu,\"sourceReads\":%llu,\"sourceBytes\":%llu,\"lastMainMs\":%.4f,\"lastFlipMs\":%.4f,\"lifecycle\":[%llu,%llu,%llu,%llu],\"backend\":[%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu],\"xr\":[%llu,%llu,%llu,%llu,%llu,%llu],\"xrLastResult\":%d,\"xrSessionState\":%u,\"failures\":[",GetCurrentProcessId(),ownerThread,(unsigned long long)captureId,configuredMode,installed,stopped,armed,depth,flips,owners,(unsigned long long)knownPrograms,(unsigned long long)unknownPrograms,(unsigned long long)knownProducers,(unsigned long long)unknownProducers,(unsigned long long)knownBases,(unsigned long long)unknownBases,(unsigned long long)partAccepted,(unsigned long long)partRejected,(unsigned long long)knownPartDraws,(unsigned long long)hudPrograms,(unsigned long long)hudFailures,(unsigned long long)gateTotal,(unsigned long long)unionPromoted,(unsigned long long)sourceReads,(unsigned long long)sourceBytes,lastMainMs,lastFlipMs,(unsigned long long)q.begun,(unsigned long long)q.sealed,(unsigned long long)q.partial,(unsigned long long)q.invalid,(unsigned long long)c.begun,(unsigned long long)c.bound,(unsigned long long)c.appended,(unsigned long long)c.ended,(unsigned long long)c.rendered,(unsigned long long)c.renderFailed,(unsigned long long)c.restored,(unsigned long long)c.rejected,(unsigned long long)c.xrWaited,(unsigned long long)c.xrBegun,(unsigned long long)c.xrLocated,(unsigned long long)c.xrSubmitted,(unsigned long long)c.xrSkipped,(unsigned long long)c.xrErrors,int(c.xrLastResult),c.xrSessionState);
 for(unsigned i=0;i<12;++i)std::fprintf(f,"%s%llu",i?",":"",(unsigned long long)failures[i]);std::fprintf(f,"],\"appendStatus\":[");for(unsigned i=0;i<12;++i)std::fprintf(f,"%s%llu",i?",":"",(unsigned long long)appendStatus[i]);std::fprintf(f,"],\"hudBackend\":[%llu,%llu,%llu,%llu],\"reason\":\"%s\",",(unsigned long long)c.hudDomainCalls,(unsigned long long)c.hudTriangles,(unsigned long long)c.hudFrames,(unsigned long long)c.hudRejected,reason);
  LARGE_INTEGER now;QueryPerformanceCounter(&now);const double elapsedMs=clockFrequency.QuadPart?double(now.QuadPart-qpcStart.QuadPart)*1000/double(clockFrequency.QuadPart):0;const double tscPerMs=elapsedMs>0?double(__builtin_ia32_rdtsc()-tscStart)/elapsedMs:0;
  std::fprintf(f,"\"emptyOwners\":%llu,\"closureFail\":[",(unsigned long long)emptyOwners);for(unsigned i=0;i<8;++i)std::fprintf(f,"%s%llu",i?",":"",(unsigned long long)closureFail[i]);std::fprintf(f,"],\"drops\":{");for(unsigned i=0,n=0;i<DropCount;++i)if(drops[i])std::fprintf(f,"%s\"%s\":%llu",n++?",":"",DropNames[i],(unsigned long long)drops[i]);std::fprintf(f,"},\"dropStreakMax\":%u,\"lastDrop\":\"%s\",\"nearestOpponent\":%.2f,",dropStreakMax,lastDrop,nearestOpponent);{std::uint64_t jc[3];vr_input::calls(jc);std::fprintf(f,"\"joy\":[%u,%llu,%llu,%llu,%llu],\"pad\":{\"valid\":%u,\"presses\":%llu,\"profile\":\"%s\",\"values\":[",joySlots,(unsigned long long)vr_input::polls(),(unsigned long long)jc[0],(unsigned long long)jc[1],(unsigned long long)jc[2],padValid,(unsigned long long)padPresses,padProfile);for(unsigned i=0;i<13;++i)std::fprintf(f,"%s%.3f",i?",":"",padValues[i]);std::fprintf(f,"],\"pointerMoves\":%llu,\"pointerClicks\":%llu,\"windowRaises\":%llu,\"testSubclassed\":%d},",(unsigned long long)pointerMoves,(unsigned long long)pointerClicks,(unsigned long long)windowRaises,testBelow?1:0);std::fprintf(f,"\"interpDiag\":[%llu,%llu,%llu,%llu,%.2f],\"lookAt\":[%d,%d,%llu,%llu,%llu],",(unsigned long long)holdGaps,(unsigned long long)carInvalid,(unsigned long long)playerInvalid,(unsigned long long)camResets,stepLate,lookAtPatched?1:0,lookAtBroken?1:0,(unsigned long long)lookAtApplied,(unsigned long long)lookAtOther,(unsigned long long)lookAtMissed);{const U32 rl=indexed_lab::word(0x60c904),ri=indexed_lab::word(0x60c95c);U32 rec=0;if(rl>=0x10000&&ri<16){const U32 arr=indexed_lab::word(rl);if(arr>=0x10000)rec=indexed_lab::word(arr+4*ri);}const int inRace=int(indexed_lab::word(0x60c970)&0xff);std::fprintf(f,"\"race\":[%d,%d,%d,%d,%d,%d],",int(indexed_lab::word(0x657424)),inRace,rec>=0x10000?int(indexed_lab::word(rec+0x40)):-1,inRace?raceState():-9,int(cameraMode()),chaseView()?1:0);}std::fprintf(f,"\"lod\":[%d,%.1f,%d,%.2f,%.2f,%u],\"mirrorDistance\":[%d,%.3f],\"viewDistance\":[%d,%d,%d,%.3f,%.1f],\"sceneLod\":[%d,%.2f,%u],\"sceneLodTally\":[%u,%u,%u,%u,%u,%u,%u,%u,%u],\"envFix\":[%d,%llu,%llu],\"sides\":[%d,%d,%llu,%llu,%.4f,%llu,%llu,%llu],\"gameSize\":[%u,%u],\"sky\":[%d,%llu,%llu],\"faces\":[%d,%llu,%llu,%u,%llu,%llu,%llu,%llu,%llu,%llu,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f],",lodOwned?1:0,lodK,fovOwned?1:0,fovOriginal[0],fovWritten[0],lodBase,mirrorDistOwned?1:0,mirrorDistK,viewDistOwned[0]?1:0,viewDistOwned[1]?1:0,viewDistOwned[2]?1:0,viewDistK,viewDistance,sceneLodPatched?1:0,sceneLodK,sceneLodCalls,sceneSeen,scenePickChanged,sceneKept,sceneLast[0],sceneLast[1],sceneLast[2],sceneLast[3],sceneLast[4],sceneLast[5],envPatched?1:0,(unsigned long long)envCalls,(unsigned long long)envFixed,sidesPatched?1:0,sideCamPatched?1:0,(unsigned long long)sideRenders,(unsigned long long)sidePasses,sideRenders?sideMs/double(sideRenders):0.0,(unsigned long long)sideTags,(unsigned long long)sideSnaps,(unsigned long long)sideCams,indexed_lab::word(0x619784),indexed_lab::word(0x619788),skyPatched?1:0,(unsigned long long)skyCalls[0],(unsigned long long)skyCalls[1],reflectionFaces?1:0,(unsigned long long)facePasses,(unsigned long long)faceBoots,faceCoveredMask,(unsigned long long)facePerFace[0],(unsigned long long)facePerFace[1],(unsigned long long)facePerFace[2],(unsigned long long)facePerFace[3],(unsigned long long)facePerFace[4],(unsigned long long)facePerFace[5],facePerFace[0]?faceMs[0]/double(facePerFace[0]):0.0,facePerFace[1]?faceMs[1]/double(facePerFace[1]):0.0,facePerFace[2]?faceMs[2]/double(facePerFace[2]):0.0,facePerFace[3]?faceMs[3]/double(facePerFace[3]):0.0,facePerFace[4]?faceMs[4]/double(facePerFace[4]):0.0,facePerFace[5]?faceMs[5]/double(facePerFace[5]):0.0);std::fprintf(f,"\"analog\":[%d,%ld,%ld,%ld,%ld],\"simCommand\":[%d,%d,%llu],\"test\":[%d,%u,%d],",inputHooked?1:0,long(analogWrites),long(analogSteer),long(analogThrottle),long(analogBrake),simCommand,simCommandLast,simCommandsSent,testControlOn?1:0,testLines,testLast);{float cp[3]{};const U32 car=indexed_lab::word(CarSlot);if(car>=0x10000)fast_read::copy(cp,car+0x330,12);std::fprintf(f,"\"carPos\":[%.2f,%.2f,%.2f],",cp[0],cp[1],cp[2]);}std::fprintf(f,"\"watch\":[");}for(unsigned i=0;i<16&&watchEip[i];++i)std::fprintf(f,"%s\"%08X:%u:%08X:%08X:%08X:%08X:%08X:%08X\"",i?",":"",watchEip[i],watchHits[i],watchStack[i][0],watchStack[i][1],watchStack[i][2],watchStack[i][3],watchStack[i][4],watchStack[i][5]);{unsigned tracks=0;for(const auto&c:carTracks)tracks+=c.valid?1:0;std::fprintf(f,"],\"cars\":[%u,%u,%u],\"carMoved\":[",carCount,tracks,indexed_lab::word(CarCountSlot));for(U32 i=0;i<MaxCars;++i)std::fprintf(f,"%s%.0f",i?",":"",carTracks[i].valid?carTracks[i].moved:-1.f);std::fprintf(f,"],");}std::fprintf(f,"\"interpOn\":%d,\"interpToggles\":%llu,\"mirrorOnCar\":%llu,\"mirrorHeld\":%llu,\"dashPlaced\":%llu,\"showcase\":[%u,%llu,%llu],\"preloadWait\":[%u,%llu],\"sideMirrors\":[%d,%llu,%d,%d],\"cockpit\":[%.4f,%.4f,%.4f,%d],\"car\":\"%s\",\"halfHeight\":%.4f,\"seat\":\"%s\",\"seatAdjust\":[%.3f,%.3f],\"glowSkips\":%llu,\"glowLimits\":[%llu,%.4f,%llu,%llu]",interpEnabled?1:0,(unsigned long long)interpToggles,(unsigned long long)mirrorQuadFrames,(unsigned long long)glassHeldFrames,(unsigned long long)dashPlacedFrames,showcasePatched,(unsigned long long)showcaseNull,(unsigned long long)showcaseDisabled,preloadPatched,(unsigned long long)preloadSkips,sideMirrors?1:0,(unsigned long long)sideMirrorRenders,sideWorldValid[0]?1:0,sideWorldValid[1]?1:0,camBaseOffset[0],camBaseOffset[1],camBaseOffset[2],mirrorEntryIndex,carName,carHalf[1],seatKey,seatAdjust[0],seatAdjust[1],(unsigned long long)glowSkips,(unsigned long long)glowLimits,glowLimitMin,(unsigned long long)glowOdd,(unsigned long long)glowHalved);std::fprintf(f,",\"occlusion\":[%d,%llu,%llu,%llu,%u,%d,%llu],\"carMirror\":[%.1f,%.1f,%.1f,%.1f,%.1f,%llu,%llu],\"cockpitSettled\":%llu,\"worldMoves\":[%llu,%llu,%llu],\"decalSteps\":[%d,%llu]",occlRule,(unsigned long long)occlTested,(unsigned long long)occlHidden,(unsigned long long)occlKept,occlSnap,objLimitRule,(unsigned long long)objLimitKept,mirrorSeen[0],mirrorSeen[1],mirrorSeen[2],mirrorSeen[3],mirrorSeen[4],(unsigned long long)mirrorShort,(unsigned long long)mirrorOpened,cockpitSettled,moveFrames,moveMoved,moveStepped,decalStepsPatched?decalStepsRule:-1,decalStepsScaled);std::fprintf(f,",\"sun\":[%llu,%llu],\"sunSeen\":[",(unsigned long long)sunFrames,(unsigned long long)sunMismatch);for(unsigned i=0;i<18;++i)std::fprintf(f,"%s%llu",i?",":"",(unsigned long long)sunSeen[i]);std::fprintf(f,"]");
  std::fprintf(f,",\"mainOutcomes\":[");for(unsigned ph=0;ph<2;++ph){std::fprintf(f,"%s[",ph?",":"");for(unsigned k=0;k<9;++k)std::fprintf(f,"%s%llu",k?",":"",(unsigned long long)mainOutcomes[ph][k]);std::fprintf(f,"]");}std::fprintf(f,"],\"cameraSkew\":[%.6f,%.6f]",cameraSkew[0],cameraSkew[1]);std::fprintf(f,",\"mirrorCorners\":[");for(unsigned i=0;i<12;++i)std::fprintf(f,"%s%.4f",i?",":"",mirrorLast[i]);std::fprintf(f,"]");std::fprintf(f,",\"interp\":[%llu,%llu,%llu,%llu,%llu,%llu],\"views\":[%llu,%llu],\"cameraMatch\":[",(unsigned long long)interpFrames,(unsigned long long)interpSteps,(unsigned long long)interpHolds,(unsigned long long)chaseFrames,(unsigned long long)chaseUsed,(unsigned long long)chaseIgnored,(unsigned long long)viewRestores,(unsigned long long)viewSkips);for(unsigned i=0;i<7;++i)std::fprintf(f,"%s%llu",i?",":"",(unsigned long long)camMatch[i]);std::fprintf(f,"],");
  std::fprintf(f,"\"perf\":{\"fastRead\":%u,\"readCalls\":%llu,\"readBytes\":%llu,\"readFaults\":%ld,\"modes\":[",perfMode(),(unsigned long long)fast_read::calls,(unsigned long long)fast_read::bytes,fast_read::faults());
  for(unsigned i=0;i<2;++i){const auto&p=perf[i];auto avg=[](double s,U64 n){return n?s/double(n):0.0;};
   auto ms=[&](U64 ticks){return tscPerMs>0&&p.flips?double(ticks)/tscPerMs/double(p.flips):0.0;};
   std::fprintf(f,"%s{\"owners\":%llu,\"mainMs\":%.3f,\"readsPerOwner\":%.0f,\"raceFlips\":%llu,\"flipMs\":%.3f,\"frameMs\":%.3f,\"hookMs\":%.3f,\"backendMs\":%.3f,\"tagMs\":[",i?",":"",(unsigned long long)p.owners,avg(p.mainMs,p.owners),avg(double(p.reads),p.owners),(unsigned long long)p.flips,avg(p.flipMs,p.flips),avg(p.frameMs,p.frames),ms(p.hookTicks),ms(p.backendTicks));
   for(unsigned t=0;t<PerfTags;++t)std::fprintf(f,"%s%.3f",t?",":"",ms(p.tagTicks[t]));std::fprintf(f,"],\"tagCalls\":[");
   for(unsigned t=0;t<PerfTags;++t)std::fprintf(f,"%s%.0f",t?",":"",avg(double(p.tagCalls[t]),p.flips));std::fprintf(f,"],\"flipStageMs\":[");
   for(unsigned s=0;s<FlipStages;++s)std::fprintf(f,"%s%.3f",s?",":"",avg(p.stageMs[s],p.flips));std::fprintf(f,"]}");}
  std::fprintf(f,"]}}\n");std::fclose(f);}
static void failure(nfs5_live_source::Failure f){if(unsigned(f)<12)++failures[unsigned(f)];}
static int currentProgram(){for(unsigned i=depth;i>0;--i)if(active[i-1].tag==0)return active[i-1].programIndex;return -1;}
static bool liveReady(){return backendOwner&&backendBound&&lifecycle.acceptingMain()&&gateCameraStable();}
static bool linkStable(const ProgramState&p){if(p.program.entry.identity.origin==nfs5_live_source::Origin::ModelPart43CC27)return nfs5_live_source::scopeStable(linkRead,nullptr,p.program);const auto l=linkState.currentLink(p.program.entry.identity.program,linkReader);return nfi_link::certified(l)&&nfi_link::sameDraw(l,p.link)&&l.sourceProgram==p.program.entry.identity.program;}
static void unknown(U64 draw,U32 why){++unknownBases;if(lifecycle.active())lifecycle.appendUnknown(liveOwner.identity,draw,why,ownerThread);}
// Why the game's 3D renders became Mains or not (a race intro on 2026-11-10 flickered between stereo and the 2D panel; on the
// desk the fly-by camera is a rotation only to 2.5e-4, which rawCameraValid's 0.0002 refuses: outcome 6). Status "mainOutcomes":
// counts [outside head-driven races (intros, replays)][in them] of 0 Main, 1 snapshot not coherent, 2 no frame, 3 view mode
// not 2, 4 mirror flag 16, 5 view or context differs, 6 camera matrix not valid, 7 not located (the backend's answer in the
// CSV), 8 begin rejected; "cameraSkew": the largest |row.row - (1 or 0)| of the camera rotations seen, the same two ways.
// Outside head-driven races each render that is not a Main is a row of <run>/main_misses.csv (first 3000).
static FILE*mainMisses=nullptr;static unsigned mainMissRows=0;
static void noteMain(unsigned outcome,const SceneSnapshot&s,U32 locateCode){const unsigned ph=camOwned?1:0;++mainOutcomes[ph][outcome<9?outcome:8];
 float m[16];std::memcpy(m,s.matrix_bits,64);double g[3][3],skew=0; // the camera rotation's rows: lengths and dot products
 for(int i=0;i<3;++i)for(int j=0;j<3;++j){g[i][j]=0;for(int k=0;k<3;++k)g[i][j]+=double(m[i*4+k])*m[j*4+k];skew=std::fmax(skew,std::fabs(g[i][j]-(i==j?1:0)));}
 if(s.view_mode==2&&std::isfinite(skew))cameraSkew[ph]=std::fmax(cameraSkew[ph],skew);
 if(!outcome||ph||mainMissRows>=3000)return;
 if(!mainMisses){wchar_t p[MAX_PATH];std::swprintf(p,MAX_PATH,L"%lsmain_misses.csv",Root);mainMisses=_wfopen(p,L"w");if(mainMisses)std::fprintf(mainMisses,"flip,outcome,locate,coherent,frame,viewMode,mirrorFlag,cameraMode,len0,len1,len2,dot01,dot02,dot12\n");}
 if(!mainMisses)return;++mainMissRows;
 std::fprintf(mainMisses,"%u,%u,%u,%d,%u,%u,%u,%d,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f\n",flips,outcome,locateCode,s.coherent?1:0,s.frame_before,s.view_mode,s.mirror_flag,int(cameraMode()),std::sqrt(g[0][0]),std::sqrt(g[1][1]),std::sqrt(g[2][2]),g[0][1],g[0][2],g[1][2]);std::fflush(mainMisses);}
static bool bindEpoch(){if(!backendOwner||!lifecycle.active()||!liveOwner.identity.query)return false;const U32 epoch=indexed_lab::word(0x628c4c);auto id=liveOwner.identity;id.epoch=epoch;if(!lifecycle.bindEpoch(id,gateCamera.matrix_bits,ownerThread))return false;liveOwner=lifecycle.current()->owner;if(!backendBound){backendBound=nlBind(&liveOwner,sizeof(liveOwner))==nfs5_live::Ok;}return backendBound;}
static void writeSeal(const nfs5_live_lifecycle::Seal&s){if(configuredMode!=0)return;wchar_t path[MAX_PATH];std::swprintf(path,MAX_PATH,L"%lsowner_%llu.bin",Root,(unsigned long long)s.owner.identity.ownerSerial);HANDLE f=CreateFileW(path,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);if(f!=INVALID_HANDLE_VALUE){DWORD n=0;WriteFile(f,&s,sizeof(s),&n,nullptr);CloseHandle(f);}}
// The camera's change into the cockpit (the start after the fly-by, the camera key): the game decides in its next 64 Hz step
// that the car is drawn from inside, so until then the frames show the car's outer skin around the driver's head, or
// nothing under the windows, at full size in the eyes: a flash of one or two frames at every start. The eyes keep the
// last picture until that step (a handful of frames at most).
static bool cockpitSettling(){static short before=-1;static U32 step=0,flip=0;static bool settling=false;const short mode=cameraMode();const U32 now=indexed_lab::word(0x606AA0);
 if(mode!=before){settling=mode==1&&before>=0;step=now;flip=flips;before=mode;}if(settling&&(now!=step||flips-flip>6))settling=false;if(settling)++cockpitSettled;return settling;}
static void beforeBody(unsigned tag,NativeSavedFrame*f){vrdiag::KeepLastError keep;if(stopped||!armed||(pendingStop&&!lifecycle.active())||GetCurrentThreadId()!=ownerThread||tag>=HookCount)return;if(tag>=VtableCount&&f->ret!=callSites[tag-VtableCount].call+5)return;if(depth==std::size(active)){pendingStop=true;reason="scope depth limit";return;}Active&a=active[depth++];a={};a.tag=tag;a.ret=f->ret;a.node=f->ecx;a.primary=f->args[0];a.secondary=f->args[1];a.priorWarm=warmEnabled;a.priorWarmContext=warmContext;a.priorProducer=producerEnabled;a.priorContext=producerContext;a.priorNode=producerNode;a.priorProgram=producerProgram;a.priorDomain=presentationDomain;a.priorPresentation=presentationSerial;warmEnabled=0;warmContext=0;producerEnabled=0;producerContext=0;producerNode=0;producerProgram=0;
 if(tag==14){lastMainFlip=flips;QueryPerformanceCounter(&mainStart);mainReadStart=fast_read::calls;ownerAppended=0;if(currentPass.valid()){ownerSourceStable=false;dropOwner(DropNestedMain);}else{
 SceneSnapshot scene{};sceneSnapshotRead(vrdiag::readCurrent,nullptr,f->args[0],SCENE_MAIN_READY,&scene);const U32 context=indexed_lab::word(depth_capture::ContextGlobal);
 const bool known=scene.coherent&&scene.frame_before&&scene.view_mode==2&&!(scene.mirror_flag&16)&&scene.view==f->args[0]&&indexed_lab::word(context)==scene.eagl;
 traceCamera(scene);mainScene=scene;mainSceneValid=known;if(known)dumpCameraBlock(scene);if(known&&tlMode)matchCamera(scene);if(known&&camWritten&&!camOwned){float m[16];std::memcpy(m,scene.matrix_bits,64);float e=0;for(int r=0;r<3;++r)for(int c=0;c<3;++c)e=std::fmax(e,std::fabs(m[c*4+r]-chaseWritten[r*3+c]));++(e<1e-3f?chaseUsed:chaseIgnored);}if(nlSetTlCamera){mainPinValid=known&&mainPinhole(scene,mainPin)?1u:0u;if(mainPinValid){float depth[2]{};if(fast_read::copy(depth,scene.eagl+0xdc,8)&&std::isfinite(depth[0])&&std::isfinite(depth[1])&&depth[1]!=0){mainPin[4]=depth[0];mainPin[5]=depth[1];mainPinValid|=2u;}}nlSetTlCamera(mainPin,mainPinValid);}
  // Dynamic reflections: Main view matrix, the env normal correction K (nl_env_view took the head rotation out), the
  // car's position, rotation rows (+0x364) and half extents (+0x3A8): the driver leaves the car's own box out of the cube.
  if(nlSetEnvCapture){float e[41+15*15]{};bool ok=known; /* every race view, replays included (applyReflectionHooks) */std::memcpy(e,scene.matrix_bits,64);for(int i=0;i<9;++i)e[16+i]=envActive?envK[i]:(i%4==0?1.f:0.f);const U32 car=indexed_lab::word(CarSlot);ok=ok&&car>=0x10000&&fast_read::copy(e+25,car+0x330,12);const bool box=ok&&fast_read::copy(e+28,car+0x364,36)&&fast_read::copy(e+37,car+0x3a8,12);
   // The opponents (the race list but the player; valid & 8): position, rotation rows, half extents each, in list order so a
   // car keeps its index; one that does not read stays as NaN (the driver gives it an empty box).
   unsigned others=0;float nearest=-1;if(box){const U32 race=std::min<U32>(indexed_lab::word(RaceCount),24);for(U32 i=0;i<race&&others<15;++i){const U32 c=indexed_lab::word(RaceList+4*i);if(c<0x10000||c==car)continue;float*q=e+41+15*others++;
    if(!(fast_read::copy(q,c+0x330,12)&&fast_read::copy(q+3,c+0x364,36)&&fast_read::copy(q+12,c+0x3a8,12))){for(int k=0;k<15;++k)q[k]=std::nanf("");continue;}
    const float d=std::sqrt((q[0]-e[25])*(q[0]-e[25])+(q[1]-e[26])*(q[1]-e[26])+(q[2]-e[27])*(q[2]-e[27]));if(std::isfinite(d)&&(nearest<0||d<nearest))nearest=d;}e[40]=float(others);}
   nearestOpponent=nearest; /* car centre to car centre (game units): the pad trace's opp column */
   nlSetEnvCapture(e,(ok?(box?3u:1u):0u)|(flatMode?4u:0u)|(others?8u:0u));}
 if(known&&!flatMode&&!cockpitSettling()){nfs5_live::Identity id{captureId,++nextMain,scene.frame_before,ownerThread,1,context,scene.eagl,scene.view,scene.matrix,0,0};
 U32 locateCode=0;const bool seed=nfs5_live_lifecycle::cameraSeed(id,scene.matrix_bits,liveOwner);const bool located=seed&&(configuredMode==0?nfs5_live_lifecycle::diagnosticOwner(id,scene.matrix_bits,liveOwner):(locateCode=nlLocate(&liveOwner,sizeof(liveOwner)))==nfs5_live::Ok);
 if(located){currentPass={captureId,id.ownerSerial,ownerThread,id.gameFrame};a.passStarted=linkState.beginPass(currentPass);if(a.passStarted){gateOwner={id.ownerSerial,1,id.gameFrame,ownerThread,id.view,id.eagl,id.matrixA};gateCamera=scene;cameraKey={};cameraKey.frame=id.gameFrame;cameraKey.sceneOwner=scene.owner;cameraKey.view=id.view;cameraKey.context=context;cameraKey.eagl=id.eagl;cameraKey.matrixA=id.matrixA;cameraKey.mode=scene.view_mode;cameraKey.mirror=scene.mirror_flag;std::memcpy(cameraKey.a,scene.matrix_bits,64);std::memcpy(cameraKey.projection,scene.projection_bits,64);std::memcpy(cameraKey.viewport,scene.viewport_bits,16);
 gateRecorder.configure(linkRead,nullptr,gateEvents,8192);ownerSourceStable=true;
 const bool life=lifecycle.beginMain(liveOwner)&&lifecycle.originalEntered(liveOwner.identity,ownerThread),gate=life&&gateRecorder.beginOwner(gateOwner),joined=gate&&unionRecorder.begin(liveOwner,gateOwner);backendOwner=joined&&nlBegin(&liveOwner,sizeof(liveOwner))==nfs5_live::Ok;backendBound=false;if(!backendOwner){ownerSourceStable=false;dropOwner(!life?DropBeginLifecycle:!gate?DropBeginGate:!joined?DropBeginUnion:DropBeginBackend);}
 }}else reason=configuredMode==1?"waiting for valid XR views":"waiting for valid renderer owner";noteMain(!seed?6:!located?7:a.passStarted&&backendOwner?0:8,scene,locateCode);}
 else if(!flatMode)noteMain(!scene.coherent?1:!scene.frame_before?2:scene.view_mode!=2?3:(scene.mirror_flag&16)?4:5,scene,0);
 }}
 else if(tag==15){if(lifecycle.active())lifecycle.enterExcluded(2,ownerThread);if(nlSetTlCamera)nlSetTlCamera(mainPin,0);
  if(tlMode&&nlSetMirrorRect){SceneSnapshot m{};float v[4]{},rect[4]{};const bool ok=sceneSnapshotRead(vrdiag::readCurrent,nullptr,f->args[0],SCENE_MIRROR_READY,&m)&&m.coherent;
   if(ok&&interpTestMode==7){static FILE*mf=nullptr;static unsigned rows=0;if(!mf){wchar_t path[MAX_PATH];std::swprintf(path,MAX_PATH,L"%lsmirror_camera.csv",Root);mf=_wfopen(path,L"w");}
    if(mf&&rows<200&&flips%30==0){++rows;std::fprintf(mf,"%u",flips);for(const auto*s:{&mainScene,&m}){float f[36];std::memcpy(f,s->matrix_bits,64);std::memcpy(f+16,s->projection_bits,64);std::memcpy(f+32,s->viewport_bits,16);for(float x:f)std::fprintf(mf,",%.7g",x);}
     float cp[6];std::memcpy(cp,m.camera_position_bits,24);for(float x:cp)std::fprintf(mf,",%.7g",x);std::fputc(10,mf);std::fflush(mf);}} // diagnostic (InterpTest=7): main and mirror camera
   envMirrorPass=true;
   if(sidePass){++sideTags;sideSnaps+=ok;}
   if(ok&&nlSetMirrorCamera){float cam[18];const bool camOk=mainSceneValid&&mirrorCamera(mainScene,m,cam);if(sidePass)sideCams+=camOk;nlSetMirrorCamera(cam,camOk?(sidePass>=20?3u|0x400u|(unsigned(sidePass-20)<<12):sidePass>=10?1u|(sidePass==10?0x100u:0x200u):sidePass?3u|(sidePass<0?16u:sidePass==1?32u:sidePass==2?64u:128u):1u):0u);}
   if(!sidePass){if(ok){std::memcpy(v,m.viewport_bits,16);rect[0]=v[2];rect[1]=v[3];rect[2]=v[0];rect[3]=v[1];}nlSetMirrorRect(rect,ok&&v[0]>0&&v[1]>0?1u:0u);}}} // mirror view: never reproject with the main pinhole
 else if(tlMode&&tag>=4&&tag<14){}
 else if(tag==4){a.linkToken=linkState.beginSubmit(f->ecx,f->args,f->ret,linkReader);}
 else if(tag==5){a.linkToken=linkState.beginDraw(f->ecx,f->args,f->ret,linkReader);}
 else if(tag>=6&&tag<14){a.linkToken=linkState.beginAllocation(callSites[tag-6].call,f->args[0],linkReader);}
 else if(tlMode&&tag>16&&tag<21){} // TL mode: game FOV already covers both eyes, no per-eye union of sphere/tree gates
 else if(tag>=16&&tag<21&&nfs5_gate::valid(gateOwner)){a.gateToken=gateRecorder.begin(static_cast<nfs5_gate::Kind>(tag-15),gateSaved(*f),gateOwner,gateCameraStable());if(tag!=16&&liveOwner.identity.query)bindEpoch();if(gateRecorder.dropped()&&!ownerDropped)dropOwner(DropGateBudget);}
 if(tag==0){nfs5_presentation::Request request;request.scopeSerial=++nextPresentation;request.phase=lifecycle.excluded()?2:lifecycle.active()?1:3;request.thread=ownerThread;request.naturalReturn=f->ret;request.programECX=f->ecx;request.argsTable=f->args[0];request.argsTopology=f->args[1];request.argsCount=f->args[2];request.outerReturn=f->args[4];request.outerTopology=f->args[5];request.outerCount=f->args[6];const bool hud=nfs5_presentation::observe(linkRead,nullptr,request,a.ui);presentationDomain=hud?1:0;presentationSerial=hud?request.scopeSerial:0;if(hud){++hudPrograms;if(lifecycle.acceptingMain())a.uiExcluded=lifecycle.enterExcluded(3,ownerThread);}if(nlPresentation)nlPresentation(presentationDomain,presentationSerial);
 if(tlMode){}else if(lifecycle.acceptingMain()&&programDepth<std::size(programs)){a.programIndex=int(programDepth++);auto&p=programs[a.programIndex];p.entry={};p.program={};p.link={};p.work.valid=0;p.work.pendingValid=0;p.work.failure=nfs5_live_source::Failure::Identity;auto l=linkState.currentLink(f->ecx,linkReader);nfs5_live_source::Entry e;e.identity={captureId,++nextProgram,0,0,++nextProof,currentPass.mainSerial,l.queueSerial,gateOwner.frame,ownerThread,gateOwner.phase,l.object,l.item,f->ecx,f->args[0]};e.topology=f->args[1];e.inputCount=f->args[2];e.naturalReturn=f->ret;e.ownerCertified=liveReady()&&nfi_link::certified(l);
 if(f->ret==0x43cc27&&liveReady()){nfs5_part::Request request;request.returnAddress=f->ret;request.frameEBP=f->ebp;request.runtimeESI=f->esi;request.countEDI=f->edi;request.programECX=f->ecx;request.topologyEAX=f->eax;request.tableEDX=f->edx;request.vtableEBX=f->ebx;request.argsTable=f->args[0];request.argsTopology=f->args[1];request.argsCount=f->args[2];request.ownerEagl=liveOwner.identity.eagl;request.ownerMatrixA=liveOwner.identity.matrixA;std::memcpy(request.ownerABits,liveOwner.rawA,64);if(nfs5_live_source::authorizePart(linkRead,nullptr,e,request)){e.ownerCertified=1;++partAccepted;}else ++partRejected;}
 p.entry=e;p.link=l;if(configuredMode!=0&&!nfs5_live_source::maySupportProgram(linkRead,nullptr,e.identity.program,commandAliases,3)){p.program.failure=nfs5_live_source::Failure::Unsupported;++unknownPrograms;failure(p.program.failure);}else if(nfs5_live_source::beginProgram(linkRead,nullptr,e,p.program,commandAliases,3))++knownPrograms;else{++unknownPrograms;failure(p.program.failure);
   if(configuredMode==0&&p.program.failure==nfs5_live_source::Failure::Unsupported&&e.naturalReturn==0x450cfe){char key[512];graph_reason::describe(p.program.actual.graph,key,sizeof(key));graphTally.add(key);}}}else if(lifecycle.acceptingMain()){pendingStop=true;reason="program nesting budget";}}
 else if(tlMode&&tag>=1&&tag<4){}
 else if(tag==1){a.programIndex=currentProgram();if(a.programIndex>=0){auto&p=programs[a.programIndex];nfs5_live_source::ProducerCall c;c.identity=p.program.entry.identity;c.identity.producerSerial=++nextProducer;c.node=f->ecx;c.primary=f->args[0];c.secondary=f->args[1];c.ownerCertified=p.program.valid&&liveReady()&&linkStable(p);if(nfs5_live_source::captureProducer(linkRead,nullptr,p.program,c,p.work)){++knownProducers;producerContext=p.work.source.context;producerNode=c.node;producerProgram=c.identity.program;producerEnabled=1;}else{++unknownProducers;failure(p.work.failure);}}}
 else if(tag==2||tag==3){a.draw=++nextDraw;a.programIndex=currentProgram();if(tag==2&&a.programIndex>=0){auto&p=programs[a.programIndex];a.base.identity=p.work.call.identity;a.base.identity.drawEvidence=a.draw;a.base.node=f->ecx;a.base.ownerCertified=p.program.valid&&p.work.valid&&liveReady()&&linkStable(p);nfs5_live_source::Packet packet;if(nfs5_live_source::prepareBase(linkRead,nullptr,p.program,p.work,a.base,packet)){a.prepared=true;warmContext=p.work.source.context;warmEnabled=1;}else failure(p.work.failure);}}
 f->ret=static_cast<U32>(reinterpret_cast<std::uintptr_t>(thunks+tag*256+128));}
static void afterBody(unsigned tag,NativeSavedFrame*f){vrdiag::KeepLastError keep;if(!depth||active[depth-1].tag!=tag){if(authorizedPid==GetCurrentProcessId())TerminateProcess(GetCurrentProcess(),0xe0000043);return;}Active a=active[--depth];f->ret=a.ret;warmEnabled=0;warmContext=0;producerEnabled=0;producerContext=0;producerNode=0;producerProgram=0;
 if(a.gateToken!=nfs5_gate::NoEvent){if(!gateRecorder.end(a.gateToken,gateSaved(*f),gateOwner,gateCameraStable())&&!ownerDropped)dropOwner(DropGateClosure);const auto&e=gateEvents[a.gateToken];if(ownerDropped){} /* nothing more for a dropped Main: its union widens no more culling */else if(tag==16){auto id=liveOwner.identity;id.query=e.query;id.epoch=0;if(!lifecycle.attachQuery(id,e.queryBits,ownerThread))dropOwner(DropQueryCamera);else{liveOwner=lifecycle.current()->owner;if(!unionRecorder.attach(liveOwner.identity,e.queryBits))dropOwner(DropUnionQuery);else if(tlMode)bindEpoch();}}else if(tag>=18){if(!unionRecorder.apply(e,f))dropOwner(DropUnionWrite);}}
 if(!tlMode&&(tag==2||tag==3)){bool accepted=false;if(a.prepared&&a.programIndex>=0){auto&p=programs[a.programIndex];nfs5_live_source::Packet packet;a.base.ownerCertified=liveReady()&&linkStable(p);if(nfs5_live_source::closeBase(linkRead,nullptr,p.program,p.work,a.base,packet)){nfs5_live::Command c;if(nfs5_live_source::makeCommand(packet,liveOwner.identity,c)){const U32 result=nlAppend(&c,sizeof(c));if(result<12)++appendStatus[result];if(result==nfs5_live::Ok){++ownerAppended;accepted=lifecycle.appendKnown(c,true,ownerThread);if(accepted){++knownBases;if(p.program.entry.identity.origin==nfs5_live_source::Origin::ModelPart43CC27)++knownPartDraws;}}}}else failure(p.work.failure);}if(!accepted){unknown(a.draw,nfs5_live_lifecycle::UnknownSource);if(lifecycle.active()&&!lifecycle.excluded()){
 if(configuredMode!=0){}else if(unknownCount<std::size(unknownDraws)){auto&r=unknownDraws[unknownCount++];r.owner=liveOwner.identity;r.draw=a.draw;r.tag=a.tag;r.node=a.node;r.returnAddress=a.ret;r.prepared=a.prepared;r.cameraStable=gateCameraStable();r.backendBound=backendBound;
  if(a.programIndex>=0){const auto&p=programs[a.programIndex];const auto&e=p.entry;r.naturalProgramReturn=e.naturalReturn;r.program=e.identity.program;r.argumentTable=e.identity.argumentTable;r.topology=e.topology;r.inputCount=e.inputCount;r.certified=e.ownerCertified;r.programValid=p.program.valid;r.programFailure=unsigned(p.program.failure);r.sourceValid=p.work.valid;r.sourceFailure=unsigned(p.work.failure);r.linkFlags=p.link.flags;}
 }else{++unknownOverflow;pendingStop=true;reason="unknown inventory budget";}}}}
 if(tag==0&&a.ui.domain==1){nfs5_presentation::Witness after{};if(!nfs5_presentation::refresh(linkRead,nullptr,a.ui,after)){++hudFailures;if(nlPresentation)nlPresentation(2,a.ui.request.scopeSerial);}}
 if(tag==0&&a.programIndex>=0){auto&p=programs[a.programIndex];if(p.program.valid&&!nfs5_live_source::endProgram(linkRead,nullptr,p.program))ownerSourceStable=false;if(configuredMode==0&&p.entry.naturalReturn==0x43cc27&&programProofCount<std::size(programProofs)){bool seen=false;for(unsigned i=0;i<programProofCount;++i){const auto&e=programProofs[i].entry;seen|=e.identity.program==p.entry.identity.program&&e.identity.argumentTable==p.entry.identity.argumentTable&&e.topology==p.entry.topology&&e.inputCount==p.entry.inputCount&&programProofs[i].program.failure==p.program.failure;}if(!seen){auto&r=programProofs[programProofCount++];r.session=captureId;r.owner=liveOwner.identity.ownerSerial;r.entry=p.entry;r.program=p.program;if(p.work.valid)r.work=p.work;}}if(programDepth!=unsigned(a.programIndex)+1){pendingStop=true;reason="program stack mismatch";}else --programDepth;}
 if(tlMode&&tag>=4&&tag<14){}
 else if(tag==4)linkState.endSubmit(a.linkToken,a.ret);
 else if(tag==5)linkState.endDraw(a.linkToken,a.ret,linkReader);
 else if(tag>=6&&tag<14)linkState.endAllocation(a.linkToken,f->eax,linkReader);
 else if(tag==15){if(lifecycle.active())lifecycle.leaveExcluded(ownerThread);if(nlSetTlCamera)nlSetTlCamera(mainPin,mainPinValid);if(nlSetMirrorCamera)nlSetMirrorCamera(nullptr,0);envMirrorPass=false;}
 else if(tag==14&&a.passStarted){SceneSnapshot s{};sceneSnapshotRead(vrdiag::readCurrent,nullptr,0,SCENE_POST_QUEUE_DRAIN,&s);const bool stable=sameMainCamera(gateCamera,s);const bool linkOk=linkState.endPass();const bool unionOk=unionRecorder.end(liveOwner.identity);gateTotal+=gateRecorder.count();unionPromoted+=unionRecorder.promoted();const bool gateOk=gateRecorder.endOwner(gateOwner)&&gateRecorder.complete();lifecycle.originalReturned(liveOwner.identity,s.matrix_bits,ownerThread);const unsigned failBits=(stable?0:1)|(linkOk?0:2)|(gateOk?0:4)|(unionOk?0:8)|(backendOwner?0:16)|(backendBound?0:32)|(ownerSourceStable?0:64);for(unsigned b=0;b<7;++b)if(failBits&(1u<<b))++closureFail[b];const bool closureOk=!ownerDropped&&(tlMode?(failBits&(1|16|32|64))==0:failBits==0);auto seal=lifecycle.endMain(liveOwner.identity,s.matrix_bits,closureOk,ownerThread);if(closureOk&&seal.quality==nfs5_live_lifecycle::Quality::Invalid)++closureFail[7];writeSeal(seal);if(seal.quality!=nfs5_live_lifecycle::Quality::Invalid){dropStreak=0;const U32 ended=nlEnd(&seal.owner,sizeof(seal.owner)); /* with the render thread an End refused comes back with a later call: that owner is aborted there */if(ended==nfs5_live::Unknown&&!ownerAppended){++emptyOwners;}else if(ended!=nfs5_live::Ok)dropOwner(DropBackendEnd);}else{if(!ownerDropped)dropOwner(DropClosure);if(++dropStreak>dropStreakMax)dropStreakMax=dropStreak;}backendOwner=backendBound=ownerDropped=false;currentPass={};gateOwner={};gateCamera={};++owners;if(snapshotOwner&&owners==snapshotOwner&&nlSnapshot)nlSnapshot();QueryPerformanceCounter(&mainEnd);lastMainMs=double(mainEnd.QuadPart-mainStart.QuadPart)*1000/double(clockFrequency.QuadPart);auto&pm=perf[perfMode()];++pm.owners;pm.mainMs+=lastMainMs;pm.reads+=fast_read::calls-mainReadStart;}
 if(tag==0){if(a.uiExcluded)lifecycle.leaveExcluded(ownerThread);presentationDomain=a.priorDomain;presentationSerial=a.priorPresentation;if(nlPresentation)nlPresentation(presentationDomain,presentationSerial);}
 warmEnabled=a.priorWarm;warmContext=a.priorWarmContext;producerEnabled=a.priorProducer;producerContext=a.priorContext;producerNode=a.priorNode;producerProgram=a.priorProgram;}
static void pendTicks(unsigned tag,U64 d){if(!armed)return;pendHook+=d;if(tag<PerfTags){pendTag[tag]+=d;++pendCalls[tag];}}
// Mode0 auto-arm waits for this many natural Mains so the bounded diagnostic lands inside a race.
constexpr unsigned DiagnosticArmMains=200;static unsigned mainsSeenUnarmed=0;
static void __cdecl before(unsigned tag,NativeSavedFrame*f){if(tag==14&&!armed&&!stopped&&GetCurrentThreadId()==ownerThread&&f->ret==callSites[tag-VtableCount].call+5)++mainsSeenUnarmed;const U64 t=tsc();beforeBody(tag,f);pendTicks(tag,tsc()-t);}
static void __cdecl after(unsigned tag,NativeSavedFrame*f){const U64 t=tsc();afterBody(tag,f);pendTicks(tag,tsc()-t);}
// Backend entry points called from inside the hooks, timed separately.
static OwnerFn rawBegin=nullptr,rawBind=nullptr,rawEnd=nullptr;static AppendFn rawAppend=nullptr;static nfs5_live::LocateOwnerFn rawLocate=nullptr;
static U32 __stdcall timedBegin(const nfs5_live::Owner*o,U32 n){const U64 t=tsc();const U32 r=rawBegin(o,n);pendBackend+=tsc()-t;return r;}
static U32 __stdcall timedBind(const nfs5_live::Owner*o,U32 n){const U64 t=tsc();const U32 r=rawBind(o,n);pendBackend+=tsc()-t;return r;}
static U32 __stdcall timedEnd(const nfs5_live::Owner*o,U32 n){const U64 t=tsc();const U32 r=rawEnd(o,n);pendBackend+=tsc()-t;return r;}
static U32 __stdcall timedAppend(const nfs5_live::Command*c,U32 n){const U64 t=tsc();const U32 r=rawAppend(c,n);pendBackend+=tsc()-t;return r;}
static U32 __stdcall timedLocate(nfs5_live::Owner*o,U32 n){const U64 t=tsc();const U32 r=rawLocate(o,n);pendBackend+=tsc()-t;return r;}
static void wrapBackend(){rawBegin=nlBegin;nlBegin=timedBegin;rawBind=nlBind;nlBind=timedBind;rawEnd=nlEnd;nlEnd=timedEnd;rawAppend=nlAppend;nlAppend=timedAppend;rawLocate=nlLocate;nlLocate=timedLocate;}
static FILE*hitchFile=nullptr;static unsigned hitchRows=0;
// Called at each owner-thread flip: commit the frame's pending hook ticks only if it was a race frame.
static void closePerfFrame(const LARGE_INTEGER&now){raceFlip=armed&&owners!=ownersAtFlip;ownersAtFlip=owners;auto&p=perf[perfMode()];
 if(raceFlip){p.hookTicks+=pendHook;p.backendTicks+=pendBackend;for(unsigned i=0;i<PerfTags;++i){p.tagTicks[i]+=pendTag[i];p.tagCalls[i]+=pendCalls[i];}
  if(lastFlipEntry.QuadPart&&clockFrequency.QuadPart){++p.frames;const double ms=double(now.QuadPart-lastFlipEntry.QuadPart)*1000/double(clockFrequency.QuadPart);p.frameMs+=ms;
   // Hitch log (hitches.csv): a race frame over 25 ms and 2.5x the running average, with the game's Main render time
   // and this hook's reflection side-pass time in it (the driver logs its own share in dx7z.log as "hitch:").
   static double average=0,sideBefore=0;if(p.frames>200&&ms>25&&ms>2.5*average&&hitchRows<500){if(!hitchFile){wchar_t path[MAX_PATH];std::swprintf(path,MAX_PATH,L"%lshitches.csv",Root);hitchFile=_wfopen(path,L"w");
     if(hitchFile)std::fprintf(hitchFile,"tick,flip,frameMs,averageMs,mainMs,sidePassMs,camMode\n");}
    if(hitchFile){std::fprintf(hitchFile,"%llu,%u,%.1f,%.1f,%.2f,%.2f,%d\n",GetTickCount64(),flips,ms,average,lastMainMs,sideMs-sideBefore,int(cameraMode()));std::fflush(hitchFile);++hitchRows;}}
   sideBefore=sideMs;average=average>0?average+(std::fmin(ms,100.)-average)*.02:ms;}}
 pendHook=pendBackend=0;std::memset(pendTag,0,sizeof(pendTag));std::memset(pendCalls,0,sizeof(pendCalls));lastFlipEntry=now;}
#include "install.inc"
static void writeProgramProofs(){if(configuredMode!=0)return;{wchar_t path[MAX_PATH];std::swprintf(path,MAX_PATH,L"%lsworld_graph_reasons.txt",Root);graphTally.write(path);}for(unsigned i=0;i<programProofCount;++i){wchar_t path[MAX_PATH];std::swprintf(path,MAX_PATH,L"%lsprogram_%u.bin",Root,i);HANDLE f=CreateFileW(path,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);if(f!=INVALID_HANDLE_VALUE){DWORD n=0;WriteFile(f,programProofs+i,sizeof(SourceProgramProof),&n,nullptr);CloseHandle(f);}}}
static void writeUnknown(){if(configuredMode!=0)return;wchar_t path[MAX_PATH];std::swprintf(path,MAX_PATH,L"%lsunknown_%lu.bin",Root,GetCurrentProcessId());HANDLE f=CreateFileW(path,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);if(f!=INVALID_HANDLE_VALUE){UnknownHeader h;h.records=unknownCount;h.overflow=unknownOverflow;h.pid=GetCurrentProcessId();h.session=captureId;DWORD n=0;const DWORD bytes=unknownCount*sizeof(UnknownDraw);WriteFile(f,&h,sizeof(h),&n,nullptr);WriteFile(f,unknownDraws,bytes,&n,nullptr);CloseHandle(f);}}
static void releaseKeys();static void releaseInputHook();
static void stop(){releaseKeys();releaseSunHook();if(cameraTrace){std::fclose(cameraTrace);cameraTrace=nullptr;}restoreFov();applyDecalSteps(false);releaseNear();applyGlow(false);applyOcclusion(false);releaseLod();releaseMirrorDist();releaseViewDist();releaseSceneLod();releaseUncap();releaseRenderHook();releaseInputHook();releaseCamera();if(!stopped)stopXRPending=true;stopped=true;armed=false;warmEnabled=0;producerEnabled=0;for(unsigned i=0;i<VtableCount;++i)if(hooks[i].owned)hooks[i].owned=!indexed_lab::swapSlot(hooks[i].slot,thunks+i*256,reinterpret_cast<void*>(hooks[i].method));if(codeOwned)codeTransaction(true);installed=codeOwned;for(auto&h:hooks)installed|=h.owned;if(installed){reason="uninstall incomplete";status();return;}if(!stopXRPending&&!flipRestored)flipRestored=indexed_lab::swapSlot(indexed_lab::FlipSlot,reinterpret_cast<void*>(hookFlip),reinterpret_cast<void*>(originalFlip));unsigned calls=0,slots=0;for(const auto&p:codePatches){unsigned char b[5];calls+=indexed_lab::read(nullptr,U32(p.address),b,5)&&!std::memcmp(b,p.from,5);}for(const auto&h:hooks)slots+=indexed_lab::word(h.slot)==h.method;if(!proofsWritten){writeUnknown();writeProgramProofs();proofsWritten=true;}detachConfirmed=calls==CodeCount&&slots==VtableCount&&flipRestored&&indexed_lab::word(indexed_lab::FlipSlot)==reinterpret_cast<std::uintptr_t>(originalFlip);wchar_t path[MAX_PATH];std::swprintf(path,MAX_PATH,L"%lsdetach_%lu.json",Root,GetCurrentProcessId());FILE*f=_wfopen(path,L"w");if(f){std::fprintf(f,"{\"pid\":%lu,\"confirmed\":%u,\"code_sites\":%u,\"vtable_slots\":%u,\"flip_restored\":%u,\"threads_resumed\":%u,\"depth\":%u,\"patch_status\":%u}\n",GetCurrentProcessId(),detachConfirmed,calls,slots,flipRestored,codeResult.threadsResumed,depth,unsigned(codeResult.status));std::fclose(f);}status();}
// VR controllers as joystick 0 (vr_input). The game looks for joysticks from its menus on, so the
// virtual device exists from DllMain whenever the preview is enabled with Controllers=1 (Mode 1),
// or SimController=1 (Mode 2 tests: 1 full throttle + slow sine steering, 2 idle, 3 reverse + left, 4 70% throttle + right).
static void installInput(){if(!indexed_lab::exists(Enable))return;controllersOn=GetPrivateProfileIntW(L"VR",L"Controllers",1,Ini)!=0;simControllerMode=GetPrivateProfileIntW(L"VR",L"SimController",0,Ini);testControlOn=GetPrivateProfileIntW(L"Test",L"Control",0,Ini)!=0;glowTrace=GetPrivateProfileIntW(L"Test",L"GlowTrace",0,Ini)!=0;glowLimitOn=GetPrivateProfileIntW(L"Test",L"GlowLimit",1,Ini)!=0;occlTrace=GetPrivateProfileIntW(L"Test",L"OcclusionTrace",0,Ini)!=0;occlRule=occlRuleIni=int(GetPrivateProfileIntW(L"Test",L"Occlusion",0,Ini));objLimitRule=GetPrivateProfileIntW(L"VR",L"FarLandmarks",1,Ini)!=0?1:0;testHead=GetPrivateProfileIntW(L"Test",L"Head",0,Ini)!=0;simCommand=int(GetPrivateProfileIntW(L"VR",L"SimCommand",0,Ini));simDriveSeconds=profileFloat(L"SimDriveSeconds",2.5f,0,120);simHoldSeconds=profileFloat(L"SimHoldSeconds",7.f,0,120);simCommandSeconds=profileFloat(L"SimCommandSeconds",3.f,.5f,120);simLightsAfterStop=int(GetPrivateProfileIntW(L"VR",L"SimLightsAfterStop",0,Ini));simMaxSpeed=profileFloat(L"SimMaxSpeed",4.f,.5f,100);simDriveMeters=profileFloat(L"SimDriveMeters",30.f,0,5000);simStepMeters=profileFloat(L"SimStepMeters",5.f,.1f,500);simController=simControllerMode!=0;loadPadKeys();
 // The virtual joystick only when asked for: its mere presence makes NFS5 ignore keyboard driving
 // (measured: keyboard throttle moved the car 22 instead of 244 units with an idle joystick 0).
 const bool vr=GetPrivateProfileIntW(L"Preview",L"Mode",0,Ini)==1;if(!driveJoystick||!((controllersOn&&vr)||simController))return;joySlots=vr_input::install();vr_input::State s;s.active=joySlots==3;vr_input::set(s);}
// Controller -> game. Driving: the keyboard controls every NFS5 profile has (works without any
// game setup), analog values as proportional key pulses; with [VR] ControllerDrive=joystick the
// virtual joystick carries steering/throttle/brake instead (select "VR Controllers" in the game's
// controls). Menus / pause (no sim step for 0.3 s): sticks are arrow keys with repeat, A Enter, B Esc.
// Keys are set-1 scan codes ([VR] Key*), 0x100 = extended.
static bool keyDown[0x200]{};
static void sendKey(unsigned code,bool down){if(!code||code>=0x200||keyDown[code]==down)return;keyDown[code]=down;INPUT in{};in.type=INPUT_KEYBOARD;in.ki.wScan=WORD(code&0xff);
 in.ki.dwFlags=KEYEVENTF_SCANCODE|(code&0x100?KEYEVENTF_EXTENDEDKEY:0)|(down?0:KEYEVENTF_KEYUP);SendInput(1,&in,sizeof in);if(down)++padPresses;}
static bool mouseDown=false;
static void sendMouse(bool down){if(mouseDown==down)return;mouseDown=down;INPUT in{};in.type=INPUT_MOUSE;in.mi.dwFlags=down?MOUSEEVENTF_LEFTDOWN:MOUSEEVENTF_LEFTUP;SendInput(1,&in,sizeof in);if(down)++pointerClicks;}
static void releaseKeys(){for(unsigned c=0;c<0x200;++c)if(keyDown[c])sendKey(c,false);sendMouse(false);}
// Menu pointer: where the right-hand ray meets the 2D screen (game-screen 0..1) becomes the mouse
// position in the game window, the right trigger its left button. The cursor is moved only when the
// ray moves, so a real mouse keeps working. The driver shows the game's 4:3 picture fitted and centred
// in the window and maps the mouse through that rectangle (clicks in the bars are swallowed), so the
// cursor goes to the same rectangle: game size [0x619784] x [0x619788], 640x480 if unknown.
// Started from a Steam shortcut the game's window does not come to the front (the launcher, started without a window,
// has no foreground rights to pass on), so the pointer did nothing until the window was clicked: pointing at the menu
// while another window is in front brings the game's own forward (its input thread attached to the foreground one,
// an Alt release first: the foreground lock lets that through), at most once a second.
static BOOL CALLBACK largestWindow(HWND h,LPARAM p){DWORD pid=0;GetWindowThreadProcessId(h,&pid);RECT r{};if(pid==GetCurrentProcessId()&&IsWindowVisible(h)&&GetWindowRect(h,&r)){auto*best=reinterpret_cast<std::pair<HWND,LONG>*>(p);const LONG a=(r.right-r.left)*(r.bottom-r.top);if(a>best->second)*best={h,a};}return TRUE;}
static void bringGameForward(){static ULONGLONG last=0;const ULONGLONG now=GetTickCount64();if(now-last<1000)return;last=now;std::pair<HWND,LONG>best{nullptr,0};EnumWindows(largestWindow,reinterpret_cast<LPARAM>(&best));if(!best.first)return;
 HWND fg=GetForegroundWindow();const DWORD me=GetCurrentThreadId(),other=fg?GetWindowThreadProcessId(fg,nullptr):0;const bool attached=other&&other!=me&&AttachThreadInput(me,other,TRUE);
 INPUT alt{};alt.type=INPUT_KEYBOARD;alt.ki.wVk=VK_MENU;alt.ki.dwFlags=KEYEVENTF_KEYUP;SendInput(1,&alt,sizeof alt);
 SetForegroundWindow(best.first);BringWindowToTop(best.first);if(attached)AttachThreadInput(me,other,FALSE);++windowRaises;}
// Test only (NFS5_TEST_SUBCLASS=1): subclass the game window once more after the driver did, as the Steam overlay does, so a
// desktop run exits through a window procedure chained above the driver's (that exit hung: the game's quit message was lost).
static LRESULT CALLBACK testAbove(HWND h,UINT m,WPARAM w,LPARAM l){return CallWindowProcA(testBelow,h,m,w,l);}
static void testSubclassAbove(){static int on=-1;if(on<0){char v[4]{};on=GetEnvironmentVariableA("NFS5_TEST_SUBCLASS",v,4)&&v[0]=='1';}if(on!=1||testBelow)return;
 std::pair<HWND,LONG>best{nullptr,0};EnumWindows(largestWindow,reinterpret_cast<LPARAM>(&best));if(!best.first)return;
 HMODULE m=nullptr;const LONG_PTR cur=GetWindowLongPtrA(best.first,GWLP_WNDPROC);
 if(!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCSTR>(cur),&m)||m!=GetModuleHandleA("dx7z.dll"))return;   // the driver's first
 testBelow=reinterpret_cast<WNDPROC>(SetWindowLongPtrA(best.first,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(&testAbove)));}
static void updatePointer(const float*v){static float lastX=-1,lastY=-1;if(!(v[10]>0)){sendMouse(false);lastX=lastY=-1;return;}
 HWND wnd=GetForegroundWindow();DWORD pid=0;GetWindowThreadProcessId(wnd,&pid);if(pid!=GetCurrentProcessId()){sendMouse(false);bringGameForward();return;}
 if(std::fabs(v[11]-lastX)>.0008f||std::fabs(v[12]-lastY)>.0008f){RECT rc{};if(GetClientRect(wnd,&rc)&&rc.right>0&&rc.bottom>0){U32 gw=indexed_lab::word(0x619784),gh=indexed_lab::word(0x619788);if(gw<160||gh<120||gw>8192||gh>8192){gw=640;gh=480;}
   const float s=std::fmin(float(rc.right)/float(gw),float(rc.bottom)/float(gh)),w=std::round(float(gw)*s),h=std::round(float(gh)*s),x0=std::floor((float(rc.right)-w)*.5f),y0=std::floor((float(rc.bottom)-h)*.5f);
   POINT pt{LONG(x0+std::fmin(v[11]*w,w-1)),LONG(y0+std::fmin(v[12]*h,h-1))};ClientToScreen(wnd,&pt);SetCursorPos(pt.x,pt.y);++pointerMoves;}lastX=v[11];lastY=v[12];}
 const float trigger=v[6];if(trigger>.6f)sendMouse(true);else if(trigger<.3f)sendMouse(false);}
// Proportional key: held for `amount` of every 60 ms (full above 0.9, off below the dead zone).
static bool pulse(float amount,float dead){if(amount<dead)return false;if(amount>.9f)return true;const unsigned long long ms=GetTickCount64()%60;return float(ms)<amount*60.f;}
static void loadPadKeys(){auto k=[](const wchar_t*name,unsigned def){return unsigned(GetPrivateProfileIntW(L"VR",name,int(def),Ini));};
 padKeys.shiftUp=k(L"KeyShiftUp",padKeys.shiftUp);padKeys.shiftDown=k(L"KeyShiftDown",padKeys.shiftDown);padKeys.handbrake=k(L"KeyHandbrake",padKeys.handbrake);padKeys.camera=k(L"KeyCamera",padKeys.camera);
 wchar_t mode[32]{};GetPrivateProfileStringW(L"VR",L"ControllerDrive",L"analog",mode,32,Ini);driveJoystick=!_wcsicmp(mode,L"joystick");analogDrive=!_wcsicmp(mode,L"analog");steerExpo=profileFloat(L"SteerExpo",1.f,.5f,3.f);}
using ControllerFn=U32(__stdcall*)(float*,U32,char*,U32);static ControllerFn nlController=nullptr;
// Pad trace (pad_trace.csv, every 50 ms while controllers report): raw values, race/menu mode,
// keys we hold and whether nfs5 owns the foreground window (injected keys go to the foreground).
static int hudPanelsNow=-1;static FILE*padFile=nullptr;static unsigned padRows=0;static unsigned long long padNext=0;
static void tracePad(const float*v,bool racing){if(padRows>=36000)return;const unsigned long long now=GetTickCount64();if(now<padNext)return;padNext=now+50;
 if(!padFile){wchar_t path[MAX_PATH];std::swprintf(path,MAX_PATH,L"%lspad_trace.csv",Root);padFile=_wfopen(path,L"w");if(!padFile)return;std::fprintf(padFile,"ms,racing,focus,lx,ly,rx,ry,ltrig,rtrig,lgrip,rgrip,buttons,keys,ptr,ptrx,ptry,cammode,owned,hudpanels,curx,cury,clientw,clienth,rayu,rayv,map0,map1,map2,map3,mapsrc,opp\n");}
 DWORD pid=0;GetWindowThreadProcessId(GetForegroundWindow(),&pid);char keys[96]{};unsigned n=0;for(unsigned c=0;c<0x200&&n<88;++c)if(keyDown[c])n+=unsigned(std::snprintf(keys+n,sizeof keys-n,"%s%X",n?" ":"",c));
 std::fprintf(padFile,"%llu,%d,%d",now,racing?1:0,pid==GetCurrentProcessId()?1:0);for(unsigned i=1;i<9;++i)std::fprintf(padFile,",%.3f",v[i]);POINT cur{};RECT rc{};HWND wnd=GetForegroundWindow();GetCursorPos(&cur);ScreenToClient(wnd,&cur);GetClientRect(wnd,&rc); // pointer columns: menu pointer hit, game-screen u v, camera mode, HUD in cockpit panels, cursor in the client
 std::fprintf(padFile,",%u,%s,%d,%.4f,%.4f,%d,%d,%d,%ld,%ld,%ld,%ld",unsigned(v[9]),keys,v[10]>0?1:0,v[11],v[12],int(cameraMode()),camOwned?1:0,hudPanelsNow,cur.x,cur.y,rc.right,rc.bottom);
 // the ray on the 2D screen before the game-screen map, that map (x, y, w, h) and what the screen showed (1 TL HUD, 2 menu, 3 HUD capture)
 std::fprintf(padFile,",%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%d,%.2f\n",v[13],v[14],v[15],v[16],v[17],v[18],int(v[19]),nearestOpponent);if(++padRows%40==0)std::fflush(padFile);}
// Analog driving ([VR] ControllerDrive=analog, the default). Every input tick the game builds the
// local player's record 0x5E99DC {buttons, steer -63..63, throttle 0..126, brake 0..126} from its
// bound controls (0x412E70) and submits it (0x413800, called from the timer at 0x4A46D1 and the
// main loop at 0x415420). Both calls go through nl_input_thunk, which first puts the controller's
// continuous values into the record: the stick replaces steering outside its dead zone, the
// triggers raise throttle/brake (max with the game's value), so keyboard and a wheel keep working
// while the controller is idle. Gears, handbrake and camera stay key presses.
extern "C" void __cdecl nl_input_override();extern "C" char nl_input_thunk[];
__asm__(".text\n.globl _nl_input_thunk\n_nl_input_thunk:\n  call _nl_input_override\n  movl $0x413800, %eax\n  jmp *%eax\n");
static constexpr U32 InputRecord=0x5e99dc,InputSubmit=0x413800,InputSubmitCalls[2]{0x4a46d1,0x415420};
extern "C" void __cdecl nl_input_override(){if(!analogLive&&!testControlOn)return;auto*r=reinterpret_cast<volatile unsigned char*>(std::uintptr_t(InputRecord));
 if(analogLive){const LONG s=analogSteer,th=analogThrottle,br=analogBrake;if(s)r[1]=(unsigned char)(signed char)s;if(th>LONG(r[2]))r[2]=(unsigned char)th;if(br>LONG(r[3]))r[3]=(unsigned char)br;InterlockedIncrement(&analogWrites);}
 // The record's first byte: two held buttons (bits 0, 1) and the one-shot command pressed this tick, 1 + its index
 // in the game's 18 commands, in bits 3..7 (0x412E70 at 0x413260). SimCommand tests put one in.
 if(const LONG hold=simHold)r[0]=(unsigned char)(r[0]|hold);
 if(const LONG once=InterlockedExchange(&simCommandOnce,0)){r[0]=(unsigned char)((r[0]&7)|(once<<3));simCommandLast=int(once);++simCommandsSent;}
 else if(simCommand){static unsigned long long next=0;const unsigned long long now=GetTickCount64();if(!next)next=now+4000;
  if(now>=next){next=now+(unsigned long long)(simCommandSeconds*1000);const int k=simCommand>0?simCommand:1+int(simCommandsSent%18);r[0]=(unsigned char)((r[0]&7)|(k<<3));simCommandLast=k;++simCommandsSent;}}}
static void applyInputHook(){if(inputHooked||stopped||!analogDrive||!((controllersOn&&configuredMode==1)||simController||testControlOn))return;bool ok=true;for(U32 s:InputSubmitCalls)ok=patchCall(s,InputSubmit,nl_input_thunk,true)&&ok;inputHooked=ok;}
static void releaseInputHook(){analogLive=0;for(U32 s:InputSubmitCalls)patchCall(s,InputSubmit,nl_input_thunk,false);inputHooked=false;}
// Stick/trigger -> record units: dead zone, optional response curve ([VR] SteerExpo, 1 = linear).
static void setAnalog(float lx,float throttle,float brake){const float dz=.06f,a=std::fabs(lx);float x=a<dz?0.f:std::pow(std::min(1.f,(a-dz)/(1.f-dz)),steerExpo);
 analogSteer=LONG(std::lround(std::copysign(x,lx)*63.f));auto pedal=[](float v){return v<.03f?0L:LONG(std::lround(std::min(1.f,v)*126.f));};analogThrottle=pedal(throttle);analogBrake=pedal(brake);analogLive=1;}
// Test control ([Test] Control=1 in NFS5VRPreview.ini: tools/race_test.py sets it on the test copy, the play copy never
// has it). About ten times a second the observer looks for <game>\VRLogs\test_command.txt, runs its lines and deletes it:
//   head <yaw> <pitch> <x> <y> <z>   the simulated head, as [VR] SimYaw/SimPitch (degrees) and SimHeadX/Y/Z (metres)
//   snap                             an eye snapshot, as F5
//   view                             the next camera: the game's own switch 0x465A60, as its camera key calls it from
//                                    the main loop (0x415AF2; the camera, music and HUD keys never enter the input record)
//   snapab <a> <b>                   two snapshots of one place: frames under occlusion rule a, then under rule b
//   set <name> <value>               viewdist ([VR] ViewDistance), viewcap (its cap in metres), scenelod ([VR] SceneLod),
//                                    occl ([Test] Occlusion), fog (the driver: 0 as the game asks, 1 none), skipfrom / skipto (the driver leaves these eye batches of each
//                                    frame out) while the game runs
//   command <k>                      one of the game's one-shot commands that travel in the input record, as a key press
//                                    would put it (13 = lights; the record's bits 3..7, see nl_input_override)
// No keys, no mouse: a run can turn the head, change the view and take snapshots while the game drives the car.
// Status "test":[on, lines run, last (1 head, 2 snap, 3 view, 4 snapab, 5 set, 100 + k command)].
static void testControl(){if(!testControlOn)return;static unsigned long long next=0;const unsigned long long now=GetTickCount64();if(now<next)return;next=now+100;
 wchar_t path[MAX_PATH];std::swprintf(path,MAX_PATH,L"%lstest_command.txt",RunBase);FILE*f=_wfopen(path,L"r");if(!f)return;char line[160];
 while(std::fgets(line,sizeof line,f)){float v[5]{};int k=0,k2=0;char name[16]{};
  if(std::sscanf(line,"head %f %f %f %f %f",v,v+1,v+2,v+3,v+4)>=2){auto in=[](float x,float lo,float hi){return std::isfinite(x)?std::fmax(lo,std::fmin(hi,x)):0.f;};simYaw=in(v[0],-90,90);simPitch=in(v[1],-60,60);for(int i=0;i<3;++i)simHead[i]=in(v[2+i],-5,5);++testLines;testLast=1;}
  else if(std::sscanf(line,"set %15s %f",name,v)==2){ /* a setting changed while the game runs, to compare at one place */
   if(!std::strcmp(name,"viewdist")&&v[0]>=.2f&&v[0]<=8)viewDistK=v[0];else if(!std::strcmp(name,"viewcap")&&v[0]>=50&&v[0]<=60000)viewDistCap=v[0];
   else if(!std::strcmp(name,"scenelod")&&v[0]>=.1f&&v[0]<=100){sceneLodK=v[0];sceneLodInv=1.f/(v[0]*v[0]);}else if(!std::strcmp(name,"occl"))occlRule=occlRuleIni=int(v[0]);else if(!std::strcmp(name,"objlimit"))objLimitRule=int(v[0]);else if(!std::strcmp(name,"panels"))testNoPanels=v[0]==0;else if(!std::strcmp(name,"fog")&&nlSetTest)nlSetTest(1,U32(v[0]));else if(!std::strcmp(name,"skipfrom")&&nlSetTest)nlSetTest(2,U32(v[0]));else if(!std::strcmp(name,"skipto")&&nlSetTest)nlSetTest(3,U32(v[0]));else if(!std::strcmp(name,"decal")&&nlSetTest)nlSetTest(4,U32(v[0]));else if(!std::strcmp(name,"nudge")&&nlSetTest&&v[0]>=0)nlSetTest(5,U32(v[0]*100.f+.5f));else if(!std::strcmp(name,"nudgeall")&&nlSetTest)nlSetTest(6,U32(v[0]));else if(!std::strcmp(name,"decalsteps"))decalStepsRule=int(v[0]);else if(!std::strcmp(name,"shadowpaint")&&nlSetTest)nlSetTest(9,U32(v[0]));else if(!std::strcmp(name,"shadowsplit")&&nlSetTest)nlSetTest(10,U32(v[0]));else if(!std::strcmp(name,"screen")&&nlSetTest)nlSetTest(11,U32(v[0]));else if(!std::strcmp(name,"samples")&&nlSetTest)nlSetTest(13,U32(v[0]));else if(!std::strcmp(name,"mirroropen"))mirrorOpen=v[0]!=0;else if(!std::strcmp(name,"hudavoid")&&nlSetTest)nlSetTest(12,U32(v[0]));else if(!std::strcmp(name,"shadowtrace")&&nlSetTest)nlSetTest(7,U32(v[0]));else if(!std::strcmp(name,"shadowlift")&&nlSetTest&&v[0]>=0)nlSetTest(8,U32(v[0]*1000.f+.5f));
   ++testLines;testLast=5;}
  else if(std::sscanf(line,"snapab %d %d",&k,&k2)==2){if(!occlPairStage){occlPair[0]=k;occlPair[1]=k2;occlRule=k;occlusionArm();occlPairStage=1;occlPairFlip=flips+3;}++testLines;testLast=4;}
  else if(std::sscanf(line,"snapfly %d %d",&k,&k2)>=1){snapFly=k;snapFlyStep=U32(k2);++testLines;testLast=5;} // k pictures of the fly-by before a race, from its step k2 (64 a second) on
  else if(!std::strncmp(line,"snap",4)){if(!stopped&&armed&&!flatMode&&nlSnapshot)nlSnapshot();occlusionArm();++testLines;testLast=2;}
  else if(!std::strncmp(line,"view",4)){if(indexed_lab::word(CarSlot)>=0x10000&&raceState()==3)reinterpret_cast<CycleViewFn>(std::uintptr_t(CycleView))(0);++testLines;testLast=3;}
  else if(std::sscanf(line,"command %d",&k)==1&&k>=1&&k<=18){InterlockedExchange(&simCommandOnce,k);++testLines;testLast=100+k;}}
 std::fclose(f);DeleteFileW(path);}
static void occlusionPair(){if(!occlPairStage||flips<occlPairFlip)return;const bool eyes=!stopped&&armed&&!flatMode&&nlSnapshot; // three flips under a rule: the eyes show it
 if(eyes)nlSnapshot();if(occlPairStage==1){occlRule=occlPair[1];occlusionArm();occlPairStage=2;occlPairFlip=flips+3;}else{occlRule=occlRuleIni;occlPairStage=0;}}
static void updateInput(){
 testControl();occlusionPair();if(snapFly>0&&cameraMode()==14&&indexed_lab::word(0x606AA0)>=snapFlyStep&&!stopped&&armed&&!flatMode&&nlSnapshot){nlSnapshot();--snapFly;}applyInputHook();
 float v[20]{};bool have=false;
 if(simController){const float t=float(GetTickCount64()%100000)/1000.f;v[0]=1;if(simControllerMode==1){v[6]=1;v[1]=.6f*std::sin(6.2831853f*t/4.f);}else if(simControllerMode==3){v[5]=1;v[1]=-.7f;}else if(simControllerMode==4){v[6]=.7f;v[1]=.5f;}else if(simControllerMode==7||simControllerMode==8){ /* by distance from the start: 7 drives SimDriveMeters then holds; 8 steps SimStepMeters, holds SimHoldSeconds, again */
  static bool go=false,switched=false;static float start[3],from[3];static unsigned long long held=0,stopped7=0;float c[3];const U32 car=indexed_lab::word(CarSlot);const bool ok=car>=0x10000&&fast_read::copy(c,car+0x330,12);
  if(raceState()!=3||!ok){go=false;}else{if(!go){go=true;std::memcpy(start,c,12);std::memcpy(from,c,12);held=0;stopped7=0;switched=false;}
   auto dist=[&](const float*a){double s2=0;for(int i=0;i<3;++i)s2+=double(c[i]-a[i])*double(c[i]-a[i]);return std::sqrt(s2);};const unsigned long long now2=GetTickCount64();
   bool drive=simControllerMode==7?dist(start)<simDriveMeters:(held?now2-held>=(unsigned long long)(simHoldSeconds*1000):dist(from)<simStepMeters);
   if(simControllerMode==8&&held&&drive){held=0;std::memcpy(from,c,12);}else if(simControllerMode==8&&!held&&!drive)held=now2;
   static float lastC[3]{};static unsigned long long lastT=0;static double speed=0;if(now2-lastT>=100){if(lastT){double s2=0;for(int i=0;i<3;++i)s2+=double(c[i]-lastC[i])*double(c[i]-lastC[i]);speed=std::sqrt(s2)*1000.0/double(now2-lastT);}std::memcpy(lastC,c,12);lastT=now2;}
   if(drive){if(speed<simMaxSpeed)v[6]=1;InterlockedExchange(&simHold,0);}else{v[9]=4;InterlockedExchange(&simHold,3);} /* at most SimMaxSpeed (4 m/s): the handbrake then stops within a metre or two */
   if(simControllerMode==7&&!drive){if(!stopped7)stopped7=now2;else if(simLightsAfterStop&&!switched&&now2-stopped7>3000){switched=true;InterlockedExchange(&simCommandOnce,13);}}}} /* [VR] SimLightsAfterStop: the lights switched once, 3 s after the stop */
 else if(simControllerMode==6){static unsigned long long go=0;if(raceState()==3){if(!go)go=GetTickCount64();}else go=0;const double s=go?double(GetTickCount64()-go)/1000.0:-1; /* creep: SimDriveSeconds of throttle, SimHoldSeconds on the handbrake, again */
  const double period=double(simDriveSeconds+simHoldSeconds),ph=s>=0?std::fmod(s,period):-1;if(ph>=0&&ph<simDriveSeconds){v[6]=1;InterlockedExchange(&simHold,0);}else if(ph>=0){v[9]=4;InterlockedExchange(&simHold,3);}}
 else if(simControllerMode==5){static unsigned long long go=0;if(raceState()==3){if(!go)go=GetTickCount64();}else go=0;const double s=go?double(GetTickCount64()-go)/1000.0:-1;if(s>=0&&s<simDriveSeconds)v[6]=1;else if(s>=0)v[9]=4;InterlockedExchange(&simHold,s>=simDriveSeconds?3:0);} /* then the handbrake (the pad's button and the record's held buttons): the brake reverses at a standstill (automatic) */have=true;} // 2: idle controller
 else if(controllersOn&&configuredMode==1&&nlController&&!stopped){have=nlController(v,20,padProfile,sizeof padProfile)==nfs5_live::Ok;}
 std::memcpy(padValues,v,sizeof v);if(have)++padValid;
 if(!have){analogLive=0;releaseKeys();if(joySlots){vr_input::State s;s.active=vr_input::current().active;vr_input::set(s);}return;}
 const float lx=v[1],ly=v[2],rx=v[3],ry=v[4],brake=v[5],throttle=v[6],lgrip=v[7],rgrip=v[8];const unsigned b=unsigned(v[9]);
 static unsigned prev=0;const unsigned pressed=b&~prev;prev=b;
 // Recenter: left stick click, or both grips held for a second.
 static unsigned long long gripSince=0;const unsigned long long now=GetTickCount64();
 if(lgrip>.8f&&rgrip>.8f){if(!gripSince)gripSince=now;else if(now-gripSince>1000&&gripSince!=1){if(nlRecenter)nlRecenter();gripSince=1;}}else gripSince=0;
 if((pressed&32)&&nlRecenter)nlRecenter();
 const bool racing=(renderHooked||(flatMode&&simController))&&now-lastStepChange<300;tracePad(v,racing); // flat: only the test pad
 if(joySlots){vr_input::State s;s.active=vr_input::current().active;s.steer=lx;s.leftY=ly;s.throttle=throttle;s.brake=brake;s.lookX=rx;s.lookY=ry;s.buttons=b;vr_input::set(s);}
 if(racing){
  // Seat: right grip held alone + right stick (0.15 m/s), saved per car when the grip is released.
  {static unsigned long long last=0;static bool adjusting=false;const float dt=last?float(std::min<unsigned long long>(now-last,100))/1000.f:0;last=now;
   if(rgrip>.8f&&lgrip<.5f&&camOwned){const float dz=.2f;if(std::fabs(ry)>dz)seatAdjust[0]=std::fmax(-.3f,std::fmin(.3f,seatAdjust[0]+ry*.15f*dt));if(std::fabs(rx)>dz)seatAdjust[1]=std::fmax(-.3f,std::fmin(.3f,seatAdjust[1]+rx*.15f*dt));adjusting=true;}
   else if(adjusting&&rgrip<.5f){adjusting=false;saveSeat();}}
  const bool keyDrive=!driveJoystick&&!inputHooked;if(inputHooked)setAnalog(lx,throttle,brake);
  sendKey(padKeys.up,keyDrive&&pulse(throttle,.08f));sendKey(padKeys.down,keyDrive&&pulse(brake,.08f));
  sendKey(padKeys.left,keyDrive&&pulse(-lx,.12f));sendKey(padKeys.right,keyDrive&&pulse(lx,.12f));
  sendKey(padKeys.shiftUp,(b&1)!=0);sendKey(padKeys.shiftDown,(b&2)!=0);sendKey(padKeys.handbrake,(b&4)!=0);sendKey(padKeys.camera,(b&8)!=0);sendKey(padKeys.esc,(b&16)!=0||((b&64)!=0&&rgrip<.5f)); /* pause: left menu button or right stick click */
  sendKey(padKeys.enter,false);sendMouse(false);
 }else{
  analogLive=0;
  // Menus: stick directions (either stick) as arrow keys, repeated while held.
  static unsigned dir=0;static unsigned long long dirSince=0,lastRepeat=0;const float x=std::fabs(lx)>std::fabs(rx)?lx:rx,y=std::fabs(ly)>std::fabs(ry)?ly:ry;
  unsigned want=0;if(std::fabs(x)>.6f||std::fabs(y)>.6f)want=std::fabs(x)>std::fabs(y)?(x<0?padKeys.left:padKeys.right):(y>0?padKeys.up:padKeys.down);
  for(unsigned k:{padKeys.left,padKeys.right,padKeys.up,padKeys.down,padKeys.shiftUp,padKeys.shiftDown,padKeys.handbrake,padKeys.camera})if(k!=want)sendKey(k,false);
  if(want!=dir){dir=want;dirSince=lastRepeat=now;if(want)sendKey(want,true);}
  else if(want&&now-dirSince>400&&now-lastRepeat>150){sendKey(want,false);sendKey(want,true);lastRepeat=now;}
  sendKey(padKeys.enter,(b&1)!=0);sendKey(padKeys.esc,(b&(2|16|64))!=0);
  updatePointer(v);
 }}
// Tick trace ([VR] TickTrace=1): the game's 128 Hz timer counters at every flip, to see how its
// main loop paces frames (frames land on multiples of 7.8 ms).
static FILE*tickFile=nullptr;static unsigned tickRows=0;
static void traceTicks(LARGE_INTEGER now){if(!tickTrace||tickRows>=20000||!lastMainFlip||flips-lastMainFlip>2)return; // race frames only
 if(!tickFile){wchar_t path[MAX_PATH];std::swprintf(path,MAX_PATH,L"%lstick_trace.csv",Root);tickFile=_wfopen(path,L"w");if(!tickFile)return;std::fprintf(tickFile,"flip,qpc,mainQpc,flipEndQpc,e8,e0,ec,f0,f8,b8,ac8,a9c,aa0,a00\n");}
 static constexpr U32 at[]{0x6559e8,0x6559e0,0x6559ec,0x6559f0,0x6559f8,0x5e99b8,0x606ac8,0x606a9c,0x606aa0,0x655a00};
 std::fprintf(tickFile,"%u,%lld,%lld,%lld",flips,(long long)now.QuadPart,(long long)mainStart.QuadPart,(long long)flipEnd.QuadPart);for(U32 a:at)std::fprintf(tickFile,",%d",int(indexed_lab::word(a)));std::fprintf(tickFile,"\n");if(++tickRows%500==0)std::fflush(tickFile);}
// View events: every change of the game's view number (0x627F3C) or C-key index (0x627F3E),
// with the 4-entry view table, camera inputs and our ownership, to debug view switching.
static FILE*viewFile=nullptr;static U32 lastView=0xffffffff;static unsigned viewRows=0;
static void traceView(){U32 v=0;fast_read::copy(&v,CameraMode,4);if(v==lastView||viewRows>=2000)return;lastView=v;
 if(!viewFile){wchar_t path[MAX_PATH];std::swprintf(path,MAX_PATH,L"%lsview_events.csv",Root);viewFile=_wfopen(path,L"w");if(!viewFile)return;std::fprintf(viewFile,"flip,mode,index,t0,t1,t2,t3,owned,ang0,ang1,ang2,off0,off1,off2,base0,base1,base2,boff0,boff1,boff2\n");}
 short table[8]{};fast_read::copy(table,0x658294,16);float a[3]{},o[3]{};fast_read::copy(a,CameraAngles,12);fast_read::copy(o,CameraOffset,12);
 std::fprintf(viewFile,"%u,%d,%d,%d,%d,%d,%d,%d",flips,short(v&0xffff),short(v>>16),table[0],table[2],table[4],table[6],camOwned?1:0);for(float x:a)std::fprintf(viewFile,",%.4f",x);for(float x:o)std::fprintf(viewFile,",%.4f",x);for(float x:camBase)std::fprintf(viewFile,",%.4f",x);for(float x:camBaseOffset)std::fprintf(viewFile,",%.4f",x);std::fprintf(viewFile,"\n");std::fflush(viewFile);++viewRows;}
// Diagnostic ([VR] PaceHz, Mode 2 only): flips wait for the next 1/PaceHz boundary like a headset's
// xrWaitFrame does, so desktop runs see VR-like render timing against the 64 Hz sim.
static void paceFlip(){if(!paceHz||configuredMode!=2||!clockFrequency.QuadPart)return;const long long period=clockFrequency.QuadPart/paceHz;LARGE_INTEGER q;QueryPerformanceCounter(&q);const long long next=(q.QuadPart/period+1)*period;
 for(;;){QueryPerformanceCounter(&q);const long long left=next-q.QuadPart;if(left<=0)break;if(left*1000>2*clockFrequency.QuadPart)Sleep(1);else YieldProcessor();}}
static void __stdcall hookFlip(){
 {vrdiag::KeepLastError keep;if(!ownerThread){ownerThread=GetCurrentThreadId();if(!install()){stopped=true;reason="installation rejected";}else reason="installed; F7 starts preview";status();}
 if(GetCurrentThreadId()==ownerThread){++flips;paceFlip();
   {LARGE_INTEGER now;QueryPerformanceCounter(&now);closePerfFrame(now);traceTicks(now);traceView();updateInput();}
   // HUD panels in the cockpit while racing (sim steps advancing); pause, menus, results and chase views keep the floating HUD.
   if(nlSetHudRacing){static int last=-1;const int racing=camOwned&&renderHooked&&!testNoPanels&&GetTickCount64()-lastStepChange<300?1:0,flags=racing|((camBaseOffset[0]>0)!=(indexed_lab::word(0x65742c)!=0)?2:0); /* offset x > 0: right-hand drive; on a mirrored track the offset's x is negated and the car sits on screen as ever */hudPanelsNow=racing;if(flags!=last){nlSetHudRacing(U32(flags));last=flags;}}
   if(flatMode){applyLod();applyMirrorDist();applyViewDist();applySceneLod();applyFlatHooks();applyGlow(glowTrace);applyOcclusion(objLimitRule!=0||occlTrace||occlRuleIni!=0||testControlOn);if(!sunGlarePatched&&patchCall(SunGlareCall,SunGlare,reinterpret_cast<const void*>(&nl_sun_glare),true))sunGlarePatched=true;} /* flat too: sunSeen for comparison */else if(tlMode){applyCamera();applyFov();applyNear();applyDecalSteps(nearOwned&&!stopped);applyGlow(armed&&!stopped);applyOcclusion(!stopped&&(objLimitRule!=0||occlTrace||occlRuleIni!=0||testControlOn));applyLod();applyMirrorDist();applyViewDist();applySceneLod();applyUncap();applyRenderHook();applySunHook();}
   if(!stopped&&keyEdge(VK_F9)){fast_read::enabled=!fast_read::enabled&&fast_read::install();lastFlipEntry={};}
  if(!stopped&&!indexed_lab::exists(Enable)){pendingStop=true;reason="enable removed";}
  if(!stopped&&keyEdge(VK_F8)){pendingStop=true;reason="stopped by F8";}
  if(!stopped&&configuredMode!=0&&keyEdge(VK_F7)){armed=!armed;if(armed){armFlip=flips;armedAt=GetTickCount64();reason="continuous preview active";}else{stopXRPending=true;reason="preview paused by F7";}}
  if(!stopped&&armed&&configuredMode==1&&keyEdge(VK_F6)&&nlRecenter)nlRecenter();
  if(!stopped&&armed&&!flatMode&&keyEdge(VK_F5)&&nlSnapshot)nlSnapshot(); // flat: F5 is only the game's HUD toggle
  if(!stopped&&keyEdge(VK_F11)){interpEnabled=!interpEnabled;++interpToggles;}if(!stopped&&sceneLodPatched&&keyEdge(VK_INSERT))sceneLodInv=sceneLodInv<1.f?1.f:1.f/(sceneLodK*sceneLodK); // Insert: scenery detail distance on/off, to compare (F12 is the game's horizon toggle) // F11: frame interpolation on/off, to compare in the headset
  if(!stopped&&!armed&&((autoArm&&(configuredMode!=0||mainsSeenUnarmed>=DiagnosticArmMains))||indexed_lab::exists(Arm))){autoArm=false;DeleteFileW(Arm);armed=true;armFlip=flips;armedAt=GetTickCount64();reason=configuredMode==0?"bounded natural-source diagnostic":"continuous preview active";}
  if(armed&&((configuredMode==0&&flips-armFlip>=600)||(captureOwners&&owners>=captureOwners)||(previewSeconds&&GetTickCount64()-armedAt>=1000ull*previewSeconds))){pendingStop=true;reason="configured preview budget reached";}
  if(!depth&&lifecycle.active()){auto stale=lifecycle.missingEnd(ownerThread);dropOwner(DropMissingEnd);nlAbort(captureId,stale.owner.identity.ownerSerial);writeSeal(stale);linkState.endPass();unionRecorder.end(liveOwner.identity);gateRecorder.endOwner(gateOwner);backendOwner=backendBound=ownerDropped=false;currentPass={};gateOwner={};gateCamera={};}
  if(!depth&&(stopped||pendingStop))stop();if(GetTickCount64()-lastStatus>=1000){lastStatus=GetTickCount64();testSubclassAbove();status();}
 }}
 QueryPerformanceCounter(&flipStart);originalFlip();QueryPerformanceCounter(&flipEnd);
 {vrdiag::KeepLastError keep;if(ownerThread==GetCurrentThreadId()){if(clockFrequency.QuadPart)lastFlipMs=double(flipEnd.QuadPart-flipStart.QuadPart)*1000/double(clockFrequency.QuadPart);if(raceFlip){auto&p=perf[perfMode()];++p.flips;p.flipMs+=lastFlipMs;double st[FlipStages]{};if(nlFlipStages&&nlFlipStages(st,FlipStages)==nfs5_live::Ok)for(unsigned i=0;i<FlipStages;++i)p.stageMs[i]+=st[i];}nfs5_live_lifecycle::Seal seal;while(lifecycle.takeReady(ownerThread,seal))lifecycle.release(seal.token,ownerThread);if(stopXRPending&&nlStopXR){const U32 result=nlStopXR();if(result==nfs5_live::Ok||result==nfs5_live::Disabled)stopXRPending=false;}if(stopped&&!stopXRPending&&!flipRestored)stop();if(stopped)status();}}
}
// Showcase guard: the five FE car-accessor showcase handlers (0x50DA30.., GenericCar.Car, UsedCar.Car, ...) load the
// accessor's car model (0x508B70) and hand the accessor to the showcase (0x50E6A0) without checking it has a car. With
// none (Evolution: an empty used car lot, or the garage before the first purchase) the loader formats "%s%s.fsh" from
// car+0xE3 and crashed in sprintf; the showcase screen reads the same null car for its texts after that. The original
// game crashes the same way (user, flat game), so this is installed whether or not the VR preview is enabled: a null car
// is replaced by the first car of the owned cars, the dealer's or the generic accessor (the dealer always has one), and
// the showcase shows that car.
static constexpr U32 ShowcaseLoad=0x508B70,ShowcaseSet=0x50E6A0,ShowcaseSites[5]{0x50DA62,0x50DAB2,0x50DB02,0x50DB52,0x50DBA2};
static constexpr U32 FeAccessorByName=0x4B7AB0,RtDynamicCast=0x5A134B,FeAccessorType=0x5CD6A8,FeCarAccessorType=0x5D7160;
static void*showcaseAccessor=nullptr; // the replacement accessor for the set call that follows the load
static void*showcaseCar(void*accessor){return accessor?reinterpret_cast<void*(__thiscall*)(void*)>((*reinterpret_cast<std::uintptr_t**>(accessor))[0x90/4])(accessor):nullptr;}
static void __cdecl nl_showcase_load(void*car){showcaseAccessor=nullptr;
 if(!car){++showcaseNull;for(const char*name:{"OwnedCars.Car","DealerCar.Car","GenericCar.Car"}){ // as the handlers find theirs
   void*fe=reinterpret_cast<void*(__cdecl*)(const char*)>(std::uintptr_t(FeAccessorByName))(name);
   void*accessor=fe?reinterpret_cast<void*(__cdecl*)(void*,long,void*,void*,int)>(std::uintptr_t(RtDynamicCast))(fe,0,reinterpret_cast<void*>(std::uintptr_t(FeAccessorType)),reinterpret_cast<void*>(std::uintptr_t(FeCarAccessorType)),0):nullptr;
   if(void*other=showcaseCar(accessor)){car=other;showcaseAccessor=accessor;break;}}
  showcaseSkip=!car;if(!car)return;}
 else showcaseSkip=false;
 reinterpret_cast<void(__cdecl*)(void*)>(std::uintptr_t(ShowcaseLoad))(car);}
static void __cdecl nl_showcase_set(void*accessor){if(showcaseSkip){showcaseSkip=false;return;}if(showcaseAccessor){accessor=showcaseAccessor;showcaseAccessor=nullptr;}reinterpret_cast<void(__cdecl*)(void*)>(std::uintptr_t(ShowcaseSet))(accessor);}
// The button itself: the used car and garage screens' callback lists (FEUsedCarCallbackList / FEGarageCallBackList,
// vtable slot 1 = their button update, which greys out buy and test drive with no car: 0x4F7310) leave ID_SHOWCASE on.
// Wrapped: after the game's update, ID_SHOWCASE is enabled only while the screen's accessor has a car (SetEnabled
// 0x50D880, thiscall name/enabled/0, as the game does for its other buttons). The dealer always has cars.
static constexpr U32 FeSetEnabled=0x50D880,UsedUpdateSlot=0x5B7924,UsedUpdate=0x4F7310,GarageUpdateSlot=0x5B9B98,GarageUpdate=0x50F970;
static void*showcaseAccessorByName(const char*name){void*fe=reinterpret_cast<void*(__cdecl*)(const char*)>(std::uintptr_t(FeAccessorByName))(name);
 return fe?reinterpret_cast<void*(__cdecl*)(void*,long,void*,void*,int)>(std::uintptr_t(RtDynamicCast))(fe,0,reinterpret_cast<void*>(std::uintptr_t(FeAccessorType)),reinterpret_cast<void*>(std::uintptr_t(FeCarAccessorType)),0):nullptr;}
static void showcaseButton(void*screen,const char*accessor){const bool car=showcaseCar(showcaseAccessorByName(accessor))!=nullptr;if(!car)++showcaseDisabled;
 reinterpret_cast<void(__thiscall*)(void*,const char*,int,void*)>(std::uintptr_t(FeSetEnabled))(screen,"ID_SHOWCASE",car?1:0,nullptr);}
static void __fastcall nl_used_update(void*screen,void*){reinterpret_cast<void(__thiscall*)(void*)>(std::uintptr_t(UsedUpdate))(screen);showcaseButton(screen,"UsedCar.Car");}
static void __fastcall nl_garage_update(void*screen,void*){reinterpret_cast<void(__thiscall*)(void*)>(std::uintptr_t(GarageUpdate))(screen);showcaseButton(screen,"OwnedCars.Car");}
static bool patchSlot(U32 slot,U32 original,const void*hook){U32 now=0;if(!fast_read::copy(&now,slot,4)||now!=original)return false;auto*p=reinterpret_cast<U32*>(std::uintptr_t(slot));DWORD protection=0,unused=0;
 if(!VirtualProtect(p,4,PAGE_READWRITE,&protection))return false;*p=U32(reinterpret_cast<std::uintptr_t>(hook));VirtualProtect(p,4,protection,&unused);return true;}
// Transition wait: at race start, race end and replay start the game (0x4A88A0, called from 0x4B6DAA) asks its sample cache
// for two entries per opponent (0x4A8570(bank 1, 2 * car + 1 + k, 0), and once bank 1 entry 0) and loops until each is
// ready or 640 timer ticks (5 s) have passed. An entry past the end of its bank's table can never be requested: the request
// (0x4B05A0) refuses an index above the count the bank has (table 0x657308, 16 bytes per bank: id, loaded, entries, last
// index). With the installed data bank 1 ends at 17 and the opponents ask for 23 and 24, so every transition waited the full
// 5 s, in the flat game too (the frames stop; in the headset SteamVR then shows the frozen view and its loading screen). Such
// an entry now counts as ready at once; every entry that can be requested is waited for as before.
static constexpr U32 PreloadGet=0x4A8570,PreloadBanks=0x657308,PreloadSites[3]{0x4A89BD,0x4A89F7,0x4A8A1B};
static int __cdecl nl_preload_get(int bank,int index,int flag){
 if(flag==0&&bank>=0&&bank<8){U32 b[4]{};if(fast_read::copy(b,PreloadBanks+16*U32(bank),16)&&b[1]&&b[2]&&(index<0||index>int(b[3]))){++preloadSkips;return 0;}}
 return reinterpret_cast<int(__cdecl*)(int,int,int)>(std::uintptr_t(PreloadGet))(bank,index,flag);}
static void installPreloadWait(){for(U32 s:PreloadSites)if(patchCall(s,PreloadGet,reinterpret_cast<const void*>(&nl_preload_get),true))++preloadPatched;}
static void installShowcaseGuard(){for(U32 s:ShowcaseSites){unsigned char next[5]{};if(!fast_read::copy(next,s+6,5)||next[0]!=0xe8)continue; /* each handler: push eax; call load; push esi; call set */
  if(patchCall(s,ShowcaseLoad,reinterpret_cast<const void*>(&nl_showcase_load),true)){if(patchCall(s+6,ShowcaseSet,reinterpret_cast<const void*>(&nl_showcase_set),true))++showcasePatched;else patchCall(s,ShowcaseLoad,reinterpret_cast<const void*>(&nl_showcase_load),false);}}
 if(patchSlot(UsedUpdateSlot,UsedUpdate,reinterpret_cast<const void*>(&nl_used_update)))showcasePatched+=10;
 if(patchSlot(GarageUpdateSlot,GarageUpdate,reinterpret_cast<const void*>(&nl_garage_update)))showcasePatched+=100;}
// The side mirror glasses of the car this render (side_mirrors.hpp by the car's name and the game's half height): their
// corners in world space for the passes' cameras and in source space, with their outlines, for the driver.
// The car's mirrors for the cockpit HUD panels (backend/hud_panels_layer.hpp: the map and the positions step aside from
// them): azimuth and elevation of each glass from the seat (base camera offset and seat adjustment), from the same
// tables that put the mirror pictures there. Sent when the car, the seat or the side changes. On a mirrored track the
// base offset's x and the car frame's are negated and so is the picture: the same numbers as on any track.
using HudObstaclesFn=U32(__stdcall*)(const float*,U32);static HudObstaclesFn nlSetHudObstacles=nullptr;static unsigned hudObstaclesSent=0;
static void placeHudObstacles(){if(!nlSetHudObstacles||!camOwned)return;const U32 car=indexed_lab::word(CarSlot);float half[3];if(car<0x10000||!fast_read::copy(half,car+0x3a8,12)||!std::isfinite(half[1]))return;
 const bool mirrored=indexed_lab::word(0x65742c)!=0;const float eye[3]{mirrored?-camBaseOffset[0]:camBaseOffset[0],camBaseOffset[1]+seatAdjust[0],camBaseOffset[2]+seatAdjust[1]};
 static float last[5]{};static char lastName[32]{};static bool sent=false;const float now[5]{eye[0],eye[1],eye[2],half[1],half[0]};
 if(sent&&!std::memcmp(now,last,sizeof now)&&!std::strncmp(lastName,carName,sizeof lastName-1))return;std::memcpy(last,now,sizeof now);std::snprintf(lastName,sizeof lastName,"%s",carName);sent=true;
 float out[12];U32 n=0;const auto add=[&](const float*corners){float r[4]{1e9f,-1e9f,1e9f,-1e9f};for(unsigned v=0;v<4;++v){const float*l=corners+3*v;const double x=-double(l[0])-eye[0],y=double(l[1])-half[1]-eye[1],z=-double(l[2])-eye[2];
   const float az=float(std::atan2(x,z)*57.29577951308232),el=float(std::atan2(y,std::hypot(x,z))*57.29577951308232);r[0]=std::fmin(r[0],az);r[1]=std::fmax(r[1],az);r[2]=std::fmin(r[2],el);r[3]=std::fmax(r[3],el);}
  for(float f:r)if(!std::isfinite(f))return;std::memcpy(out+4*n++,r,sizeof r);};
 const auto*named=carName[0]?mirror_points::FindNamed(carName,half[1]):nullptr;const auto*entry=named?nullptr:mirror_points::Find(camBaseOffset,half);
 if(named)add(named->corners);else if(entry)add(entry->corners);const U32 interior=n?0x100:0;
 if(carName[0])for(char side:{'L','R'})if(const auto*e=side_mirrors::Find(carName,half[1],side))add(e->corners);
 nlSetHudObstacles(out,n|interior);++hudObstaclesSent;}
static void placeSideGlass(){sideWorldValid[0]=sideWorldValid[1]=false;if(!sideMirrors||!nlSetSideMirror||!camOwned||!carName[0])return;const U32 car=indexed_lab::word(CarSlot);CarPose pc;float pos[3],rot[9],half[3];
 if(car<0x10000||!readPose(car,pc)||!fast_read::copy(half,car+0x3a8,12)||!fast_read::copy(pos,CamPosition,12)||!fast_read::copy(rot,CamRotation,36)||!std::isfinite(half[1]))return;
 const bool mirrored=indexed_lab::word(0x65742c)!=0;const double sx=mirrored?-1:1; // mirror mode: the car frame's x negated, and the picture's: source x negated (as placeCarGlass)
 for(unsigned k=0;k<2;++k){const auto*e=side_mirrors::Find(carName,half[1],k?'R':'L');if(!e)continue;float data[31+side_mirrors::MaxMesh*15]{};
  for(unsigned v=0;v<4;++v){const float*l=e->corners+3*v;const double local[3]{mirrored?l[0]:-l[0],l[1]-half[1],-l[2]};
   for(int i=0;i<3;++i){double w=pc.pos[i];for(int j=0;j<3;++j)w+=double(pc.rot[j*3+i])*local[j];sideWorld[k][v*3+i]=float(w);}
   for(int i=0;i<3;++i){double s=0;for(int j=0;j<3;++j)s+=double(rot[i*3+j])*(double(sideWorld[k][v*3+j])-pos[j]);data[v*3+i]=float(i?s:sx*s);}}
  for(int j=0;j<8;++j){data[12+2*j]=e->outline[2*j];data[13+2*j]=e->outline[2*j+1];}
  // The mirror as a driver sets it: the car models' glasses face straight back, and from the seat they showed the road
  // beside the car only. The plane reflecting the line of sight from the seat's eye (base offset and seat adjustment,
  // not the head: the plane stays fixed in the car) to the glass centre onto a view back along the car, 10 degrees
  // outward and 2 down: n = (o - i) / |o - i|. The glass itself (corners, outline) stays as modelled.
  {double cl[3]{};for(unsigned v=0;v<4;++v){const float*l=e->corners+3*v;cl[0]+=0.25*(mirrored?l[0]:-l[0]);cl[1]+=0.25*(l[1]-half[1]);cl[2]+=0.25*(-l[2]);}
   const double el[3]{camBaseOffset[0],camBaseOffset[1]+seatAdjust[0],camBaseOffset[2]+seatAdjust[1]};double i[3],o[3]{cl[0]<el[0]?-0.176:0.176,-0.035,-1.0},nl[3];
   for(int q=0;q<3;++q)i[q]=cl[q]-el[q];const double li=std::sqrt(i[0]*i[0]+i[1]*i[1]+i[2]*i[2]),lo=std::sqrt(o[0]*o[0]+o[1]*o[1]+o[2]*o[2]);if(!(li>1e-6))continue;
   for(int q=0;q<3;++q)nl[q]=o[q]/lo-i[q]/li;const double ln=std::sqrt(nl[0]*nl[0]+nl[1]*nl[1]+nl[2]*nl[2]);if(!(ln>1e-6))continue;for(double&v:nl)v/=ln;
   for(int q=0;q<3;++q){double w=0;for(int j=0;j<3;++j)w+=double(pc.rot[j*3+q])*nl[j];sideNormal[k][q]=float(w);}
   for(int q=0;q<3;++q){double s=0;for(int j=0;j<3;++j)s+=double(rot[q*3+j])*sideNormal[k][j];data[28+q]=float(q?s:sx*s);}}
  // The glass triangles (source space) and their (s, t) on the image after the plane: the image goes on them.
  const int meshCount=std::min(e->meshCount,side_mirrors::MaxMesh);
  for(int v=0;v<meshCount*3;++v){const float*l=e->mesh+3*v;const double local[3]{mirrored?l[0]:-l[0],l[1]-half[1],-l[2]};double w3[3];
   for(int i=0;i<3;++i){double w=pc.pos[i];for(int j=0;j<3;++j)w+=double(pc.rot[j*3+i])*local[j];w3[i]=w;}
   for(int i=0;i<3;++i){double s=0;for(int j=0;j<3;++j)s+=double(rot[i*3+j])*(w3[j]-pos[j]);data[31+v*3+i]=float(i?s:sx*s);}
   data[31+meshCount*9+v*2]=e->meshSt[2*v];data[32+meshCount*9+v*2]=e->meshSt[2*v+1];}
  bool ok=true;for(float f:data)ok=ok&&std::isfinite(f);const unsigned char*mask=e->mask>=0?side_mirrors::kMasks[e->mask]:nullptr;
  const bool masked=mask&&nlSetSideMask&&nlSetSideMask(k,mask,U32(sizeof side_mirrors::kMasks[0]))==nfs5_live::Ok; // the black glass the image goes on
  if(ok&&nlSetSideMirror(k,data,U32(e->outlineCount)|U32(meshCount)<<8|U32(masked)<<16)==nfs5_live::Ok)sideWorldValid[k]=true;}}
static DWORD WINAPI initialize(void*){wchar_t exe[MAX_PATH]{};if(!GetModuleFileNameW(nullptr,exe,MAX_PATH))return 0;
 if(vrdiag::labPathAllowed(exe)&&vrdiag::imageAllowed()&&vrdiag::imageHashAllowed(exe)){installShowcaseGuard();installPreloadWait();} // game bugs: also in the flat game (no preview.enabled)
 if(!indexed_lab::imageMatches())return 0;std::swprintf(Root,MAX_PATH,L"%lsrun_%lu_%llu\\",RunBase,GetCurrentProcessId(),(unsigned long long)GetTickCount64());CreateDirectoryW(RunBase,nullptr);CreateDirectoryW(Root,nullptr);for(unsigned n=0;n<1200;++n){Sleep(100);if(!indexed_lab::exists(Enable))return 0;HMODULE m=GetModuleHandleW(L"dx7z.dll");if(!m)continue;wchar_t path[MAX_PATH]{};GetModuleFileNameW(m,path,MAX_PATH);if(_wcsicmp(path,Driver)||!indexed_lab::rendererMatches(path))continue;auto flip=vrdiag::getFunction<Flip>(m,"_THRASH_pageflip@0");nlPresentation=vrdiag::getFunction<nfs5_live::PresentationFn>(m,"NL_PresentationDomain");nlLocate=vrdiag::getFunction<nfs5_live::LocateOwnerFn>(m,"NL_LocateOwner");nlRecenter=vrdiag::getFunction<nfs5_live::ActionFn>(m,"NL_Recenter");nlStopXR=vrdiag::getFunction<nfs5_live::ActionFn>(m,"NL_StopXR");nlSnapshot=vrdiag::getFunction<nfs5_live::ActionFn>(m,"NL_RequestSnapshot");nlConfigure=vrdiag::getFunction<ConfigFn>(m,"NL_Configure");nlBegin=vrdiag::getFunction<OwnerFn>(m,"NL_BeginOwner");nlBind=vrdiag::getFunction<OwnerFn>(m,"NL_BindOwner");nlAppend=vrdiag::getFunction<AppendFn>(m,"NL_AppendNative");nlEnd=vrdiag::getFunction<OwnerFn>(m,"NL_EndOwner");nlAbort=vrdiag::getFunction<AbortFn>(m,"NL_AbortOwner");nlCounters=vrdiag::getFunction<CountFn>(m,"NL_Counters");if(!flip||!nlPresentation||!nlLocate||!nlRecenter||!nlStopXR||!nlSnapshot||!nlConfigure||!nlBegin||!nlBind||!nlAppend||!nlEnd||!nlAbort||!nlCounters||indexed_lab::word(indexed_lab::FlipSlot)!=reinterpret_cast<std::uintptr_t>(flip))continue;authorizedPid=GetCurrentProcessId();originalFlip=flip;wrapBackend();nlFlipStages=vrdiag::getFunction<FlipStagesFn>(m,"NL_LastFlipStages");nlSetTlCamera=vrdiag::getFunction<TlCameraFn>(m,"NL_SetTlCamera");nlCameraHead=vrdiag::getFunction<CameraHeadFn>(m,"NL_CameraHead");nlCameraCommit=vrdiag::getFunction<CameraCommitFn>(m,"NL_CameraCommit");nlCameraUsed=vrdiag::getFunction<CameraUsedFn>(m,"NL_CameraUsed");nlSetHudRacing=vrdiag::getFunction<CameraUsedFn>(m,"NL_SetHudRacing");nlSetHudObstacles=vrdiag::getFunction<HudObstaclesFn>(m,"NL_SetHudObstacles");nlMirrorNeed=vrdiag::getFunction<MirrorNeedFn>(m,"NL_MirrorNeed");nlSetTest=vrdiag::getFunction<SetTestFn>(m,"NL_SetTest");nlSetSunRect=vrdiag::getFunction<SunRectFn>(m,"NL_SetSunRect");nlSetPreviewHead=vrdiag::getFunction<PreviewHeadFn>(m,"NL_SetPreviewHead");nlXrBegin=vrdiag::getFunction<XrBeginFn>(m,"NL_XrBegin");nlSetMirrorQuad=vrdiag::getFunction<MirrorQuadFn>(m,"NL_SetMirrorQuad");nlSetMirrorHold=vrdiag::getFunction<HoldGlassFn>(m,"NL_SetMirrorHold");nlSetDashDials=vrdiag::getFunction<DashDialsFn>(m,"NL_SetDashDials");nlSetMirrorShape=vrdiag::getFunction<HoldGlassFn>(m,"NL_SetMirrorShape");nlSetSideMirror=vrdiag::getFunction<SideMirrorFn>(m,"NL_SetSideMirror");nlSetSideMask=vrdiag::getFunction<SideMaskFn>(m,"NL_SetSideMask");nlController=vrdiag::getFunction<ControllerFn>(m,"NL_Controller");nlSetMirrorRect=vrdiag::getFunction<MirrorRectFn>(m,"NL_SetMirrorRect");nlSetMirrorCamera=vrdiag::getFunction<MirrorRectFn>(m,"NL_SetMirrorCamera");nlSetEnvCapture=vrdiag::getFunction<MirrorRectFn>(m,"NL_SetEnvCapture");if(indexed_lab::swapSlot(indexed_lab::FlipSlot,reinterpret_cast<void*>(flip),reinterpret_cast<void*>(hookFlip)))return 0;}return 0;}
static void setPaths(){vrdiag::gameFile(RunBase,L"VRLogs\\");vrdiag::gameFile(Enable,L"preview.enabled");vrdiag::gameFile(Arm,L"preview.arm");vrdiag::gameFile(Ini,L"NFS5VRPreview.ini");vrdiag::gameFile(Driver,L"Drivers\\dx7\\dx7z.dll");}
// A crash (an exception nobody handles) leaves a minidump, crash_<pid>.dmp in the run's log folder: Windows keeps none
// for the game (the race-to-menu crash in ntdll at 0x65c15, 2026-10-31). Stack, registers and the memory they point at.
static LPTOP_LEVEL_EXCEPTION_FILTER previousCrashFilter=nullptr;
static LONG WINAPI crashDump(EXCEPTION_POINTERS*e){static volatile LONG once=0;if(InterlockedExchange(&once,1)==0){
 using DumpFn=BOOL(WINAPI*)(HANDLE,DWORD,HANDLE,int,void*,void*,void*);struct ExceptionInfo{DWORD thread;EXCEPTION_POINTERS*pointers;BOOL client;};
 if(HMODULE dbg=LoadLibraryW(L"dbghelp.dll"))if(auto dump=reinterpret_cast<DumpFn>(reinterpret_cast<void*>(GetProcAddress(dbg,"MiniDumpWriteDump")))){
  wchar_t path[MAX_PATH];std::swprintf(path,MAX_PATH,L"%lscrash_%lu.dmp",Root[0]?Root:RunBase,GetCurrentProcessId());
  HANDLE f=CreateFileW(path,GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
  if(f!=INVALID_HANDLE_VALUE){ExceptionInfo info{GetCurrentThreadId(),e,FALSE};dump(GetCurrentProcess(),GetCurrentProcessId(),f,0x10|0x40|0x1000,&info,nullptr,nullptr);CloseHandle(f);}}} // scan, indirect memory, thread info
 return previousCrashFilter?previousCrashFilter(e):EXCEPTION_CONTINUE_SEARCH;}
BOOL WINAPI DllMain(HINSTANCE m,DWORD why,LPVOID){if(why==DLL_PROCESS_ATTACH){previousCrashFilter=SetUnhandledExceptionFilter(crashDump);DisableThreadLibraryCalls(m);setPaths();wchar_t path[MAX_PATH]{};if(GetModuleFileNameW(nullptr,path,MAX_PATH)&&vrdiag::labPathAllowed(path)){
  /* Input fixes (device names, wheel spring, VR controllers hidden from the game's joysticks, [Diag] DInputTrace=1 log): before the game creates DirectInput, also in the flat game */
  {wchar_t trace[MAX_PATH];const bool on=GetPrivateProfileIntW(L"Diag",L"DInputTrace",0,vrdiag::gamePaths().ini)!=0||GetPrivateProfileIntW(L"Diag",L"DInputTrace",0,Ini)!=0;wchar_t value[32]{};float spring=GetEnvironmentVariableW(L"NFS5_SPRING_SCALE",value,32)?float(_wtof(value)):profileFloat(L"WheelSpring",1.f,.5f,4.f); /* the launcher's original start: 1 */
   dinput_fix::install(on?vrdiag::gameFile(trace,L"dinput_trace.txt"):nullptr,spring);}
  installInput();HANDLE t=CreateThread(nullptr,0,initialize,nullptr,0,nullptr);if(t)CloseHandle(t);}}return TRUE;}
