// Dear ImGui settings for the slots (included by imgui.h).
#pragma once

// An internal ImGui error turns the drawing off instead of closing the game.
void PkQuickSlots_AssertFail(const char* expr, const char* file, int line);
#define IM_ASSERT(_EXPR) ((_EXPR) ? (void)0 : PkQuickSlots_AssertFail(#_EXPR, __FILE__, __LINE__))

#define IMGUI_DISABLE_WIN32_DEFAULT_IME_FUNCTIONS
#define IMGUI_DISABLE_WIN32_DEFAULT_CLIPBOARD_FUNCTIONS
#define IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS
