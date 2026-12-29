// Copies the icons of the game's interface, so that the compass shows the same ones.
// The images come from the running game: no game file is read, and nothing is changed in the game.
#pragma once
#include "game.h"

struct ID3D11Device;
struct ID3D11DeviceContext;

namespace images {

// Call once per frame, before drawing. Loads at most one image per call.
void Update(ID3D11Device* device, ID3D11DeviceContext* context, const game::Snapshot& snap);

// Texture to draw this image at about this many pixels (an ID3D11ShaderResourceView),
// or 0 if the game's image is not available.
unsigned long long Find(game::Image image, float pixels);

void Release();

}  // namespace images
