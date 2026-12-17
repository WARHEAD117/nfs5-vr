#pragma once
// Input fixes for nfs5.exe (installed from DllMain, before the game creates DirectInput), see dinput_fix.cpp.
namespace dinput_fix
{
    // trace: file to log devices and force feedback effects to (nullptr: no log); springScale: the wheel's centering
    // spring strength, 1 = the game's own.
    bool install( const wchar_t * trace, float springScale );
}
