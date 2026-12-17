#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
// Fixed pointer-free x86/x64 ABI. Payload addresses are borrowed only for the
// synchronous Append call; the backend copies bytes and clones texture generations.
#include <cstdint>
#include <type_traits>
namespace nfs5_live {
inline constexpr std::uint32_t Version=1,MaxVertices=252,MaxIndices=756,MaxCommands=1024,MaxOwners=2;
enum Status:std::uint32_t {Ok=1,Disabled=2,BadAbi=3,WrongThread=4,WrongOwner=5,Busy=6,Unknown=7,Budget=8,Device=9,Invalid=10,NotReady=11};
enum OwnerKnown:std::uint32_t {CameraKnown=1,QueryKnown=2,EpochKnown=4,Closed=8,Partial=16,Diagnostic=32,XRLocated=64};
enum Mode:std::uint32_t {ModeDiagnostic=0,ModePreviewXR=1,ModePreviewDesktop=2};
enum XRProofFlags:std::uint32_t {FrameBegun=1,ShouldRender=2,OrientationValid=4,PositionValid=8,Focused=16};
enum EffectProof:std::uint32_t {NoEffects=0,Mode2AA0AF0MaterialOnly=1};
enum Normalization:std::uint32_t {TriangleList=1,StripPartialEven012Odd210=2,StripDirectEven012Odd102=3};
#pragma pack(push,4)
struct Identity {
 std::uint64_t session=0,ownerSerial=0;
 std::uint32_t gameFrame=0,thread=0,phase=0,context=0,eagl=0,view=0,matrixA=0,query=0,epoch=0;
};
struct Eye {float eyeFromSource[16]{},clipFromEye[16]{};float nearZ=0,farZ=0;};
struct XRFrameProof {std::uint64_t frameSerial=0;std::int64_t predictedDisplayTime=0;std::uint64_t spaceGeneration=0;std::uint32_t flags=0,reserved=0;};
struct Owner {
 std::uint32_t version=Version,bytes=sizeof(Owner),known=0,reserved=0;
 Identity identity{};std::uint32_t rawA[16]{};Eye eyes[2]{};
 std::uint64_t rigSerial=0;std::uint32_t rigSource=0,physicalScaleKnown=0;float worldUnitsPerMeter=0;std::uint32_t unknownCommands=0;
 XRFrameProof xr{};
};
struct Vertex36 {float xyz[3]{};std::uint32_t diffuseARGB=0,specularARGB=0;float uv0[2]{},uv1[2]{};};
struct Command {
 std::uint32_t version=Version,bytes=sizeof(Command);Identity owner{};
 std::uint64_t programSerial=0,producerSerial=0,drawEvidence=0,tableProofId=0,queueSerial=0;
 std::uint32_t object=0,item=0,program=0,argumentTable=0,producerNode=0,attributeNode=0,passOrdinal=0;
 std::uint32_t vertexCount=0,indexCount=0,knownAttributes=0,rawEffects=0,effectProof=0,normalization=0,primitiveSize=3;
 std::uint64_t verticesAddress=0,indicesAddress=0;
 std::uint32_t rawA[16]{},rawB[16]{},rawProjection[16]{},viewport[4]{};
 std::uint32_t sourceNearBits=0,sourceFarBits=0,depthScaleBits=0,depthOffsetBits=0,engineBiasBits=0;
};
struct Config {
 std::uint32_t version=Version,bytes=sizeof(Config),enabled=0,width=768,height=576,samples=4,maxRenderedOwners=3,maxCommands=MaxCommands;
 std::uint64_t session=0;std::uint16_t outputDirectory[260]{};
 std::uint32_t mode=ModeDiagnostic;float positionUnitsPerMeter=1,eyeNear=.05f,eyeFar=3000,renderScale=.75f;
 float hudWidthMeters=2,hudDistanceMeters=1.5f;
};
struct Counters {
 std::uint32_t version=Version,bytes=sizeof(Counters),status=Disabled,reserved=0;
 std::uint64_t begun=0,bound=0,appended=0,ended=0,rendered=0,rejected=0,overflow=0,renderFailed=0,restored=0;
 std::uint64_t lastOwner=0,lastFlip=0,textureClones=0,lastCommands=0;
 std::uint64_t xrWaited=0,xrBegun=0,xrLocated=0,xrSubmitted=0,xrSkipped=0,xrErrors=0;
 std::int32_t xrLastResult=0;std::uint32_t xrSessionState=0;
 std::uint64_t hudDomainCalls=0,hudTriangles=0,hudFrames=0,hudRejected=0;
};
#pragma pack(pop)
static_assert(sizeof(Vertex36)==36&&std::is_trivially_copyable_v<Command>);
using ConfigureFn=std::uint32_t(__stdcall*)(const Config*,std::uint32_t);
using OwnerFn=std::uint32_t(__stdcall*)(const Owner*,std::uint32_t);
using AppendFn=std::uint32_t(__stdcall*)(const Command*,std::uint32_t);
using AbortFn=std::uint32_t(__stdcall*)(std::uint64_t,std::uint64_t);
using CountersFn=std::uint32_t(__stdcall*)(Counters*,std::uint32_t);
using LocateOwnerFn=std::uint32_t(__stdcall*)(Owner*,std::uint32_t);
using ActionFn=std::uint32_t(__stdcall*)();
// domain0=normal; domain1=certified 2D HUD; domain2 invalidates the matching
// current HUD scope for this Flip and blocks recapture until the next Flip.
using PresentationFn=std::uint32_t(__stdcall*)(std::uint32_t,std::uint64_t);
static_assert(sizeof(Command)==400&&sizeof(XRFrameProof)==32&&sizeof(Owner)==460&&sizeof(Config)==588);
// NL_LocateOwner fills XR-latched eyes/proof in a CameraKnown seed before
// original Main traversal. Never call again after Begin for the same owner.
// NL_Recenter queues yaw+translation recenter for the next frame only.
// NL_StopXR retires any begun frame with zero layers then shuts down XR.
// Exports NL_Configure, NL_BeginOwner, NL_BindOwner, NL_AppendNative,
// NL_EndOwner, NL_AbortOwner, NL_Counters. Main phase=1 only in this diagnostic.
// Begin needs CameraKnown; Bind/Append need query+epoch, End additionally Closed.
// Original engine calls/updates occur once; backend never invokes a getter.
}
