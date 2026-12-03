// Wine integration fixture: real PE session, background builds and installed models.
// Usage: network_switch_recovery.exe --config-only |
//        [--matching-int4 | --exhausted | --device-lost] <private installed root>
#include "nr_control_pages.hpp"
#include "nr_pe_session.hpp"
#include "nrvk.hpp"
#include <cassert>
#include <chrono>
#include <mutex>
#include <thread>

extern "C" void nr_vk_load();

static void config_tests() {
    using namespace nr;
    ini_edit::Ini ini("network-switch-roundtrip.ini");
    ini.set("NRControl", "Layers", "0");
    ini.set("Network", "Sound", "0");
    ini.set("Network", "Model", "CC_SMALL_FP8");
    // Sections can be out of numerical order; the first numbered layer is active.
    ini.set("Layer7", "Network", "CC_SILVER_AARDWOLD");
    ini.set("Layer2", "Network", "CC_SMALL_FP8_EXPERIMENTAL");
    ini.set("Layer2", "NRIntensity", "1.75");
    assert(control_ui::network_page_model(ini) == kSmallFp8Experimental);
    control_ui::select_network_model(ini, kSmallFp8Optimized);
    assert(ini.get("Layer2", "Network", "?").empty());
    assert(ini.get("Layer2", "NRIntensity", "") == "1.75");
    assert(ini.get("Layer7", "Network", "") == "CC_SILVER_AARDWOLD");
    assert(control_ui::network_page_model(ini) == kSmallFp8Optimized);
    ini.set("NRControl", "Layers", "1");
    ini.set("Layer2", "Network", "CC_SMALL_FP8_EXPERIMENTAL");
    control_ui::select_network_model(ini, kSilverAardwold);
    assert(ini.get("Layer2", "Network", "") == "CC_SMALL_FP8_EXPERIMENTAL");
    assert(ini.get("Layer7", "Network", "") == "CC_SILVER_AARDWOLD");
    assert(control_ui::network_page_model(ini) == kSilverAardwold);
    ini.save();
    ini_edit::Ini saved("network-switch-roundtrip.ini");
    assert(saved.refresh());
    assert(saved.get("Layer2", "NRIntensity", "") == "1.75");

    pe::NetworkSwitch sw;
    sw.frame("network-switch-roundtrip.ini");
    for (int n : kNetworkOrder) if (n != kSmallFp8Experimental) sw.unavailable(n, "fixture model failure");
    sw.unavailable(kSmallFp8Experimental, "fixture model failure");
    assert(!sw.available(sw.frame("network-switch-roundtrip.ini"))); // exhausted, no phantom fallback
    sw.unavailable(kSmallFp8OptimizedPerformance, "");
    sw.set(kSmallFp8OptimizedPerformance);
    assert(sw.frame("network-switch-roundtrip.ini") == kSmallFp8OptimizedPerformance);
    // The legacy model must find a usable choice even when its preferred four failed.
    sw.unavailable(kSmallFp8Experimental, "");
    sw.set(kSmallFp8Experimental);
    sw.unavailable(kSmallFp8Experimental, "fixture legacy failure");
    assert(sw.frame("network-switch-roundtrip.ini") == kSmallFp8OptimizedPerformance);
    sw.unavailable(kSmallFp8, "");
    sw.set(kSmallFp8);
    saved.refresh();
    saved.set("Network", "Model", "CC_SMALL_FP8_OPTIMIZED");
    saved.set("CC_SMALL_FP8_OPTIMIZED", "Layers", "3");
    saved.save();
    assert(sw.frame("network-switch-roundtrip.ini") == kSmallFp8OptimizedPerformance);
    std::remove("network-switch-roundtrip.ini");
    bool lost = false, oom = false;
    try { nrvk::check(VK_ERROR_DEVICE_LOST, "fixture"); } catch (const nrvk::DeviceLostError&) { lost = true; }
    try { nrvk::check(VK_ERROR_OUT_OF_HOST_MEMORY, "fixture"); } catch (const std::bad_alloc&) { oom = true; }
    assert(lost && oom);
    std::puts("Network page, layer preservation, exhausted fallback and Vulkan failure types: PASS");
}

