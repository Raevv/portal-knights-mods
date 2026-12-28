// Looks for a series of bytes in the executable's code. "??" = any byte.
#pragma once
#include <cstdint>

// Address found, or nullptr if there is not exactly one match.
// "name" is only used in the error message.
uint8_t* FindSignature(const char* name_, const char* pattern);
