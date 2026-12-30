// The relief itself: modified terrain shaders, height maps, places of the textures, GPU time. No hook here.
#pragma once
#include <d3d11.h>
#include <string>

struct Settings {
    bool  on = true;
    float strength = 1;                      // multiplies the depth of every block
    float fadeStart = 24, fadeEnd = 44;      // in blocks
    float minLayers = 8, maxLayers = 40, refine = 5;
    int   view = 0;                          // 0 = normal, 1 = height, 2 = blocks with relief in red
    bool  text = false;
};

struct Status {
    bool  shaderOk = false, terrainSeen = false;
    int   world = 0;                         // 0 = no terrain yet, 1 = ready, 2 = being prepared, 3 = its heights are being made, -1 = unknown world
    int   made = 0, toMake = 0;              // heights being made, the first time a world is seen
    std::string worldName;
    int   textures = 0, variants = 0;        // textures with relief in this world, modified shaders made
    std::string aimed;                       // name of the texture in the middle of the screen, "" = none
    std::string aimedId;
    float aimedDepth = 0, aimedUsual = 0;
    bool  gpuKnown = false, measuring = false, costKnown = false;
    float terrainMs = 0;                     // GPU time of the terrain, average of the last images
    float costMs = 0, withMs = 0, withoutMs = 0;   // last measure
    std::string problem;                     // shown on screen
};

namespace effect {
using DrawCall = void (*)(ID3D11DeviceContext*, const UINT* args);
// Any thread: the game made a pixel shader.
void ShaderMade(ID3D11PixelShader* ps, const void* code, SIZE_T size);

// Render thread only.
bool Start(ID3D11Device* dev, ID3D11DeviceContext* ctx, const std::wstring& folder, const std::wstring& ini);
void Stop();
void Poll();                                 // reads the files again when they change
void Set(const Settings& s);
void ReadDepths();                           // the player's own depths, [Depth] in the ini
void ChangeAimed(int step);                  // deeper (1), less deep (-1), usual depth again (0)
void Measure();                              // compares the GPU time with and without the relief for about 3 seconds
ID3D11PixelShader* Replace(ID3D11PixelShader* ps);   // the shader to use instead (or the same one)
void AfterSet(ID3D11PixelShader* ps);        // once it is in place
void BeforeDraw(DrawCall draw, const UINT* args);    // "draw" does the same draw as the game, for the texture in the middle of the screen
void EndFrame();
const Status& Get();
}
