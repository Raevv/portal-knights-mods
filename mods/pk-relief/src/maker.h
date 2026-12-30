// The first time a world is seen: takes the textures of its blocks from the graphics card, where the game has just put them, makes
// their heights on other threads and keeps them on disk. A few seconds, once.
#pragma once
#include <d3d11.h>
#include <atomic>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "blocks.h"

// Tells the atlases apart: sum of the 256 x 256 mip. 0 = not an atlas.
uint64_t Fingerprint(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Texture2D* tex);

class HeightMaker {
public:
    HeightStore store;
    std::string problem;                     // to show to the player

    ~HeightMaker() { if (thread.joinable()) thread.detach(); }       // the game is closing
    void Start(ID3D11Device* d, ID3D11DeviceContext* c, const std::wstring& folder);
    void Stop();                             // what is being made is lost
    bool Needs(const BlockList& list, const World& w);               // something is still to be made
    void See(const BlockList& list, const World& w);                 // while the terrain of this world is drawn
    void Step();                             // once per image
    bool Busy() const { return state != Idle; }
    bool TooSmall() const { return small_; }
    int Total() const { return (int)jobs.size(); }
    int Made() const { return made; }
private:
    enum State { Idle, Copying, Working };
    struct Job { const Block* block; double pixels; TilePixels tile; ID3D11Texture2D* copy[3] = {}; };     // color, normal, specular
    bool Missing(const BlockList& list, const Place& p) const;
    void Work();
    ID3D11Device* dev = nullptr; ID3D11DeviceContext* ctx = nullptr; std::wstring file, pictures;
    std::vector<Job> jobs; std::atomic<int> state{Idle}, made{0}; std::atomic<bool> stop{false}; std::thread thread;
    size_t read = 0; int wait = 0, tries = 0; DWORD last = 0, began = 0; bool small_ = false;
    std::set<std::string> failed; std::set<const World*> refused; const World* checked = nullptr; bool needs = false;
};
