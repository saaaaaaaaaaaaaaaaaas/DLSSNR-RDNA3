#include "nr_pe_dxgi_factories.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>

int outer = 0, inner = 0, nested = 0;
bool creating = false;
void expect(bool ok, const char* what) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what); std::exit(1); } }
void observe(IUnknown* factory) {
    const auto value = reinterpret_cast<uintptr_t>(factory);
    if (value == 0x1111) { ++inner; if (creating) ++nested; }
    else if (value == 0x2222) ++outer;
    else expect(false, "wrong factory passed to observer");
}
int main(int argc, char** argv) {
    HMODULE system = LoadLibraryW(L"nr_dxgi_system.dll"), proxy = LoadLibraryW(L"nr_dxgi_proxy.dll");
    expect(system && proxy, "load fixture DLLs");
    expect(MH_Initialize() == MH_OK, "MinHook initialize");
    const bool same = argc > 1 && std::strcmp(argv[1], "same-module") == 0;
    const bool outer_only = argc > 1 && std::strcmp(argv[1], "outer-only") == 0;
    HMODULE game = same ? system : proxy;
    const auto counts = nr::pe::dxgi::hook_factories(game, outer_only ? nullptr : system, observe);
    expect(counts.game == 3 && (outer_only || counts.system == 3), "all factory exports hooked, including aliases");
    using Fn = HRESULT(WINAPI*)(REFIID, void**);
    using Fn2 = HRESULT(WINAPI*)(UINT, REFIID, void**);
    GUID iid{}; iid.Data1 = 0x456;
    void* result = nullptr;
    for (const char* name : {"CreateDXGIFactory", "CreateDXGIFactory1"}) {
        auto fn = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(game, name)));
        expect(fn(iid, &result) == S_OK && result == reinterpret_cast<void*>(same ? 0x1111 : 0x2222), "return preserved");
    }
    auto fn2 = reinterpret_cast<Fn2>(reinterpret_cast<void*>(GetProcAddress(game, "CreateDXGIFactory2")));
    expect(fn2(0x123, iid, &result) == S_FALSE, "Factory2 arguments / success status preserved");
    if (same) {
        expect(outer == 0 && inner == 3, "same DXGI module observed once per call");
        expect(MH_Uninitialize() == MH_OK, "MinHook cleanup");
        std::puts("PASS: same module, aliased exports, no duplicate detour");
        return 0;
    }
    expect(outer == 3 && inner == 3, "inner factories observed separately from proxy factories");
    const int before = outer + inner;
    expect(fn2(0xbad, iid, &result) == E_INVALIDARG, "failure preserved");
    expect(fn2(0x123, iid, nullptr) == S_FALSE, "null output preserved");
    expect(outer + inner == before, "no observation of failed or null output");
    creating = true;
    auto nested_fn = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(proxy, "NestedFactory")));
    expect(nested_fn(iid, &result) == S_OK, "nested creation return");
    creating = false;
    expect(nested == 1 && inner == 4, "factory inside wrapped CreateSwapChain observed");
    expect(MH_Uninitialize() == MH_OK, "MinHook cleanup");
    std::puts("PASS: proxy + system, aliased exports, signatures, failures, nested factory");
}
