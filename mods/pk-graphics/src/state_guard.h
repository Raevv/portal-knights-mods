// Saves the DirectX state touched by our passes, and puts it back exactly.
#pragma once
#include <d3d11_1.h>

class StateGuard {
    static constexpr UINT kSrv = 16, kCb = 4, kSmp = 4, kVb = 1;
    ID3D11DeviceContext1* c;
    ID3D11RenderTargetView* rtv[8] = {}; ID3D11DepthStencilView* dsv = nullptr;
    ID3D11BlendState* blend = nullptr; FLOAT factor[4] = {}; UINT mask = 0;
    ID3D11DepthStencilState* ds = nullptr; UINT ref = 0;
    ID3D11RasterizerState* rs = nullptr;
    D3D11_VIEWPORT vp[16] = {}; UINT nvp = 16; D3D11_RECT sc[16] = {}; UINT nsc = 16;
    ID3D11InputLayout* il = nullptr; D3D11_PRIMITIVE_TOPOLOGY topo = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    ID3D11VertexShader* vs = nullptr; ID3D11PixelShader* ps = nullptr; ID3D11GeometryShader* gs = nullptr;
    ID3D11HullShader* hs = nullptr; ID3D11DomainShader* dms = nullptr;
    ID3D11ShaderResourceView* srv[kSrv] = {}; ID3D11SamplerState* smp[kSmp] = {};
    ID3D11Buffer* cb[kCb] = {}; UINT first[kCb] = {}, count[kCb] = {};
    template <class T> static void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }
public:
    explicit StateGuard(ID3D11DeviceContext1* ctx) : c(ctx) {
        c->OMGetRenderTargets(8, rtv, &dsv);
        c->OMGetBlendState(&blend, factor, &mask);
        c->OMGetDepthStencilState(&ds, &ref);
        c->RSGetState(&rs); c->RSGetViewports(&nvp, vp); c->RSGetScissorRects(&nsc, sc);
        c->IAGetInputLayout(&il); c->IAGetPrimitiveTopology(&topo);
        c->VSGetShader(&vs, nullptr, nullptr); c->PSGetShader(&ps, nullptr, nullptr); c->GSGetShader(&gs, nullptr, nullptr);
        c->HSGetShader(&hs, nullptr, nullptr); c->DSGetShader(&dms, nullptr, nullptr);
        c->PSGetShaderResources(0, kSrv, srv); c->PSGetSamplers(0, kSmp, smp);
        c->PSGetConstantBuffers1(0, kCb, cb, first, count);
    }
    ~StateGuard() {
        // Views first: a texture cannot be read while it is still a target.
        ID3D11ShaderResourceView* none[kSrv] = {};
        c->PSSetShaderResources(0, kSrv, none);
        c->OMSetRenderTargets(8, rtv, dsv);
        c->OMSetBlendState(blend, factor, mask);
        c->OMSetDepthStencilState(ds, ref);
        c->RSSetState(rs); c->RSSetViewports(nvp, vp); c->RSSetScissorRects(nsc, sc);
        c->IASetInputLayout(il); c->IASetPrimitiveTopology(topo);
        c->VSSetShader(vs, nullptr, 0); c->PSSetShader(ps, nullptr, 0); c->GSSetShader(gs, nullptr, 0);
        c->HSSetShader(hs, nullptr, 0); c->DSSetShader(dms, nullptr, 0);
        c->PSSetShaderResources(0, kSrv, srv); c->PSSetSamplers(0, kSmp, smp);
        for (UINT i = 0; i < kCb; ++i) {
            if (!cb[i]) { ID3D11Buffer* n = nullptr; c->PSSetConstantBuffers(i, 1, &n); }
            else c->PSSetConstantBuffers1(i, 1, &cb[i], &first[i], &count[i]);
        }
        for (auto& p : rtv) Rel(p);
        for (auto& p : srv) Rel(p);
        for (auto& p : smp) Rel(p);
        for (auto& p : cb) Rel(p);
        Rel(dsv); Rel(blend); Rel(ds); Rel(rs); Rel(il); Rel(vs); Rel(ps); Rel(gs); Rel(hs); Rel(dms);
    }
    StateGuard(const StateGuard&) = delete;
    StateGuard& operator=(const StateGuard&) = delete;
};

// Same for the compute stage, which only auto exposure uses.
class ComputeGuard {
    ID3D11DeviceContext1* c;
    ID3D11ComputeShader* cs = nullptr; ID3D11ShaderResourceView* srv[3] = {}; ID3D11UnorderedAccessView* uav[2] = {};
    ID3D11Buffer* cb = nullptr; UINT first = 0, count = 0;
public:
    explicit ComputeGuard(ID3D11DeviceContext1* ctx) : c(ctx) {
        c->CSGetShader(&cs, nullptr, nullptr); c->CSGetShaderResources(0, 3, srv); c->CSGetUnorderedAccessViews(0, 2, uav);
        c->CSGetConstantBuffers1(0, 1, &cb, &first, &count);
    }
    ~ComputeGuard() {
        const UINT keep[2] = {~0u, ~0u};   // hidden counters stay as they are
        c->CSSetShader(cs, nullptr, 0); c->CSSetUnorderedAccessViews(0, 2, uav, keep); c->CSSetShaderResources(0, 3, srv);
        if (cb) c->CSSetConstantBuffers1(0, 1, &cb, &first, &count); else { ID3D11Buffer* n = nullptr; c->CSSetConstantBuffers(0, 1, &n); }
        if (cs) cs->Release();
        if (cb) cb->Release();
        for (auto* p : srv) if (p) p->Release();
        for (auto* p : uav) if (p) p->Release();
    }
    ComputeGuard(const ComputeGuard&) = delete;
    ComputeGuard& operator=(const ComputeGuard&) = delete;
};
