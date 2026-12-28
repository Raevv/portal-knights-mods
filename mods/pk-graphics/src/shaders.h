// Compiles the HLSL files in the background and swaps them in when ready.
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <string>

enum Pass { P_Camera, P_Prepare, P_Ssgi, P_Temporal, P_DenoiseNear, P_DenoiseWide, P_Apply,
            P_Sky, P_State, P_Fog, P_Dof, P_Debug, P_DepthResolve, P_DepthCopy,
            P_DenoiseLight, P_Rays, P_RaysBlurX, P_RaysBlurY, P_RaysApply, P_Count };

namespace shaders {
void Init(const std::wstring& dir, HMODULE self);   // dir: mods\config\pk-graphics
void Start(ID3D11Device* device);                   // first compile, then watches the files
void Stop();
bool Update();                                      // render thread: takes finished shaders. true when changed
bool Ready();
ID3D11VertexShader* Vertex();
ID3D11PixelShader*  Pixel(Pass p);
}
