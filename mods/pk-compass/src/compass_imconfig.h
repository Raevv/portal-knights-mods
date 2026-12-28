// Dear ImGui settings for the compass (included by imgui.h).
#pragma once

// By default, an internal ImGui error closes the program.
// Here it is written to the log and the compass turns itself off.
void PkCompass_AssertFail(const char* expr, const char* file, int line);
#define IM_ASSERT(_EXPR) ((_EXPR) ? (void)0 : PkCompass_AssertFail(#_EXPR, __FILE__, __LINE__))

// The compass never touches the keyboard (IME), the clipboard or the shell.
#define IMGUI_DISABLE_WIN32_DEFAULT_IME_FUNCTIONS
#define IMGUI_DISABLE_WIN32_DEFAULT_CLIPBOARD_FUNCTIONS
#define IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS
