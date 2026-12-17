// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include <cstdio>
#include <cstring>
#include "fast_read.hpp"

// int __cdecl nl_guarded_copy(void *to, const void *from, size_t n): 1 on success,
// 0 when the vectored handler redirected a fault in [fault_begin, fault_end).
extern "C" int __cdecl nl_guarded_copy(void *, const void *, std::size_t);
extern "C" char nl_guarded_copy_fault_begin[], nl_guarded_copy_fault_end[], nl_guarded_copy_fail[];
__asm__(
    ".text\n"
    ".globl _nl_guarded_copy\n"
    "_nl_guarded_copy:\n"
    "  pushl %esi\n"
    "  pushl %edi\n"
    "  movl 12(%esp), %edi\n"
    "  movl 16(%esp), %esi\n"
    "  movl 20(%esp), %ecx\n"
    "  cld\n"
    ".globl _nl_guarded_copy_fault_begin\n"
    "_nl_guarded_copy_fault_begin:\n"
    "  rep movsb\n"
    ".globl _nl_guarded_copy_fault_end\n"
    "_nl_guarded_copy_fault_end:\n"
    "  movl $1, %eax\n"
    "  popl %edi\n"
    "  popl %esi\n"
    "  ret\n"
    ".globl _nl_guarded_copy_fail\n"
    "_nl_guarded_copy_fail:\n"
    "  xorl %eax, %eax\n"
    "  popl %edi\n"
    "  popl %esi\n"
    "  ret\n");

namespace fast_read {
namespace {
volatile long faultCount = 0;
PVOID handler = nullptr;

void rearmGuard(std::uintptr_t address) noexcept {
    MEMORY_BASIC_INFORMATION m{};
    if (!VirtualQuery(reinterpret_cast<void *>(address), &m, sizeof(m)) || m.State != MEM_COMMIT) return;
    DWORD old = 0;
    VirtualProtect(reinterpret_cast<void *>(address & ~std::uintptr_t(0xfff)), 1, m.Protect | PAGE_GUARD, &old);
}

// Tests (environment NFS5_FAULT_LOG=<file>): the first access violations of the process that are not a guarded copy's,
// with the modules on the stack. Also those at the very end, when the crash filter's dump no longer works.
HANDLE faultLog = INVALID_HANDLE_VALUE;

void place(char *to, std::size_t size, std::uintptr_t address) noexcept {
    MEMORY_BASIC_INFORMATION m{};
    char path[MAX_PATH]{};
    const bool known = VirtualQuery(reinterpret_cast<void *>(address), &m, sizeof(m)) != 0;
    if (known && m.Type == MEM_IMAGE) K32GetMappedFileNameA(GetCurrentProcess(), reinterpret_cast<void *>(address), path, MAX_PATH);
    const char *name = std::strrchr(path, '\\');
    std::snprintf(to, size, "%08lX %s+%lX", static_cast<unsigned long>(address), path[0] ? (name ? name + 1 : path) : known && m.State == MEM_FREE ? "(nothing there)" : "(no module)",
        known && m.AllocationBase ? static_cast<unsigned long>(address - reinterpret_cast<std::uintptr_t>(m.AllocationBase)) : 0ul);
}

void logFault(const EXCEPTION_POINTERS *e) noexcept {
    static volatile long count = 0;
    if (InterlockedIncrement(&count) > 6) return;
    char line[512], at[320];
    DWORD done = 0;
    const auto write = [&](int n) { if (n > 0) WriteFile(faultLog, line, static_cast<DWORD>(n), &done, nullptr); };
    place(at, sizeof(at), e->ContextRecord->Eip);
    write(std::snprintf(line, sizeof(line), "access violation %lu at %s, address %08lX, thread %lu\r\n", static_cast<unsigned long>(e->ExceptionRecord->ExceptionInformation[0]), at,
        static_cast<unsigned long>(e->ExceptionRecord->ExceptionInformation[1]), static_cast<unsigned long>(GetCurrentThreadId())));
    const auto *stack = reinterpret_cast<const std::uint32_t *>(static_cast<std::uintptr_t>(e->ContextRecord->Esp));
    MEMORY_BASIC_INFORMATION m{};
    if (!VirtualQuery(stack, &m, sizeof(m)) || m.State != MEM_COMMIT) return;
    const auto *end = reinterpret_cast<const std::uint32_t *>(static_cast<const char *>(m.BaseAddress) + m.RegionSize);
    unsigned shown = 0;
    for (unsigned n = 0; n < 1024 && stack + n < end && shown < 24; ++n) {
        MEMORY_BASIC_INFORMATION c{};
        if (stack[n] < 0x10000 || !VirtualQuery(reinterpret_cast<void *>(static_cast<std::uintptr_t>(stack[n])), &c, sizeof(c)) || c.Type != MEM_IMAGE || !(c.Protect & 0xF0)) continue;
        place(at, sizeof(at), stack[n]);
        write(std::snprintf(line, sizeof(line), "    %s\r\n", at)), ++shown;
    }
}

LONG CALLBACK onException(EXCEPTION_POINTERS *e) {
    if (faultLog != INVALID_HANDLE_VALUE && e->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION &&
        (e->ContextRecord->Eip < reinterpret_cast<std::uintptr_t>(nl_guarded_copy_fault_begin) || e->ContextRecord->Eip >= reinterpret_cast<std::uintptr_t>(nl_guarded_copy_fault_end)))
        logFault(e);
    const auto eip = static_cast<std::uintptr_t>(e->ContextRecord->Eip);
    if (eip < reinterpret_cast<std::uintptr_t>(nl_guarded_copy_fault_begin) ||
        eip >= reinterpret_cast<std::uintptr_t>(nl_guarded_copy_fault_end))
        return EXCEPTION_CONTINUE_SEARCH;
    const DWORD code = e->ExceptionRecord->ExceptionCode;
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_IN_PAGE_ERROR && code != STATUS_GUARD_PAGE_VIOLATION)
        return EXCEPTION_CONTINUE_SEARCH;
    if (code == STATUS_GUARD_PAGE_VIOLATION && e->ExceptionRecord->NumberParameters >= 2)
        rearmGuard(e->ExceptionRecord->ExceptionInformation[1]);
    InterlockedIncrement(&faultCount);
    e->ContextRecord->Eip = static_cast<DWORD>(reinterpret_cast<std::uintptr_t>(nl_guarded_copy_fail));
    return EXCEPTION_CONTINUE_EXECUTION;
}
}

bool install() noexcept {
    if (!handler) {
        wchar_t path[MAX_PATH]{};
        if (GetEnvironmentVariableW(L"NFS5_FAULT_LOG", path, MAX_PATH)) faultLog = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        handler = AddVectoredExceptionHandler(1, onException);
    }
    return handler != nullptr;
}

long faults() noexcept { return faultCount; }

bool copy(void *to, std::uint32_t address, std::size_t n) noexcept {
    if (!address || n > 0xffffffffu - address) return false;
    return nl_guarded_copy(to, reinterpret_cast<const void *>(static_cast<std::uintptr_t>(address)), n) != 0;
}
}
