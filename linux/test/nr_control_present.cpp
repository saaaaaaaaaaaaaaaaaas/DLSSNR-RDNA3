// Standalone integration fixture. Run beside OptiScaler's dxgi.dll and the ASI,
// using a disposable Wine prefix with DXVK / vkd3d-proton. The main thread only
// presents: all command lists are submitted by workers. NR_PRESENT_UNDER=1 keeps
// the game's Present fallback from hiding a missing system-queue association.
// NR_CONTROL_OPEN=1 NR_CONTROL_DUMP=<file.ppm> captures the actual menu pixels.
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

template <class T> void drop(T*& p) { if (p) p->Release(); p = nullptr; }
void check(HRESULT hr, const char* where) {
    if (FAILED(hr)) { std::fprintf(stderr, "%s: %08lx\n", where, static_cast<unsigned long>(hr)); std::exit(1); }
}

struct Surface {
    HWND window{};
    IDXGISwapChain3* chain{};
    ID3D12CommandQueue* queue{};
    ID3D12CommandAllocator* allocator{};
    ID3D12GraphicsCommandList* list{};
    ID3D12DescriptorHeap* rtv{};
    ID3D12Fence* fence{};
    HANDLE event{};
    UINT64 tick{};

    void init(ID3D12Device* device, IDXGIFactory2* factory, int index) {
        window = CreateWindowExW(0, L"nr_control_present", L"NR Control presentation test", WS_OVERLAPPEDWINDOW,
                                  80 + index * 80, 80 + index * 80, 960, 640, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!window) std::exit(1);
        ShowWindow(window, SW_SHOWNOACTIVATE);
        D3D12_COMMAND_QUEUE_DESC qd{};
        check(device->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue)), "queue");
        check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)), "allocator");
        check(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator, nullptr, IID_PPV_ARGS(&list)), "list");
        check(list->Close(), "initial close");
        D3D12_DESCRIPTOR_HEAP_DESC hd{};
        hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors = 1;
        check(device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&rtv)), "RTV heap");
        check(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "fence");
        event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        DXGI_SWAP_CHAIN_DESC1 sd{};
        sd.Width = 960; sd.Height = 640; sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 2; sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        IDXGISwapChain1* sc = nullptr;
        check(factory->CreateSwapChainForHwnd(queue, window, &sd, nullptr, nullptr, &sc), "swap chain");
        check(sc->QueryInterface(IID_PPV_ARGS(&chain)), "swap chain 3"); drop(sc);
        std::printf("surface %d: chain %p, queue %p\n", index, static_cast<void*>(chain), static_cast<void*>(queue));
    }

    void wait() {
        if (fence->GetCompletedValue() >= tick) return;
        check(fence->SetEventOnCompletion(tick, event), "wait fence");
        if (WaitForSingleObject(event, 10000) != WAIT_OBJECT_0) { std::fprintf(stderr, "GPU timeout\n"); std::exit(1); }
    }
    void render(ID3D12Device* device, int index) {
        wait();
        ID3D12Resource* back = nullptr;
        check(chain->GetBuffer(chain->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&back)), "back buffer");
        check(allocator->Reset(), "allocator reset"); check(list->Reset(allocator, nullptr), "list reset");
        D3D12_RESOURCE_BARRIER b{};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource = back; b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT; b.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        list->ResourceBarrier(1, &b);
        const auto handle = rtv->GetCPUDescriptorHandleForHeapStart();
        device->CreateRenderTargetView(back, nullptr, handle);
        const float color[4] = {index ? 0.15f : 0.03f, 0.08f, index ? 0.03f : 0.2f, 1.f};
        list->ClearRenderTargetView(handle, color, 0, nullptr);
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET; b.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
        list->ResourceBarrier(1, &b); check(list->Close(), "list close");
        ID3D12CommandList* lists[] = {list};
        queue->ExecuteCommandLists(1, lists);
        check(queue->Signal(fence, ++tick), "signal"); wait(); drop(back);
    }
    // Read the buffer just presented, after the ASI's Present hook. This copy
    // also runs on a worker so it cannot seed the presenter's queue fallback.
    void capture(ID3D12Device* device, UINT index, const char* path) {
        ID3D12Resource* back = nullptr;
        check(chain->GetBuffer(index, IID_PPV_ARGS(&back)), "capture back buffer");
        const auto desc = back->GetDesc();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{}; UINT64 bytes{};
        device->GetCopyableFootprints(&desc, 0, 1, 0, &layout, nullptr, nullptr, &bytes);
        D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC rd{};
        rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; rd.Width = bytes; rd.Height = 1;
        rd.DepthOrArraySize = 1; rd.MipLevels = 1; rd.SampleDesc.Count = 1; rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        ID3D12Resource* read = nullptr;
        check(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST,
                                               nullptr, IID_PPV_ARGS(&read)), "capture allocation");
        check(allocator->Reset(), "capture allocator reset"); check(list->Reset(allocator, nullptr), "capture list reset");
        D3D12_RESOURCE_BARRIER b{}; b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource = back; b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT; b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
        list->ResourceBarrier(1, &b);
        D3D12_TEXTURE_COPY_LOCATION dst{}, src{};
        dst.pResource = read; dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dst.PlacedFootprint = layout;
        src.pResource = back; src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE; b.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
        list->ResourceBarrier(1, &b); check(list->Close(), "capture close");
        ID3D12CommandList* lists[] = {list}; queue->ExecuteCommandLists(1, lists);
        check(queue->Signal(fence, ++tick), "capture signal"); wait();
        void* data = nullptr; const D3D12_RANGE range{0, SIZE_T(bytes)};
        check(read->Map(0, &range, &data), "capture map");
        FILE* file = std::fopen(path, "wb"); if (!file) std::exit(1);
        std::fprintf(file, "P6\n%llu %u\n255\n", static_cast<unsigned long long>(desc.Width), desc.Height);
        std::vector<unsigned char> row(desc.Width * 3);
        for (UINT y = 0; y < desc.Height; ++y) {
            const auto* rgba = static_cast<const unsigned char*>(data) + layout.Offset + y * layout.Footprint.RowPitch;
            for (size_t x = 0; x < desc.Width; ++x) for (size_t c = 0; c < 3; ++c) row[x * 3 + c] = rgba[x * 4 + c];
            std::fwrite(row.data(), 1, row.size(), file);
        }
        std::fclose(file); const D3D12_RANGE none{0, 0}; read->Unmap(0, &none); drop(read); drop(back);
    }
    void finish() {
        check(queue->Signal(fence, ++tick), "finish signal"); wait();
        drop(chain); drop(list); drop(allocator); drop(rtv); drop(fence); drop(queue);
        CloseHandle(event); DestroyWindow(window);
    }
};

