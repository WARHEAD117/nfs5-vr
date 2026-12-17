// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstdint>
#include <cstring>
namespace nfs5_zero_material {
// NEW, EXPLICIT EXPERIMENTAL BEHAVIOR: on an otherwise-original zero-primitive
// exit, run the original descriptor/texture preparation once, then take the
// original exit. Never fabricates a primitive, calls a getter, or enters raster.
// The caller owns reversible exact-byte patching, owner/scope gate lifetime,
// saved-FPU-safe observation thunks, and restoration. This header does not
// read/write the game or allocate/execute memory.
using U32=std::uint32_t;
enum class ContextRegister:U32 {Ebx=3,Ecx=1};
struct Site {
 U32 topology=0,countBits=0,patch=0,nonzero=0,exit=0,call=0;
 ContextRegister context=ContextRegister::Ebx;
 bool replayCountMov=false,restoreEcxFromEbp=false,requireEdiZero=false;
 unsigned char original[6]{};
 unsigned char prefix[24]{};U32 prefixBytes=0,managerOperand=0;
};
// 53F620 topology dispatch: 1->540CE0,2->5483C0,3->543AE0,4->545AD0.
// countBits16 uses ctx+1180A;32 uses ctx+10C04. Five-byte JMP patches leave
// the sixth original byte unreachable; nonzero jumps after the entire original
// six-byte branch. One 2-byte branch needs the preceding six-byte count MOV
// relocated instead (topology2/count32); its TEST/JZ are skipped in the stub.
inline constexpr Site Sites[]{
 {1,16,0x54174f,0x541755,0x54230a,0x541764,ContextRegister::Ebx,false,false,false,{0x0f,0x84,0xb5,0x0b,0,0},{0xa1,0x0c,0xed,0x69,0,0x8b,0x53,0x1c,0x33,0xf6,0x8b,0x48,4,0x56,0x52},15,1},
 {1,32,0x54226b,0x542271,0x54230a,0x542281,ContextRegister::Ebx,false,false,false,{0x0f,0x84,0x99,0,0,0},{0x8b,0x0d,0x0c,0xed,0x69,0,0x8b,0x43,0x1c,0x33,0xff,0x8b,0x49,4,0x57,0x50},16,2},
 {2,16,0x548a61,0x548a67,0x549203,0x548a77,ContextRegister::Ebx,false,false,false,{0x0f,0x84,0x9c,7,0,0},{0x8b,0x0d,0x0c,0xed,0x69,0,0x8b,0x43,0x1c,0x33,0xff,0x8b,0x49,4,0x57,0x50},16,2},
 {2,32,0x54917a,0x549184,0x549203,0x549194,ContextRegister::Ebx,true,false,false,{0x8b,0x83,4,0x0c,1,0},{0x8b,0x0d,0x0c,0xed,0x69,0,0x8b,0x43,0x1c,0x33,0xff,0x8b,0x49,4,0x57,0x50},16,2},
 {3,16,0x5441e6,0x5441ec,0x544a00,0x5441fa,ContextRegister::Ebx,false,false,true,{0x0f,0x84,0x14,8,0,0},{0x8b,0x0d,0x0c,0xed,0x69,0,0x8b,0x43,0x1c,0x57,0x50,0x8b,0x49,4},14,2},
 {3,32,0x54496c,0x544972,0x544a00,0x544980,ContextRegister::Ebx,false,false,true,{0x0f,0x84,0x8e,0,0,0},{0x8b,0x0d,0x0c,0xed,0x69,0,0x8b,0x43,0x1c,0x57,0x50,0x8b,0x49,4},14,2},
 {4,16,0x5463dd,0x5463e3,0x546e34,0x5463f6,ContextRegister::Ecx,false,true,false,{0x0f,0x84,0x51,0x0a,0,0},{0x8b,0x75,0xd0,0x8b,0x15,0x0c,0xed,0x69,0,0x33,0xdb,0x8b,0x4e,0x1c,0x53,0x51,0x8b,0x4a,4},19,5},
 {4,32,0x546d84,0x546d8a,0x546e34,0x546d9d,ContextRegister::Ecx,false,true,false,{0x0f,0x84,0xaa,0,0,0},{0x8b,0x75,0xd0,0x8b,0x0d,0x0c,0xed,0x69,0,0x33,0xdb,0x8b,0x46,0x1c,0x8b,0x49,4,0x53,0x50},19,5},
};
struct Targets {
 U32 stub=0,warmEnabledWord=0,materialCall=0;
 // Defaults are original engine addresses. Override only for a standalone
 // synthetic fixture, never to substitute another engine resource/context.
 U32 nonzero=0,exit=0,managerGlobal=0x69ed0c;
 // Mandatory: scoped caller-owned diagnostic counter and physical owner gate.
 U32 counterWord=0,ownerThreadValue=0,expectedContextWord=0;
};
struct Bytes {std::array<unsigned char,160>value{};U32 size=0,callOffset=0;};
inline bool emit(const Site&s,const Targets&t,Bytes&out)noexcept{
 if(s.topology<1||s.topology>4||(s.countBits!=16&&s.countBits!=32)||!t.stub||!t.warmEnabledWord||!t.materialCall||!t.counterWord||!t.ownerThreadValue||!t.expectedContextWord||s.prefixBytes>24||s.managerOperand+4>s.prefixBytes)return false;
 Bytes b;bool good=true;const auto one=[&](unsigned v){if(b.size==b.value.size()){good=false;return;}b.value[b.size++]=static_cast<unsigned char>(v);};
 const auto word=[&](U32 v){for(unsigned n=0;n<4;++n)one(v>>(8*n));};
 const auto jcc=[&](U32 target){one(0x0f);one(0x85);const auto next=t.stub+b.size+4;word(target-next);};
 std::array<U32,5>failureRel{};unsigned failureCount=0;
 const auto fail=[&](){one(0x0f);one(0x85);failureRel[failureCount++]=b.size;word(0);};
 const U32 fall=t.nonzero?t.nonzero:s.nonzero,exit=t.exit?t.exit:s.exit;
 if(s.replayCountMov){for(auto v:s.original)one(v);one(0x85);one(0xc0);} // MOV EAX,[EBX+10C04]; TEST EAX,EAX
 jcc(fall); // Preserve original nonzero path; no descriptor side effects.
 one(0x9c);one(0x50); // PUSHFD/PUSH EAX: guard preserves original flags/EAX.
 one(0x83);one(0x3d);word(t.warmEnabledWord);one(1);fail();
 one(0x64);one(0xa1);word(0x24); // x86 TEB ClientId.UniqueThread, no function.
 one(0x3d);word(t.ownerThreadValue);fail();
 one(0x3b);one(s.context==ContextRegister::Ebx?0x1d:0x0d);word(t.expectedContextWord);fail();
 if(s.requireEdiZero){one(0x85);one(0xff);fail();}
 if(s.countBits==16){one(0x66);}one(0x83);one(s.context==ContextRegister::Ebx?0xbb:0xb9);word(s.countBits==16?0x1180a:0x10c04);one(0);fail();
 one(0xff);one(0x05);word(t.counterWord); // Only a diagnostic word is written.
 one(0x58);one(0x9d); // POP EAX/POPFD before exact original argument prefix.
 const auto prefix=b.size;for(unsigned n=0;n<s.prefixBytes;++n)one(s.prefix[n]);std::memcpy(b.value.data()+prefix+s.managerOperand,&t.managerGlobal,4);
 b.callOffset=b.size;one(0xe8);word(t.materialCall-(t.stub+b.size+4));
 // Topology4's original zero epilogue reads ECX=context, whereas original
 // 536240 restores ECX=descriptorManager. Reload the proven original frame
 // local before taking that epilogue. Other epilogues use callee-saved EBX.
 if(s.restoreEcxFromEbp){one(0x8b);one(0x4d);one(0xd0);}
 one(0xe9);word(exit-(t.stub+b.size+4));
 const auto failure=t.stub+b.size;one(0x58);one(0x9d);one(0xe9);word(exit-(t.stub+b.size+4));
 for(unsigned i=0;i<failureCount;++i){const auto at=failureRel[i],rel=failure-(t.stub+at+4);std::memcpy(b.value.data()+at,&rel,4);}
 if(!good)return false;out=b;return true;
}
inline std::array<unsigned char,5> patch(U32 site,U32 stub)noexcept{std::array<unsigned char,5>out{0xe9};const auto rel=stub-(site+5);std::memcpy(out.data()+1,&rel,4);return out;}
} // namespace nfs5_zero_material
