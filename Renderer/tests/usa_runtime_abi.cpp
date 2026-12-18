#include <cstdio>
#include <filesystem>

#include <rex/system/gpu_plugin.h>
#include <rex/ui/d3d12/d3d12_presenter.h>
#include <rex/ui/d3d12/d3d12_provider.h>

int wmain(int argc, wchar_t** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    using rex::ui::d3d12::D3D12Presenter;
    using rex::ui::d3d12::D3D12Provider;
    auto provider = D3D12Provider::Create();
    if (!provider || !provider->GetDevice() || !provider->GetDirectQueue()) return 1;
    auto* device = provider->GetDevice();
    auto* queue = provider->GetDirectQueue();
    Microsoft::WRL::ComPtr<ID3D12Fence> fence;
    if (FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)))) return 2;
    if (queue->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT ||
        FAILED(queue->Signal(fence.Get(), 1)) ||
        FAILED(fence->SetEventOnCompletion(1, nullptr))) return 3;
    if (provider->GetViewDescriptorSize() !=
        device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV)) return 4;
    std::puts("PASS: USA D3D12 device, direct queue, descriptors and submission fence.");
    auto presenter = provider->CreatePresenter();
    if (!presenter) return 5;
    for (const uint32_t height : {1080u, 1440u}) {
        const uint32_t width = height * 16 / 9;
        bool surface_matched = false;
        presenter->RefreshGuestOutput(width, height, 16, 9, [&](auto& context) {
            const auto& d3d12_context = static_cast<const D3D12Presenter::D3D12GuestOutputRefreshContext&>(context);
            auto* texture = d3d12_context.resource_uav_capable();
            if (!texture) return false;
            const auto desc = texture->GetDesc();
            surface_matched = desc.Width == width && desc.Height == height &&
                              desc.Format == D3D12Presenter::kGuestOutputFormat &&
                              (desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
            // This benchmark checks the callback ABI without submitting a frame.
            return false;
        });
        if (!surface_matched) return 6;
        std::printf("PASS: USA D3D12 presenter callback received %ux%u.\n", width, height);
    }
    if (argc == 2) {
        using namespace rex::system;
        const std::filesystem::path path(argv[1]);
        if (!path.is_absolute()) return 7;
        const HMODULE plugin = LoadLibraryExW(path.c_str(), nullptr,
            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if (!plugin) {
            std::fprintf(stderr, "USA D3D12 plug-in load error: %lu\n", GetLastError());
            return 8;
        }
        const auto version = reinterpret_cast<GpuAbiVersionFn>(GetProcAddress(plugin, kGpuAbiVersionSymbol));
        const auto create = reinterpret_cast<GpuCreateFn>(GetProcAddress(plugin, kGpuCreateSymbol));
        if (!version || !create || version() != kGpuPluginAbiVersion) return 9;
        const GpuCreateInfo create_info{sizeof(GpuCreateInfo), "d3d12"};
        std::unique_ptr<IGraphicsSystem> graphics(create(kGpuPluginAbiVersion, &create_info));
        if (!graphics || graphics->has_presentation() || graphics->provider() ||
            graphics->presenter()) return 10;
        graphics.reset();
        FreeLibrary(plugin);
        std::puts("PASS: loaded and constructed the D3D12 plug-in beside the USA runtime.");
    }
    return 0;
}
