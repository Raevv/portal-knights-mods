#include "shaders.h"
#include <d3dcompiler.h>
#include <atomic>
#include <iterator>
#include <map>
#include <mutex>
#include <vector>
#include "logger.h"

namespace {
struct Entry { const char* file; const char* entry; };
const Entry kPasses[P_Count] = {
    {"camera.hlsl","PSMain"},{"prepare.hlsl","PSMain"},{"ssgi.hlsl","PSMain"},{"temporal.hlsl","PSMain"},
    {"denoise.hlsl","PSNear"},{"denoise.hlsl","PSWide"},{"apply.hlsl","PSMain"},{"sky.hlsl","PSMain"},
    {"state.hlsl","PSMain"},{"fog.hlsl","PSMain"},{"dof.hlsl","PSMain"},{"debug.hlsl","PSMain"},{"depth_resolve.hlsl","PSMain"},{"depth_copy.hlsl","PSMain"},
    {"denoise.hlsl","PSLight"},{"godrays.hlsl","PSMarch"},{"godrays.hlsl","PSBlurX"},{"godrays.hlsl","PSBlurY"},{"godrays_apply.hlsl","PSMain"},
    {"bloom.hlsl","PSBright"},{"bloom.hlsl","PSDown"},{"bloom.hlsl","PSUp"},{"bloom.hlsl","PSApply"},{"bloom.hlsl","PSKeep"},
    {"exposure.hlsl","PSReduce"},{"exposure.hlsl","PSApply"},{"exposure.hlsl","PSDebug"}};
const Entry kComputes[C_Count] = {{"exposure.hlsl","CSHistogram"},{"exposure.hlsl","CSAdapt"}};
const char* const kFiles[] = {"common.hlsli","lighting.hlsli","fog.hlsli","dof.hlsli","fullscreen.hlsl","camera.hlsl",
    "prepare.hlsl","ssgi.hlsl","temporal.hlsl","denoise.hlsl","apply.hlsl","sky.hlsl","state.hlsl","fog.hlsl","dof.hlsl","debug.hlsl","depth_resolve.hlsl","depth_copy.hlsl",
    "godrays.hlsli","godrays.hlsl","godrays_apply.hlsl","bloom.hlsl","exposure.hlsl"};
const char kVersionLine[] = "// PK Graphics shaders, version 5";

struct Set { ID3D11VertexShader* vs = nullptr; ID3D11PixelShader* ps[P_Count] = {}; ID3D11ComputeShader* cs[C_Count] = {}; };
struct Code { ID3DBlob* vs = nullptr; ID3DBlob* ps[P_Count] = {}; ID3DBlob* cs[C_Count] = {}; };
// Same shape for both: COM pointers released one by one.
template <class T> void Free(T& s) {
    if (s.vs) s.vs->Release();
    for (auto* p : s.ps) if (p) p->Release();
    for (auto* p : s.cs) if (p) p->Release();
    s = {};
}

std::wstring g_dir; HMODULE g_self = nullptr;
ID3D11Device* g_device = nullptr;
HANDLE g_thread = nullptr, g_stop = nullptr;
std::mutex g_mutex;
Set g_active; Code g_pending; bool g_hasPending = false;
using Sources = std::map<std::string, std::string>;

bool ReadDisk(const char* name, std::string& out, FILETIME* time = nullptr) {
    const std::wstring path = g_dir + L"\\" + std::wstring(name, name + strlen(name));
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    if (time) GetFileTime(f, nullptr, nullptr, time);
    const DWORD size = GetFileSize(f, nullptr); DWORD n = 0;
    bool ok = size < (1u << 20);
    if (ok) { out.resize(size); ok = ReadFile(f, out.data(), size, &n, nullptr) && n == size; }
    CloseHandle(f);
    return ok;
}
bool ReadBuiltIn(const char* name, std::string& out) {
    HRSRC r = FindResourceA(g_self, name, "HLSL");
    if (!r) return false;
    HGLOBAL h = LoadResource(g_self, r);
    out.assign((const char*)LockResource(h), SizeofResource(g_self, r));
    return true;
}
// Files on disk are used only as a complete set made for this version.
Sources LoadSources(bool builtIn) {
    Sources s;
    if (!builtIn) {
        size_t found = 0;
        for (const char* f : kFiles) found += ReadDisk(f, s[f]);
        if (found == std::size(kFiles) && s["common.hlsli"].compare(0, sizeof(kVersionLine) - 1, kVersionLine) == 0) return s;
        if (found) LOG_WARN("Shader files in mods\\config\\pk-graphics are missing or from another version. Built-in shaders are used.");
        s.clear();
    }
    for (const char* f : kFiles) ReadBuiltIn(f, s[f]);
    return s;
}

struct Include : ID3DInclude {
    const Sources& src;
    explicit Include(const Sources& s) : src(s) {}
    HRESULT __stdcall Open(D3D_INCLUDE_TYPE, LPCSTR name, LPCVOID, LPCVOID* data, UINT* bytes) override {
        auto it = src.find(name);
        if (it == src.end()) return E_FAIL;
        *data = it->second.data(); *bytes = (UINT)it->second.size();
        return S_OK;
    }
    HRESULT __stdcall Close(LPCVOID) override { return S_OK; }
};

ID3DBlob* Compile(const Sources& src, const char* file, const char* entry, const char* target) {
    Include inc(src);
    ID3DBlob *code = nullptr, *err = nullptr;
    const std::string& t = src.at(file);
    const HRESULT hr = D3DCompile(t.data(), t.size(), file, nullptr, &inc, entry, target,
                                  D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err);
    if (FAILED(hr)) LOG_ERROR("Shader %s (%s): %.900s", file, entry, err ? (const char*)err->GetBufferPointer() : "unknown error");
    if (err) err->Release();
    if (FAILED(hr) && code) { code->Release(); code = nullptr; }
    return code;
}

// tolerant: auto exposure may be missing, the other effects go on without it.
bool Build(const Sources& src, Code& out, bool tolerant = false) {
    out.vs = Compile(src, "fullscreen.hlsl", "VSMain", "vs_5_0");
    bool ok = out.vs != nullptr;
    for (int i = 0; ok && i < P_Count; ++i)
        ok = (out.ps[i] = Compile(src, kPasses[i].file, kPasses[i].entry, "ps_5_0")) != nullptr || (tolerant && i >= kFirstOptional);
    for (int i = 0; ok && i < C_Count; ++i)
        ok = (out.cs[i] = Compile(src, kComputes[i].file, kComputes[i].entry, "cs_5_0")) != nullptr || tolerant;
    if (!ok) Free(out);
    return ok;
}
// Shader objects are created on the render thread: the game's device may not
// accept calls from other threads.
bool Create(const Code& c, Set& out) {
    bool ok = SUCCEEDED(g_device->CreateVertexShader(c.vs->GetBufferPointer(), c.vs->GetBufferSize(), nullptr, &out.vs));
    for (int i = 0; ok && i < P_Count; ++i)
        ok = (c.ps[i] && SUCCEEDED(g_device->CreatePixelShader(c.ps[i]->GetBufferPointer(), c.ps[i]->GetBufferSize(), nullptr, &out.ps[i]))) || i >= kFirstOptional;
    for (int i = 0; ok && i < C_Count; ++i)
        if (c.cs[i]) g_device->CreateComputeShader(c.cs[i]->GetBufferPointer(), c.cs[i]->GetBufferSize(), nullptr, &out.cs[i]);
    if (!ok) Free(out);
    return ok;
}
void Publish(Code& s) {
    std::lock_guard<std::mutex> l(g_mutex);
    if (g_hasPending) Free(g_pending);
    g_pending = s; g_hasPending = true;
}
unsigned long long Stamp() {
    unsigned long long h = 1469598103934665603ull;
    for (const char* f : kFiles) {
        const std::wstring path = g_dir + L"\\" + std::wstring(f, f + strlen(f));
        WIN32_FILE_ATTRIBUTE_DATA a = {};
        GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a);
        h = (h ^ a.ftLastWriteTime.dwLowDateTime ^ ((unsigned long long)a.nFileSizeLow << 32)) * 1099511628211ull;
    }
    return h;
}
DWORD WINAPI Worker(void*) {
    unsigned long long stamp = Stamp();
    const DWORD t0 = GetTickCount();
    Code s;
    if (Build(LoadSources(false), s) || Build(LoadSources(true), s) || Build(LoadSources(true), s, true)) {
        LOG_INFO("Shaders compiled in %lu ms.", GetTickCount() - t0);
        Publish(s);
    } else LOG_ERROR("Shaders could not be compiled: effects stay off.");
    while (WaitForSingleObject(g_stop, 700) == WAIT_TIMEOUT) {
        const unsigned long long now = Stamp();
        if (now == stamp) continue;
        if (WaitForSingleObject(g_stop, 150) != WAIT_TIMEOUT) break;   // let the editor finish writing
        stamp = Stamp();
        Code n;
        if (Build(LoadSources(false), n)) { Publish(n); LOG_INFO("Shaders reloaded."); }
        else LOG_WARN("Shader reload failed: the previous shaders are kept.");
    }
    return 0;
}
}  // namespace

