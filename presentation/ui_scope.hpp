#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
// Read-only natural 53F1B0 entry classification. This authenticates a narrow
// 59F1D0 screen-helper family; it does not authorize world/native geometry.
#include <cstddef>
#include <cstdint>
#include <cstring>
namespace nfs5_presentation {
using U32=std::uint32_t;using U64=std::uint64_t;
using Read=bool(*)(void*,U32,void*,std::size_t);
enum Domain:U32 {None=0,Hud=1};
enum class Failure:U32 {None,Request,Caller,ReadFailed,Wrapper,Arguments,Changed};
struct Request {
 U64 scopeSerial=0;U32 phase=0,thread=0,naturalReturn=0,programECX=0;
 U32 argsTable=0,argsTopology=0,argsCount=0,outerReturn=0,outerTopology=0,outerCount=0;
};
struct Witness {U32 version=1,complete=0,coherent=0,domain=None;Failure failure=Failure::None;Request request{};U32 wrapperSlot=0,wrapperPointer=0,wrapperWords[19]{};};
inline bool screenCaller(U32 ret)noexcept{
 // 465E40..466154 are the float4(W=1) simple screen primitives constructed
 // through 465DF0→59F070. 41A330 batches the same screen/text wrapper.
 switch(ret){case 0x465eb6:case 0x465f4a:case 0x465fd6:case 0x466049:case 0x466092:case 0x4660f8:case 0x466154:case 0x41a38c:case 0x41a406:return true;default:return false;}
}
inline U32 screenCallerSlot(U32 ret)noexcept{return ret==0x41a38c||ret==0x41a406?0x60c7e8:screenCaller(ret)?0x62810c:0;}
inline bool at(Read read,void*u,U32 p,void*out,std::size_t bytes)noexcept{return read&&p>=0x10000&&bytes&&std::uint64_t(p)+bytes<=0x100000000ull&&read(u,p,out,bytes);}
inline bool observeOnce(Read read,void*u,const Request&r,Witness&out)noexcept{
 Witness s{};s.request=r;auto fail=[&](Failure f){s.failure=f;out=s;return false;};
 if(!r.scopeSerial||!r.thread||r.phase==2||r.phase>3||r.naturalReturn!=0x59f20d||r.programECX<0x10000||r.programECX>UINT32_MAX-0x4c)return fail(Failure::Request);
 if(!screenCaller(r.outerReturn))return fail(Failure::Caller);
 s.wrapperSlot=screenCallerSlot(r.outerReturn);if(!at(read,u,s.wrapperSlot,&s.wrapperPointer,4))return fail(Failure::ReadFailed);if(s.wrapperPointer!=r.programECX)return fail(Failure::Wrapper);
 if(r.argsTable!=r.programECX+0x24||r.argsTopology!=r.outerTopology||r.argsCount!=r.outerCount||
    r.argsTopology<2||r.argsTopology>4||!r.argsCount||r.argsCount>16384)return fail(Failure::Arguments);
 if(!at(read,u,r.programECX,s.wrapperWords,sizeof(s.wrapperWords)))return fail(Failure::ReadFailed);
 const auto*w=s.wrapperWords;
 if(w[0]!=0x5b3c94||w[9]!=r.argsCount*16||w[11]!=r.argsCount*4||w[13]!=r.argsCount*8||w[15]!=84||w[17]!=24||w[18]!=r.programECX+0x0c||w[10]<0x10000||w[12]<0x10000||w[14]<0x10000||(w[16]&&w[16]<0x10000))return fail(Failure::Wrapper);
 // Counts are checked against exact helper topology where fixed by the call.
 if((r.outerReturn==0x465eb6||r.outerReturn==0x466092)&&(r.argsTopology!=2||r.argsCount!=2))return fail(Failure::Arguments);
 if((r.outerReturn==0x465f4a||r.outerReturn==0x4660f8)&&(r.argsTopology!=4||r.argsCount!=4))return fail(Failure::Arguments);
 if((r.outerReturn==0x465fd6||r.outerReturn==0x466154)&&(r.argsTopology!=3||r.argsCount!=3))return fail(Failure::Arguments);
 if((r.outerReturn==0x41a38c||r.outerReturn==0x41a406)&&(r.argsTopology!=4||(r.argsCount&3)))return fail(Failure::Arguments);
 if(r.outerReturn==0x466049&&r.argsTopology!=2)return fail(Failure::Arguments);
 s.complete=1;s.domain=Hud;out=s;return true;
}
inline bool observe(Read read,void*u,const Request&r,Witness&out)noexcept{
 Witness a{},b{};if(!observeOnce(read,u,r,a)){out=a;return false;}if(!observeOnce(read,u,r,b)){out=b;return false;}
 if(a.wrapperSlot!=b.wrapperSlot||a.wrapperPointer!=b.wrapperPointer||std::memcmp(a.wrapperWords,b.wrapperWords,sizeof a.wrapperWords)){out=a;out.complete=0;out.domain=None;out.failure=Failure::Changed;return false;}a.coherent=1;out=a;return true;
}
inline bool refresh(Read read,void*u,const Witness&before,Witness&after)noexcept{
 after={};
 if(!before.complete||!before.coherent||before.domain!=Hud||!observe(read,u,before.request,after))return false;
 if(before.wrapperSlot!=after.wrapperSlot||before.wrapperPointer!=after.wrapperPointer||std::memcmp(before.wrapperWords,after.wrapperWords,sizeof before.wrapperWords)){after.complete=after.coherent=0;after.domain=None;after.failure=Failure::Changed;return false;}return true;
}
// Root brackets the actual original program call, restores its parent domain
// on every normal/failed exit, and discards a partially assembled TL triple on
// a scope change. 468433 stays None: sky/weather wrappers are generic world
// submissions until their own source transform and material are certified.
}
