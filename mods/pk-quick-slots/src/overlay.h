// Draws the slots over the game, and tells which one is under the mouse.
#pragma once
#include <cstdint>
#include <string>

#include "settings.h"

struct ID3D11ShaderResourceView;

namespace overlay {

struct View {
    bool filled = false;
    ID3D11ShaderResourceView* icon = nullptr;
    float uv[4] = {0, 0, 1, 1};
    int count = 0;
    float cooldown = 0;   // 1 = just used, 0 = ready
    bool inHand = false, hover = false;
};

bool Install();  // MinHook must already be started
void Remove();
void Adjust(const settings::Settings& s);

// Interface thread, on every frame where the slots are visible. They disappear when it stops.
void Show(const View (&views)[kSlots], bool backpackOpen);
void Refuse(int slot, const char* reason);  // red for a moment, with a message or nullptr
void Accept();                               // an item was chosen: removes the message
int SlotUnderMouse(bool& rightButton);      // -1 = none
uint32_t IconSize();                        // in pixels, for the current size of the window

}  // namespace overlay
