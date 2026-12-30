// Dear ImGui settings for this plugin (included by imgui.h).
#pragma once
void PkRelief_AssertFail(const char* expr, const char* file, int line);
#define IM_ASSERT(_EXPR) ((_EXPR) ? (void)0 : PkRelief_AssertFail(#_EXPR, __FILE__, __LINE__))
#define IMGUI_DISABLE_WIN32_DEFAULT_IME_FUNCTIONS
#define IMGUI_DISABLE_WIN32_DEFAULT_CLIPBOARD_FUNCTIONS
#define IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS
