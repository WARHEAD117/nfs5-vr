// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#include <cstring>
#include "vr_input.hpp"

namespace vr_input {
namespace {
using NumDevsFn = UINT(WINAPI *)();
using DevCapsFn = MMRESULT(WINAPI *)(UINT_PTR, LPJOYCAPSA, UINT);
using PosExFn = MMRESULT(WINAPI *)(UINT, LPJOYINFOEX);
NumDevsFn realNumDevs = nullptr;
DevCapsFn realDevCaps = nullptr;
PosExFn realPosEx = nullptr;
State state;
std::uint64_t answered = 0, numDevCalls = 0, capsCalls = 0, posCalls = 0;

DWORD axis(float v) { // -1..1 -> 0..65535
    if (!(v > -1)) v = -1;
    if (v > 1) v = 1;
    return static_cast<DWORD>((v + 1) * 32767.5f + .5f);
}
DWORD pedal(float v) { // 0..1 released..pressed -> 0..65535
    if (!(v > 0)) v = 0;
    if (v > 1) v = 1;
    return static_cast<DWORD>(v * 65535.f + .5f);
}

UINT WINAPI numDevs() {
    ++numDevCalls;
    const UINT real = realNumDevs ? realNumDevs() : 0;
    return state.active && real < 1 ? 1 : real;
}

MMRESULT WINAPI devCaps(UINT_PTR id, LPJOYCAPSA caps, UINT size) {
    ++capsCalls;
    if (!state.active || id != 0) return realDevCaps ? realDevCaps(id, caps, size) : JOYERR_UNPLUGGED;
    if (!caps || size < sizeof(JOYCAPSA)) return MMSYSERR_INVALPARAM;
    std::memset(caps, 0, sizeof(JOYCAPSA));
    caps->wMid = 0x1209;
    caps->wPid = 0x5652;
    std::strcpy(caps->szPname, "VR Controllers");
    caps->wXmax = caps->wYmax = caps->wZmax = caps->wRmax = caps->wUmax = caps->wVmax = 65535;
    caps->wNumButtons = 16;
    caps->wMaxButtons = 32;
    caps->wPeriodMin = 1;
    caps->wPeriodMax = 1000;
    caps->wCaps = JOYCAPS_HASZ | JOYCAPS_HASR | JOYCAPS_HASU | JOYCAPS_HASV;
    caps->wMaxAxes = caps->wNumAxes = 6;
    std::strcpy(caps->szRegKey, "DINPUT.DLL");
    return JOYERR_NOERROR;
}

MMRESULT WINAPI posEx(UINT id, LPJOYINFOEX info) {
    ++posCalls;
    if (!state.active || id != 0) return realPosEx ? realPosEx(id, info) : JOYERR_UNPLUGGED;
    if (!info || info->dwSize < sizeof(JOYINFOEX)) return MMSYSERR_INVALPARAM;
    const DWORD size = info->dwSize, flags = info->dwFlags;
    std::memset(info, 0, size);
    info->dwSize = size;
    info->dwFlags = flags;
    info->dwXpos = axis(state.steer);
    info->dwYpos = axis(state.leftY);
    info->dwZpos = pedal(state.throttle);
    info->dwRpos = pedal(state.brake);
    info->dwUpos = axis(state.lookX);
    info->dwVpos = axis(state.lookY);
    info->dwButtons = state.buttons;
    for (std::uint32_t b = state.buttons; b; b &= b - 1) ++info->dwButtonNumber;
    info->dwPOV = JOY_POVCENTERED;
    ++answered;
    return JOYERR_NOERROR;
}

// Redirect one import of `module` from `dll!name` to `replacement`; returns the original.
void *patchImport(HMODULE module, const char *dll, const char *name, void *replacement) {
    auto *base = reinterpret_cast<unsigned char *>(module);
    auto *dos = reinterpret_cast<IMAGE_DOS_HEADER *>(base);
    auto *nt = reinterpret_cast<IMAGE_NT_HEADERS *>(base + dos->e_lfanew);
    const auto &dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return nullptr;
    for (auto *imp = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR *>(base + dir.VirtualAddress); imp->Name; ++imp) {
        if (lstrcmpiA(reinterpret_cast<const char *>(base + imp->Name), dll)) continue;
        auto *names = reinterpret_cast<IMAGE_THUNK_DATA *>(base + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));
        auto *slots = reinterpret_cast<IMAGE_THUNK_DATA *>(base + imp->FirstThunk);
        for (; names->u1.AddressOfData; ++names, ++slots) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            auto *byName = reinterpret_cast<IMAGE_IMPORT_BY_NAME *>(base + names->u1.AddressOfData);
            if (std::strcmp(reinterpret_cast<const char *>(byName->Name), name)) continue;
            DWORD protection = 0, unused = 0;
            if (!VirtualProtect(&slots->u1.Function, sizeof(slots->u1.Function), PAGE_READWRITE, &protection)) return nullptr;
            void *original = reinterpret_cast<void *>(slots->u1.Function);
            slots->u1.Function = reinterpret_cast<decltype(slots->u1.Function)>(replacement);
            VirtualProtect(&slots->u1.Function, sizeof(slots->u1.Function), protection, &unused);
            return original;
        }
    }
    return nullptr;
}
} // namespace

unsigned install() {
    HMODULE exe = GetModuleHandleW(nullptr);
    unsigned n = 0;
    if (void *o = patchImport(exe, "WINMM.dll", "joyGetNumDevs", reinterpret_cast<void *>(numDevs))) { realNumDevs = reinterpret_cast<NumDevsFn>(o); ++n; }
    if (void *o = patchImport(exe, "WINMM.dll", "joyGetDevCapsA", reinterpret_cast<void *>(devCaps))) { realDevCaps = reinterpret_cast<DevCapsFn>(o); ++n; }
    if (void *o = patchImport(exe, "WINMM.dll", "joyGetPosEx", reinterpret_cast<void *>(posEx))) { realPosEx = reinterpret_cast<PosExFn>(o); ++n; }
    return n;
}

void set(const State &s) { state = s; }
const State &current() { return state; }
std::uint64_t polls() { return answered; }
void calls(std::uint64_t out[3]) { out[0] = numDevCalls; out[1] = capsCalls; out[2] = posCalls; }

} // namespace vr_input
