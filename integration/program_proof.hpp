#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
#include "../producer/live_source.hpp"
#pragma pack(push,4)
struct SourceProgramProof {
 std::uint32_t version=1,bytes=sizeof(SourceProgramProof);std::uint64_t session=0,owner=0;
 nfs5_live_source::Entry entry{};nfs5_live_source::Program program{};nfs5_live_source::Workspace work{};
};
#pragma pack(pop)
