// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstddef>
#include <cstdint>
namespace visibility_patch {
constexpr unsigned MaxPatches=24,MaxThreads=128;
struct Range {std::uintptr_t begin=0;std::size_t bytes=0;};
struct Patch {std::uintptr_t address=0;unsigned char from[5]{},to[5]{};DWORD oldProtect=0;bool changed=false,protectedPage=false;};
enum class Status {Ok,Invalid,ThreadEnumeration,ThreadOpen,ThreadSuspend,ThreadContext,BusyInstruction,ThreadSetChanged,BytesMismatch,ProtectFailed,FlushFailed,RollbackFailed,ResumeFailed};
enum class ByteState {Uninspected,Original,Desired,MixedKnown,Unknown};
struct Api {BOOL(WINAPI*protect)(LPVOID,SIZE_T,DWORD,PDWORD)=VirtualProtect;BOOL(WINAPI*flush)(HANDLE,LPCVOID,SIZE_T)=FlushInstructionCache;DWORD(WINAPI*resume)(HANDLE)=ResumeThread;};
struct Result {Status status=Status::Invalid;ByteState byteState=ByteState::Uninspected;unsigned suspended=0,patched=0,desiredRemain=0,unresumedCount=0,unresumedIDs[MaxThreads]{};bool rolledBack=false,threadsResumed=false;};
inline bool requiresFailFast(const Result&r){return r.status==Status::RollbackFailed||r.status==Status::ResumeFailed;}
// Call only at the known owner pageflip boundary with observer.depth==0.
// No allocation or CRT I/O occurs between suspend and resume. Other in-process
// threads must not be created by an external injector during this transaction.
Result apply(Patch*patches,unsigned count,const Range*ranges,unsigned rangeCount,const Api&api={});
} // namespace visibility_patch
