// Build twice as nr_dxgi_proxy.dll / nr_dxgi_system.dll. The .def deliberately
// aliases CreateDXGIFactory and CreateDXGIFactory1 to exercise shared exports.
#include <windows.h>
#include <unknwn.h>

#ifdef NR_TEST_PROXY
static HRESULT inner(const char* name, UINT flags, REFIID iid, void** out) {
    const HMODULE dll = GetModuleHandleW(L"nr_dxgi_system.dll");
    void* fn = reinterpret_cast<void*>(GetProcAddress(dll, name));
    if (flags) return reinterpret_cast<HRESULT(WINAPI*)(UINT, REFIID, void**)>(fn)(flags, iid, out);
    return reinterpret_cast<HRESULT(WINAPI*)(REFIID, void**)>(fn)(iid, out);
}
#endif

extern "C" HRESULT WINAPI FakeFactory(REFIID iid, void** out) {
    if (iid.Data1 == 0xbad) return E_NOINTERFACE;
#ifdef NR_TEST_PROXY
    const HRESULT hr = inner("CreateDXGIFactory1", 0, iid, out);
    if (FAILED(hr)) return hr;
    if (out) *out = reinterpret_cast<void*>(0x2222);
#else
    if (out) *out = reinterpret_cast<void*>(0x1111);
#endif
    return S_OK;
}
extern "C" HRESULT WINAPI FakeFactory2(UINT flags, REFIID iid, void** out) {
    if (flags != 0x123 || iid.Data1 != 0x456) return E_INVALIDARG;
#ifdef NR_TEST_PROXY
    const HRESULT hr = inner("CreateDXGIFactory2", flags, iid, out);
    if (FAILED(hr)) return hr;
    if (out) *out = reinterpret_cast<void*>(0x2222);
#else
    if (out) *out = reinterpret_cast<void*>(0x1111);
#endif
    return S_FALSE;   // a successful HRESULT other than S_OK still observes the factory
}
extern "C" __declspec(dllexport) HRESULT WINAPI NestedFactory(REFIID iid, void** out) {
#ifdef NR_TEST_PROXY
    // Represents a factory created inside a wrapper's CreateSwapChain call.
    return inner("CreateDXGIFactory1", 0, iid, out);
#else
    return FakeFactory(iid, out);
#endif
}
