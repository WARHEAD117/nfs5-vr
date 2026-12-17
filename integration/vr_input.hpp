// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>

// VR controllers as a WinMM joystick. NFS5 polls joysticks only through winmm
// (joyGetNumDevs / joyGetDevCapsA / joyGetPosEx, imported by nfs5.exe); those import
// slots are redirected so joystick 0 is a virtual device fed from the VR controllers,
// with analog steering, throttle and brake. Other joystick ids pass through.
namespace vr_input {

struct State {
    bool active = false;             // false: joystick 0 is the real device (or none)
    float steer = 0;                 // -1 left .. 1 right            -> X
    float throttle = 0, brake = 0;   // 0 .. 1                        -> Z, R (released = 0)
    float lookX = 0, lookY = 0;      // right stick -1 .. 1           -> U, V
    float leftY = 0;                 // left stick forward/back -1..1 -> Y
    std::uint32_t buttons = 0;       // bit n = joystick button n+1
};

// Patch the import slots of the main module; safe to call from DllMain. Returns the
// number of slots redirected (3 when nfs5.exe imports all of them).
unsigned install();
void set(const State &state);
const State &current();
std::uint64_t polls();              // joyGetPosEx calls answered by the virtual device
void calls(std::uint64_t out[3]);   // joyGetNumDevs / joyGetDevCapsA / joyGetPosEx calls seen

} // namespace vr_input
