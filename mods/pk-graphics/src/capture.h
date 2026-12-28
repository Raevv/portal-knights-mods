// Test captures: the final image, with and without effects, and every debug view.
#pragma once
#include <d3d11.h>
#include <string>

namespace capture {
void Start(const std::wstring& dir);   // begins a series, one image every few frames
bool Running();
void OnPresent(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Texture2D* backBuffer);
void Finish();                         // waits for files being written
}
