// The lists that come with the mod (src/data), the heights made on this computer, and the height atlas of a world.
#pragma once
#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "sculpt.h"

struct Block { std::string id, name; float usual = 0; Recipe recipe; uint32_t version = 0; };   // usual: depth in blocks; version: changes with the recipe
struct Place { int x = 0, y = 0, size = 0, loop = 1, block = -1; };  // in pixels of the 4096 atlas; index in "blocks"
struct World { uint64_t key = 0, normalKey = 0, specularKey = 0; std::string name; std::vector<Place> places; };

struct HeightAtlas {
    static constexpr int kSize = 4096, kMips = 5;
    const World* world = nullptr;
    std::vector<uint8_t> mip[kMips];
    std::string missing;                     // first block whose heights could not be read
};

struct BlockList {
    std::vector<Block> blocks; std::vector<World> worlds;
    bool Load(const std::string& blockText, const std::string& worldText, std::string& error);
    const World* Find(uint64_t key) const;
};

// Heights already made, compressed, in one file. One thread at a time, except Read.
class HeightStore {
public:
    void Load(const std::wstring& path);     // a damaged part is forgotten and will be made again
    bool Save(const std::wstring& path) const;
    bool Has(const Block& b, int size) const;
    void Put(const Block& b, int size, const std::vector<uint8_t>& heights);
    bool Read(const Block& b, int size, std::vector<uint8_t>& heights) const;
    size_t Count() const { return all.size(); }
    void Clear() { all.clear(); }
private:
    struct Entry { uint32_t version = 0, size = 0; std::vector<uint8_t> packed; };
    std::map<std::string, Entry> all;
};

// Puts the heights of one world at the places of the game's atlas, edges repeated. Takes a fraction of a second.
// "pictures": folder where ID.png replaces the heights of a texture, for tests.
std::unique_ptr<HeightAtlas> BuildAtlas(const BlockList& list, const World& world, const HeightStore& store, const std::wstring& pictures);
bool HasPicture(const Block& b, const std::wstring& pictures);
