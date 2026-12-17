#pragma once
#include <windows.h>
namespace nfs5_live {
enum class Retirement { Complete, DeviceLost, Deferred };
// A timeout or an arbitrary query error is never evidence that swapchain use
// has ended. A removed device has stopped executing its submitted commands.
inline Retirement retirement(HRESULT query, HRESULT removedReason) noexcept {
    if (query == S_OK) return Retirement::Complete;
    if (FAILED(removedReason)) return Retirement::DeviceLost;
    return Retirement::Deferred;
}
}
