// Included in every test program (see pk_test in CMakeLists.txt): no Windows sounds.
//
// PK Craft plays one after each craft, and its tests craft a lot. MessageBeep is replaced in the
// memory of the test program only: the mods stay exactly the ones that are published.
#pragma once
#include <windows.h>
#include <cstdlib>
#include <cstring>

namespace silent {
inline bool Mute() {
    static const unsigned char kReturnTrue[] = {0xB8, 1, 0, 0, 0, 0xC3};  // mov eax, 1; ret
    HMODULE user32 = LoadLibraryW(L"user32.dll");
    void* beep = user32 ? (void*)GetProcAddress(user32, "MessageBeep") : nullptr;
    DWORD old;
    if (!beep || !VirtualProtect(beep, sizeof(kReturnTrue), PAGE_EXECUTE_READWRITE, &old)) std::abort();
    memcpy(beep, kReturnTrue, sizeof(kReturnTrue));
    VirtualProtect(beep, sizeof(kReturnTrue), old, &old);
    FlushInstructionCache(GetCurrentProcess(), beep, sizeof(kReturnTrue));
    return true;
}
inline const bool g_muted = Mute();
}  // namespace silent
