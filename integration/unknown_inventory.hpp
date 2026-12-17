#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
// Bounded call metadata for unsupported MAIN draws; never fabricates geometry.
#include <cstdint>
#include "../backend/include/live_protocol.hpp"
#pragma pack(push,4)
struct UnknownDraw {
 nfs5_live::Identity owner{};std::uint64_t draw=0;
 std::uint32_t tag=0,node=0,returnAddress=0,naturalProgramReturn=0;
 std::uint32_t program=0,argumentTable=0,topology=0,inputCount=0;
 std::uint32_t certified=0,programValid=0,programFailure=0,sourceValid=0,sourceFailure=0;
 std::uint32_t prepared=0,cameraStable=0,backendBound=0,linkFlags=0;
};
struct UnknownHeader {char magic[8]{'N','F','S','U','N','K','0','1'};std::uint32_t version=1,bytes=sizeof(UnknownHeader),recordBytes=sizeof(UnknownDraw),records=0,overflow=0,pid=0;std::uint64_t session=0;};
#pragma pack(pop)