int main() {
    // Dynamic imports ensure OptiScaler loads first, as it does in a game.
    HMODULE dxgi = LoadLibraryW(L"dxgi.dll"), d3d12 = LoadLibraryW(L"d3d12.dll");
    if (!dxgi || !d3d12) { std::fprintf(stderr, "missing DXGI / D3D12\n"); return 1; }
    using FactoryFn = HRESULT(WINAPI*)(REFIID, void**);
    const auto create_factory = reinterpret_cast<FactoryFn>(reinterpret_cast<void*>(GetProcAddress(dxgi, "CreateDXGIFactory1")));
    const auto create_device = reinterpret_cast<PFN_D3D12_CREATE_DEVICE>(reinterpret_cast<void*>(GetProcAddress(d3d12, "D3D12CreateDevice")));
    if (!create_factory || !create_device) return 1;
    ID3D12Device* device = nullptr;
    check(create_device(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)), "D3D12 device");
    IDXGIFactory2* factory = nullptr;
    check(create_factory(IID_PPV_ARGS(&factory)), "factory");
    WNDCLASSEXW wc{}; wc.cbSize = sizeof wc; wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"nr_control_present";
    RegisterClassExW(&wc);
    Surface surfaces[2];
    for (int i = 0; i < 2; ++i) surfaces[i].init(device, factory, i);
    for (int frame = 0; frame < 400; ++frame) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        for (int i = 0; i < 2; ++i) {
            auto& s = surfaces[i];
            if (frame == 200) {
                check(s.queue->Signal(s.fence, ++s.tick), "resize signal"); s.wait();
                check(s.chain->ResizeBuffers(2, 1024, 720, DXGI_FORMAT_UNKNOWN, 0), "resize");
                std::printf("resized surface %d\n", i);
            }
            std::thread worker([&] { s.render(device, i); }); worker.join();
            const UINT shown = s.chain->GetCurrentBackBufferIndex();
            check(s.chain->Present(0, 0), "Present");
            if (frame == 300) {
                std::thread copy([&] { s.capture(device, shown, i ? "surface-1.ppm" : "surface-0.ppm"); }); copy.join();
            }
        }
        Sleep(25);
    }
    for (auto& s : surfaces) s.finish();
    drop(factory); drop(device);
    std::puts("PASS: two queues, Present-only thread, resize");
}
