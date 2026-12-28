#include "signature.h"

#include <windows.h>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "logger.h"

uint8_t* FindSignature(const char* name_, const char* pattern) {
    std::vector<int> bytes;  // -1 = any byte
    for (const char* p = pattern; *p;) {
        if (*p == ' ') { ++p; continue; }
        bytes.push_back(*p == '?' ? -1 : (int)strtol(p, nullptr, 16));
        p += 2;
    }
    auto* base = (uint8_t*)GetModuleHandleW(nullptr);
    const auto* nt = (const IMAGE_NT_HEADERS*)(base + ((const IMAGE_DOS_HEADER*)base)->e_lfanew);
    uint8_t* found = nullptr;
    int count = 0;
    const IMAGE_SECTION_HEADER* s = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++s) {
        if (!(s->Characteristics & IMAGE_SCN_MEM_EXECUTE) || s->Misc.VirtualSize < bytes.size()) continue;
        uint8_t* p = base + s->VirtualAddress;
        uint8_t* end = p + s->Misc.VirtualSize - bytes.size();
        while (p <= end && (p = (uint8_t*)memchr(p, bytes[0], end - p + 1)) != nullptr) {
            size_t n = 1;
            while (n < bytes.size() && (bytes[n] < 0 || p[n] == bytes[n])) ++n;
            if (n == bytes.size()) { found = p; ++count; }
            ++p;
        }
    }
    if (count == 1) return found;
    LOG_ERROR("Signature \"%s\": %d match(es) instead of 1 (different game version?).", name_, count);
    return nullptr;
}
