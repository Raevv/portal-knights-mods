// The effects themselves. Everything here runs on the game's render thread.
#pragma once
#include <d3d11_1.h>
#include "config.h"

// What the frame tracker saw while the game drew its scene.
struct SceneInput {
    ID3D11Texture2D* color = nullptr;        // scene target (may be multisampled)
    ID3D11RenderTargetView* colorView = nullptr;
    ID3D11Texture2D* depth = nullptr;
};

namespace renderer {
bool Init(ID3D11Device* device, ID3D11DeviceContext* context);
void Shutdown();
void SetConfig(const Config& c);

// Constants taken from the game. Call it on every draw that just received a
// 512-byte vertex slot 1: two shaders do that, and only one is the terrain.
void CaptureTerrain(ID3D11DeviceContext1* ctx);
bool WantsTerrain();
bool TerrainCaptured();

void AfterOpaque(const SceneInput& in);      // occlusion, bounced light, shadows
// The game is about to drop its depth (DiscardView): last moment to copy it.
void KeepDepth(ID3D11Texture2D* color, ID3D11Texture2D* depth);
// The game is about to add its bloom, held in this image, to the scene: lowers or empties it.
// Emptying the image keeps the draw itself, which also carries the game's screen tint.
void LowerGameBloom(ID3D11Texture2D* bloom);
void SetBloomOn(bool on);                    // false: the game's bloom, untouched
void BeforeComposite(ID3D11Texture2D* color, ID3D11Texture2D* depth);   // fog, blur, debug views
void EndFrame();

void SetApplied(bool on);                    // false: keeps computing, shows the original image
void SetOverrideView(int view);              // -1 = none
void SetExposureOn(bool on);                 // the key of auto exposure
void SetSolo(int effect);                    // 0 = all, 1 occlusion, 2 bounce, 3 tint, 4 fog, 5 blur, 6 god rays, 7 exposure
bool Failed();
void LogStats();                             // GPU time of each effect
bool FrameWasProcessed();
}