int main(int argc, char** argv) try {
    config_tests();
    if (argc == 2 && std::string(argv[1]) == "--config-only") return 0;
    const bool matching = argc == 3 && std::string(argv[1]) == "--matching-int4";
    const bool exhausted = argc == 3 && std::string(argv[1]) == "--exhausted";
    const bool lost = argc == 3 && std::string(argv[1]) == "--device-lost";
    if (argc != 2 && !matching && !exhausted && !lost) throw std::runtime_error("expected private installed root");
    const char* root = argv[argc - 1];
    if (exhausted) _putenv_s("NR_TEST_FAULT", "net_build:*");
    if (lost) _putenv_s("NR_TEST_FAULT", "net_device_lost:@1");
    nr_vk_load();
    nrvk::Context ctx;
    ctx.create();
    std::mutex queue;
    ctx.queue_lock = [&] { queue.lock(); };
    ctx.queue_unlock = [&] { queue.unlock(); };
    constexpr uint32_t w = 376, h = 212;
    auto image = ctx.image(w, h, VK_FORMAT_R16G16B16A16_SFLOAT, true, true, true);
    std::vector<uint16_t> pixels(size_t(w) * h * 4, 0x3800); // finite, neutral input
    ctx.upload(image, pixels.data(), pixels.size() * 2);
    ctx.transition(image, VK_IMAGE_LAYOUT_GENERAL);
    VkCommandPool pool{};
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; pi.queueFamilyIndex = ctx.family;
    NRVK_CHECK(vkCreateCommandPool(ctx.device, &pi, nullptr, &pool));
    VkCommandBuffer cmd{};
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = pool; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ai.commandBufferCount = 1;
    NRVK_CHECK(vkAllocateCommandBuffers(ctx.device, &ai, &cmd));
    VkFence fence{};
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    NRVK_CHECK(vkCreateFence(ctx.device, &fi, nullptr, &fence));
    {
        nr::pe::Session session(root);
        session.set_vulkan_queue(ctx.queue, ctx.family);
        session.set_queue_lock(ctx.queue_lock, ctx.queue_unlock);
        const nr::pe::DeviceHandles handles{ctx.instance, ctx.physical, ctx.device};
        nr::pe::Session::VulkanFrame frame;
        frame.colour = image.handle; frame.colour_layout = VK_IMAGE_LAYOUT_GENERAL;
        frame.colour_format = image.format; frame.width = w; frame.height = h;
        frame.in_place = true;
        nr::Controls controls;
        auto pump = [&] {
            NRVK_CHECK(vkResetCommandPool(ctx.device, pool, 0));
            VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            NRVK_CHECK(vkBeginCommandBuffer(cmd, &bi));
            const auto result = session.run_vulkan(handles, cmd, frame, controls);
            NRVK_CHECK(vkEndCommandBuffer(cmd));
            VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount = 1; si.pCommandBuffers = &cmd;
            ctx.submit(si, fence);
            NRVK_CHECK(vkWaitForFences(ctx.device, 1, &fence, VK_TRUE, UINT64_MAX));
            NRVK_CHECK(vkResetFences(ctx.device, 1, &fence));
            return result != VK_NULL_HANDLE;
        };
        auto wait_for = [&](int n) {
            const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(60);
            while (std::chrono::steady_clock::now() < limit) {
                const bool ran = pump();
                if (session.failed()) throw std::runtime_error("session latched: " + session.status());
                if (ran && session.state().running_net == n) {
                    std::printf("Serving %s\n", nr::network_label(n));
                    return;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            throw std::runtime_error("network switch timed out: " + session.status());
        };
        nr::ini_edit::Ini settings(std::filesystem::path(root) / "dlssnr-amd.ini");
        settings.refresh();
        settings.set("Network", "Sound", "0");
        settings.set("Network", "Memory Guard", "0");
        settings.set("Network", "Residency", "resident");
        settings.set("CC_SMALL_FP8_OPTIMIZED", "Layers", "3");
        auto select = [&](int n) {
            nr::control_ui::select_network_model(settings, n);
            settings.save();
            session.set_call_network(nr::network_choice(settings.get("Layer1", "Network", "")));
        };
        select(nr::kSmallFp8Optimized);
        if (exhausted || lost) {
            const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(20);
            bool done = false;
            while (!done && std::chrono::steady_clock::now() < limit) {
                pump();
                const auto state = session.state();
                done = lost ? session.failed() : std::all_of(std::begin(state.unavailable),
                    std::end(state.unavailable), [](const std::string& s) { return !s.empty(); });
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            assert(done);
            assert(session.failed() == lost);
            for (int i = 0; i < 100; ++i) { assert(!pump()); assert(!session.state().building); }
            std::puts(lost ? "Device loss stops the session: PASS" : "All builds rejected without retry loop or session failure: PASS");
        } else {
            const int optimized = matching ? nr::kSmallFp8OptimizedUltra : nr::kSmallFp8OptimizedPerformance;
            wait_for(optimized);
            const auto why = session.state().unavailable[nr::kSmallFp8OptimizedUltra];
            if (matching) assert(why.empty());
            else {
                assert(why.find("CC_SMALL_FP8_OPTIMIZED_INT4") != std::string::npos);
                assert(why.find("another model") != std::string::npos);
            }
            select(nr::kSmallFp8);
            wait_for(nr::kSmallFp8);
            // Break a different pack only after availability was checked: exercise an
            // actual failed background build, then switching back to a resident model.
            const auto model = std::filesystem::path(root) / "dlssnr-amd/CC_SMALL_FP8_EXPERIMENTAL.bin";
            const auto backup = model.string() + ".fixture-backup";
            std::filesystem::rename(model, backup);
            { std::ofstream bad(model, std::ios::binary); bad << "invalid fixture pack"; }
            select(nr::kSmallFp8Experimental);
            const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(30);
            while (session.state().unavailable[nr::kSmallFp8Experimental].empty() &&
                   !session.failed() && std::chrono::steady_clock::now() < limit) {
                pump(); std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            std::filesystem::remove(model);
            std::filesystem::rename(backup, model);
            assert(!session.failed());
            assert(!session.state().unavailable[nr::kSmallFp8Experimental].empty());
            select(nr::kSmallFp8);
            wait_for(nr::kSmallFp8);
            select(nr::kSmallFp8Optimized);
            wait_for(optimized);
        }
        assert(session.wait_idle());
    }
    vkDestroyFence(ctx.device, fence, nullptr);
    vkDestroyCommandPool(ctx.device, pool, nullptr);
    ctx.destroy(image);
    if (ctx.pipeline_cache) vkDestroyPipelineCache(ctx.device, ctx.pipeline_cache, nullptr);
    // The plugin borrows the device, so its lazy import table deliberately has
    // no destroy-device/instance entries. Only this standalone fixture owns them.
    const auto vulkan = GetModuleHandleA("vulkan-1.dll");
    reinterpret_cast<PFN_vkDestroyDevice>(GetProcAddress(vulkan, "vkDestroyDevice"))(ctx.device, nullptr);
    reinterpret_cast<PFN_vkDestroyInstance>(GetProcAddress(vulkan, "vkDestroyInstance"))(ctx.instance, nullptr);
    std::puts("Network recovery fixture: PASS");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "FAIL: %s\n", e.what());
    return 1;
}
