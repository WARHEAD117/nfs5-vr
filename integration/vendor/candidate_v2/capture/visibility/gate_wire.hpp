// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <cstddef>
namespace nfs5_gate {
// V1 sidecar belongs to the SAME capture as its integration witness. No cross-
// file timing joins. All integers are little-endian x86 values; no pointers
// below are followed by the offline consumer. Capture must be complete and
// hooks restored before publishing Header.complete=1.
enum class Kind:std::uint32_t {Query=1,NodeBounds=2,Tree=3,Sphere=4,Region=5,Submit=6};
enum Valid:std::uint32_t {Before=1,After=2,CameraBefore=4,CameraAfter=8,
 QueryRead=16,BoundsRead=32,SphereRead=64,TreeOutputs=128,EpochStable=256};
struct Site {std::uint32_t call,target,arguments;};
inline constexpr Site Sites[5]={{0x47fb6f,0x47f550,3},{0x47f42e,0x47c2c0,3},
 {0x47f491,0x47f310,6},{0x47f977,0x539480,2},{0x47f9a9,0x488b50,3}};
#pragma pack(push,4)
struct Header {
 char magic[8]{'N','F','S','G','A','T','0','1'};
 std::uint32_t version=1,bytes=sizeof(Header),recordBytes=0,pid=0,thread=0,
 records=0,complete=0,dropped=0;
 char exeSha[65]{},driverSha[65]{},sourceSha[65]{},witnessSha[65]{};
};
struct Event {
 std::uint64_t sequence=0,ownerPass=0,submitSerial=0;
 std::uint32_t kind=0,phase=0,frame=0,thread=0,view=0,eagl=0,matrix=0,
 query=0,epochBefore=0,epochAfter=0,node=0,object=0,item=0,
 objectVtable=0,objectFlags=0,valid=0,callReturn=0,returnEax=0,
 keep=0,fullyInside=0,argumentBits[6]{},sphereBits[4]{},boundsBits[6]{},
 queryBits[51]{};
};
#pragma pack(pop)
static_assert(sizeof(Header)==300 && sizeof(Event)==372);
inline constexpr std::uint32_t MainPhase=1,MirrorPhase=2,MaxEvents=16384;
// Normal entry saved registers use the prior ABI51 thunk layout. Query ECX;
// node-bound ECX=node; tree ESI=node ECX=query. Sphere ECX=EAGL ESI=object
// EDI&FFFF=item, args center*,radius. Region ESI/EDI same; args center*,query*,
// flag. Submit is emitted from existing 450DE0 observer with exact original
// return, its assigned submitSerial, ECX=object and stack item,distanceBits.
// Submit should carry active owner query and epoch. If owner/query/camera or
// center read fails, still emit the record with the corresponding bit clear.
// Region input sphereBits[3] MUST remain zero: radius has no region argument.
// CameraBefore/After mean full semantic SceneSnapshot same as owner including
// main/mirror type; only proven mutable generation counter may be ignored.
// EpochStable means [628C4C] before==after. Counter values alone never identify
// an object and never substitute for pass/thread/query/object/item agreement.
}