namespace shaders {
void Init(const std::wstring& dir, HMODULE self) { g_dir = dir; g_self = self; }
void Start(ID3D11Device* device) {
    Stop();
    g_device = device; g_device->AddRef();
    g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_thread = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
}
void Stop() {
    if (g_thread) {
        SetEvent(g_stop);
        WaitForSingleObject(g_thread, 10000);
        CloseHandle(g_thread); CloseHandle(g_stop);
        g_thread = g_stop = nullptr;
    }
    std::lock_guard<std::mutex> l(g_mutex);
    if (g_hasPending) { Free(g_pending); g_hasPending = false; }
    Free(g_active);
    if (g_device) { g_device->Release(); g_device = nullptr; }
}
bool Update() {
    std::unique_lock<std::mutex> l(g_mutex, std::try_to_lock);
    if (!l.owns_lock() || !g_hasPending) return false;
    Set made;
    const bool ok = Create(g_pending, made);
    Free(g_pending); g_hasPending = false;
    if (!ok) { LOG_ERROR("The graphics card refused a shader."); return false; }
    Free(g_active);
    g_active = made;
    if (!ExposureReady()) LOG_WARN("Auto exposure is off: its shaders are not usable. The other effects go on.");
    return true;
}
bool Ready() { return g_active.vs != nullptr; }
ID3D11VertexShader* Vertex() { return g_active.vs; }
ID3D11PixelShader*  Pixel(Pass p) { return g_active.ps[p]; }
ID3D11ComputeShader* Computer(Compute c) { return g_active.cs[c]; }
bool ExposureReady() {
    for (int i = kFirstOptional; i < P_Count; ++i) if (!g_active.ps[i]) return false;
    for (auto* c : g_active.cs) if (!c) return false;
    return true;
}
}
