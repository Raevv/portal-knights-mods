// Dear ImGui settings for the button (included by imgui.h).
#pragma once

// An internal ImGui error turns the button off instead of closing the game.
void PkStash_AssertFail(const char* expr, const char* file, int line);
#define IM_ASSERT(_EXPR) ((_EXPR) ? (void)0 : PkStash_AssertFail(#_EXPR, __FILE__, __LINE__))

#define IMGUI_DISABLE_WIN32_DEFAULT_IME_FUNCTIONS
#define IMGUI_DISABLE_WIN32_DEFAULT_CLIPBOARD_FUNCTIONS
#define IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS
