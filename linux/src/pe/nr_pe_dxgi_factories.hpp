#pragma once

#include <windows.h>
#include <unknwn.h>
#include "MinHook.h"

#include <array>
#include <string>

namespace nr::pe::dxgi {

// OptiScaler can hook its proxy exports while calling system DXGI internally.
// Observe both boundaries: the proxy's factory/swap chain need not be the objects
// whose Present the menu sees. No probe device or factory is created here.
using FactoryObserver = void (*)(IUnknown*);
inline FactoryObserver factory_observer = nullptr;
struct FactoryHook { void* target = nullptr; void* original = nullptr; };
inline std::array<FactoryHook, 6> factory_hooks{};

template <size_t N> HRESULT WINAPI create_factory(REFIID iid, void** out) {
    using Fn = HRESULT(WINAPI*)(REFIID, void**);
    const HRESULT hr = reinterpret_cast<Fn>(factory_hooks[N].original)(iid, out);
    // A factory created inside a proxy's CreateSwapChain is needed too: its
    // inner swap chain may present later on a worker which never submits lists.
    if (SUCCEEDED(hr) && out && *out && factory_observer)
        factory_observer(static_cast<IUnknown*>(*out));
    return hr;
}
template <size_t N> HRESULT WINAPI create_factory2(UINT flags, REFIID iid, void** out) {
    using Fn = HRESULT(WINAPI*)(UINT, REFIID, void**);
    const HRESULT hr = reinterpret_cast<Fn>(factory_hooks[N].original)(flags, iid, out);
    if (SUCCEEDED(hr) && out && *out && factory_observer)
        factory_observer(static_cast<IUnknown*>(*out));
    return hr;
}

inline HMODULE loaded_system_dxgi() {
    wchar_t folder[MAX_PATH]{};
    const UINT n = GetSystemDirectoryW(folder, MAX_PATH);
    if (!n || n >= MAX_PATH) return nullptr;
    const std::wstring path = std::wstring(folder) + L"\\dxgi.dll";
    return GetModuleHandleW(path.c_str());
}

struct FactoryHookCounts { int game = 0; int system = 0; };
// InitializeASI calls this once, after MH_Initialize. Distinct trampolines are
// necessary for the two modules. Aliased exports must keep the first hook's
// original rather than chaining a detour back into itself.
inline FactoryHookCounts hook_factories(HMODULE game, HMODULE system, FactoryObserver observer) {
    factory_observer = observer;
    const char* names[] = {"CreateDXGIFactory", "CreateDXGIFactory1", "CreateDXGIFactory2"};
    void* detours[] = {
        reinterpret_cast<void*>(&create_factory<0>), reinterpret_cast<void*>(&create_factory<1>),
        reinterpret_cast<void*>(&create_factory2<2>), reinterpret_cast<void*>(&create_factory<3>),
        reinterpret_cast<void*>(&create_factory<4>), reinterpret_cast<void*>(&create_factory2<5>)};
    FactoryHookCounts counts;
    const HMODULE modules[] = {game, system};
    for (size_t m = 0; m < 2; ++m) {
        if (!modules[m]) continue;
        for (size_t e = 0; e < 3; ++e) {
            void* fn = reinterpret_cast<void*>(GetProcAddress(modules[m], names[e]));
            if (!fn) continue;
            bool already = false;
            for (const auto& h : factory_hooks) if (h.target == fn) already = true;
            if (!already) {
                auto& h = factory_hooks[3 * m + e];
                if (MH_CreateHook(fn, detours[3 * m + e], &h.original) != MH_OK) continue;
                if (MH_EnableHook(fn) != MH_OK) { MH_RemoveHook(fn); h.original = nullptr; continue; }
                h.target = fn;
            }
            ++(m ? counts.system : counts.game);
        }
    }
    return counts;
}

}  // namespace nr::pe::dxgi
