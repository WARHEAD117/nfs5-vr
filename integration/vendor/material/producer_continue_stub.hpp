// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstdint>
#include <cstring>
namespace nfs5_producer_continue {
using U32=std::uint32_t;
// Experimental scoped continuation of an otherwise all-center-clipped pool.
// The original pool transform has completed before this site. Continue at the
// original indexed scatter/mask path; preserve clip flags, counts and normal
// dependencies. Original primitive clipping and zero-count material guards
// still decide all raster output. Never return a fabricated next-node pointer.
inline constexpr U32 Patch=0x4494ee,Continue=0x449507,Reject=0x4494f9;
inline constexpr unsigned char Original[6]{0x8b,0x81,0xe4,0x17,0x01,0x00};
struct Targets {
 U32 stub=0,enabledWord=0,counterWord=0,ownerThreadValue=0;
 U32 expectedContextWord=0,expectedNodeWord=0,expectedProgramWord=0;
 U32 continuation=Continue,reject=Reject;
};
struct Bytes {std::array<unsigned char,192>value{};U32 size=0;};
inline bool emit(const Targets&t,Bytes&out)noexcept {
 if(!t.stub||!t.enabledWord||!t.counterWord||!t.ownerThreadValue||!t.expectedContextWord||!t.expectedNodeWord||!t.expectedProgramWord||!t.continuation||!t.reject)return false;
 Bytes b;bool good=true;const auto byte=[&](unsigned v){if(b.size==b.value.size()){good=false;return;}b.value[b.size++]=static_cast<unsigned char>(v);};
 const auto word=[&](U32 v){for(unsigned i=0;i<4;++i)byte(v>>(8*i));};
 const auto jump=[&](U32 target){byte(0xe9);word(target-(t.stub+b.size+4));};
 std::array<U32,6> failures{};unsigned count=0;const auto fail=[&](){byte(0x0f);byte(0x85);failures[count++]=b.size;word(0);};
 for(auto v:Original)byte(v);byte(0xf6);byte(0xc4);byte(2); // original MOV + TEST AH,2
 byte(0x0f);byte(0x84);word(t.continuation-(t.stub+b.size+4)); // original flag-clear path
 byte(0x9c);byte(0x50); // preserve TEST flags and actual EAX
 byte(0x83);byte(0x3d);word(t.enabledWord);byte(1);fail();
 byte(0x64);byte(0xa1);word(0x24);byte(0x3d);word(t.ownerThreadValue);fail();
 byte(0x3b);byte(0x0d);word(t.expectedContextWord);fail();
 byte(0x8b);byte(0x45);byte(0xf4); // exact original producer local at [EBP-C]
 byte(0x3b);byte(0x05);word(t.expectedNodeWord);fail();
 byte(0x8b);byte(0x40);byte(0x20); // producer node.program
 byte(0x3b);byte(0x05);word(t.expectedProgramWord);fail();
 byte(0xff);byte(0x05);word(t.counterWord); // caller-owned diagnostic only
 byte(0x58);byte(0x9d);jump(t.continuation);
 const auto failure=t.stub+b.size;byte(0x58);byte(0x9d);jump(t.reject);
 for(unsigned i=0;i<count;++i){const auto at=failures[i],rel=failure-(t.stub+at+4);std::memcpy(b.value.data()+at,&rel,4);}
 if(!good)return false;out=b;return true;
}
inline std::array<unsigned char,5> patch(U32 stub)noexcept {std::array<unsigned char,5>b{0xe9};const auto rel=stub-(Patch+5);std::memcpy(b.data()+1,&rel,4);return b;}
} // namespace nfs5_producer_continue
