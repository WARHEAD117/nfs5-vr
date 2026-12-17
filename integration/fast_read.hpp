// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// In-process guarded copy replacing ReadProcessMemory(GetCurrentProcess()).
// A fault inside the copy routine is turned into a failed read by a vectored
// handler that only claims exceptions whose EIP lies inside that routine, so a
// stale or unmapped source still fails closed instead of crashing the game.
// A touched PAGE_GUARD page is re-armed before failing, matching RPM, which
// leaves guard pages intact.
#include <cstddef>
#include <cstdint>

namespace fast_read {
// 0 = legacy ReadProcessMemory, 1 = guarded direct copy.
inline volatile long enabled = 0;
inline std::uint64_t calls = 0, bytes = 0;
bool install() noexcept;   // idempotent; false if the handler could not be added
long faults() noexcept;
bool copy(void *to, std::uint32_t address, std::size_t n) noexcept;
}
