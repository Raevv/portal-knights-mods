// Inserts our piece of shader into one of the game's terrain pixel shaders (DirectX bytecode, shader model 4).
//
// The game's instructions are all kept. What is added:
//   1. our code first, with its registers moved after the game's;
//   2. after each read of a texture at the base position (v2.xy): "if this block has relief, read again at the shifted position";
//   3. at the end: "if a debug view is on, show its color instead".
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace patcher {
using Bytes = std::vector<uint8_t>;

// 0 = not a compiled shader. First 8 bytes of the fingerprint the compiler puts in each shader.
uint64_t Id(const void* code, size_t size);

// Returns false and says why in "error" if anything is not exactly as expected.
bool Insert(const Bytes& game, const Bytes& ours, Bytes& out, std::string& error);

// DirectX refuses a shader whose checksum is wrong.
void Checksum(const uint8_t* data, size_t size, uint32_t out[4]);
}
