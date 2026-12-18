#include "d3d12_upscale_test_utils.h"

#include <DirectXPackedVector.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <xess/xess_d3d12.h>

#include <array>
#include <bit>
#include <cstdio>
#include <filesystem>

namespace {

constexpr UINT kInputWidth = 1280;
constexpr UINT kInputHeight = 720;
constexpr auto kColorFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr auto kReadState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
constexpr auto kWriteState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;

struct XeSS {
    explicit XeSS(HMODULE library)
        : create(Load<decltype(create)>(library, "xessD3D12CreateContext")),
          destroy(Load<decltype(destroy)>(library, "xessDestroyContext")),
          version(Load<decltype(version)>(library, "xessGetVersion")),
          driver(Load<decltype(driver)>(library, "xessIsOptimalDriver")),
          get_resolution(Load<decltype(get_resolution)>(library, "xessGetOptimalInputResolution")),
          init(Load<decltype(init)>(library, "xessD3D12Init")),
          execute(Load<decltype(execute)>(library, "xessD3D12Execute")) {}

    bool Loaded() const {
        return create && destroy && version && driver && get_resolution && init && execute;
    }

    decltype(&xessD3D12CreateContext) create;
    decltype(&xessDestroyContext) destroy;
    decltype(&xessGetVersion) version;
    decltype(&xessIsOptimalDriver) driver;
    decltype(&xessGetOptimalInputResolution) get_resolution;
    decltype(&xessD3D12Init) init;
    decltype(&xessD3D12Execute) execute;

private:
    template <typename Function>
    static Function Load(HMODULE library, const char* name) {
        return reinterpret_cast<Function>(GetProcAddress(library, name));
    }
};

bool Check(xess_result_t result, const char* operation) {
    if (result == XESS_RESULT_SUCCESS) return true;
    std::fprintf(stderr, "%s: XeSS result %d\n", operation, static_cast<int>(result));
    return false;
}

ComPtr<ID3D12Device> OpenDevice() {
    ComPtr<IDXGIFactory6> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return {};
    for (UINT index = 0; ; ++index) {
        ComPtr<IDXGIAdapter1> adapter;
        const auto status = factory->EnumAdapterByGpuPreference(
            index, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter));
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(status) || FAILED(adapter->GetDesc1(&desc))) return {};
        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
        ComPtr<ID3D12Device> device;
        if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0,
                                        IID_PPV_ARGS(&device)))) {
            std::printf("Adapter: %ls\n", desc.Description);
            return device;
        }
    }
}

bool RunFrames(ID3D12Device* device, const XeSS& xess, xess_context_handle_t context,
               xess_2d_t resolution) {
    const auto input = [&](DXGI_FORMAT format) {
        return Resource(device, Texture(kInputWidth, kInputHeight, format),
                        D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST);
    };
    const auto color = input(kColorFormat);
    const auto depth = input(DXGI_FORMAT_R32_FLOAT);
    const auto motion = input(DXGI_FORMAT_R16G16_FLOAT);
    const auto output_desc = Texture(resolution.x, resolution.y, kColorFormat,
                                     D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    const auto output = Resource(device, output_desc, D3D12_HEAP_TYPE_DEFAULT, kWriteState);
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 bytes = 0;
    device->GetCopyableFootprints(&output_desc, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
    const auto readback = Resource(device, Buffer(bytes), D3D12_HEAP_TYPE_READBACK,
                                   D3D12_RESOURCE_STATE_COPY_DEST);
    if (!color || !depth || !motion || !output || !readback) return false;

    const D3D12_COMMAND_QUEUE_DESC queue_desc{D3D12_COMMAND_LIST_TYPE_DIRECT};
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;
    if (FAILED(device->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&queue))) ||
        FAILED(device->CreateCommandAllocator(queue_desc.Type, IID_PPV_ARGS(&allocator))) ||
        FAILED(device->CreateCommandList(0, queue_desc.Type, allocator.Get(), nullptr, IID_PPV_ARGS(&list))) ||
        FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)))) return false;

    constexpr UINT kStepX = 64;
    constexpr UINT kStepY = 32;
    struct Jitter { float x, y; };
    constexpr std::array jitters{Jitter{0.0f, -1.0f / 6.0f}, Jitter{-0.25f, 1.0f / 6.0f},
                                 Jitter{0.25f, -7.0f / 18.0f}, Jitter{-0.375f, -1.0f / 18.0f}};

    for (UINT index = 0; index < jitters.size(); ++index) {
        const bool reset = index == 0 || index == jitters.size() - 1;
        const UINT offset = reset ? 0 : index;
        const auto jitter = jitters[index];
        ComPtr<ID3D12Resource> color_upload, depth_upload, motion_upload;
        if (index != 0) {
            if (FAILED(allocator->Reset()) || FAILED(list->Reset(allocator.Get(), nullptr))) return false;
            Transition(list.Get(), color.Get(), kReadState, D3D12_RESOURCE_STATE_COPY_DEST);
            Transition(list.Get(), motion.Get(), kReadState, D3D12_RESOURCE_STATE_COPY_DEST);
        } else if (!Upload(device, list.Get(), depth.Get(), depth_upload, [](UINT, UINT) {
                       return std::bit_cast<uint32_t>(0.25f);
                   })) {
            return false;
        }
        // Move the red quadrant, including the jitter in the sampled color only.
        if (!Upload(device, list.Get(), color.Get(), color_upload, [&](UINT x, UINT y) {
                const float edge_x = float(kInputWidth / 2 + offset * kStepX) + 0.35f + jitter.x;
                const float edge_y = float(kInputHeight / 2 + offset * kStepY) + 0.35f + jitter.y;
                return float(x) + 0.5f < edge_x && float(y) + 0.5f < edge_y
                    ? 0xff2040c0u : 0xff20c040u;
            }) ||
            !Upload(device, list.Get(), motion.Get(), motion_upload, [reset](UINT, UINT) {
                using DirectX::PackedVector::XMConvertFloatToHalf;
                const uint32_t x = XMConvertFloatToHalf(reset ? 0.0f : -float(kStepX));
                const uint32_t y = XMConvertFloatToHalf(reset ? 0.0f : -float(kStepY));
                return x | (y << 16);
            })) return false;

        xess_d3d12_execute_params_t frame{};
        frame.pColorTexture = color.Get();
        frame.pDepthTexture = depth.Get();
        frame.pVelocityTexture = motion.Get();
        frame.pOutputTexture = output.Get();
        frame.jitterOffsetX = jitter.x;
        frame.jitterOffsetY = jitter.y;
        frame.exposureScale = 1.0f;
        frame.resetHistory = reset;
        frame.inputWidth = kInputWidth;
        frame.inputHeight = kInputHeight;
        if (!Check(xess.execute(context, list.Get(), &frame), "Dispatch")) return false;

        Transition(list.Get(), output.Get(), kWriteState, D3D12_RESOURCE_STATE_COPY_SOURCE);
        const auto src = Location(output.Get());
        const auto dst = Location(readback.Get(), &footprint);
        list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
        Transition(list.Get(), output.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, kWriteState);
        if (FAILED(list->Close())) return false;
        ID3D12CommandList* lists[]{list.Get()};
        queue->ExecuteCommandLists(1, lists);
        const UINT64 completed_frame = index + 1;
        if (FAILED(queue->Signal(fence.Get(), completed_frame)) ||
            FAILED(fence->SetEventOnCompletion(completed_frame, nullptr)) ||
            FAILED(device->GetDeviceRemovedReason())) return false;

        void* data = nullptr;
        const D3D12_RANGE range{0, static_cast<SIZE_T>(bytes)}, none{};
        if (FAILED(readback->Map(0, &range, &data))) return false;
        const auto sample = [&](UINT x, UINT y) {
            const auto* pixel = static_cast<const uint8_t*>(data) + footprint.Offset
                + (y * resolution.y / kInputHeight) * footprint.Footprint.RowPitch
                + (x * resolution.x / kInputWidth) * 4;
            return std::array{pixel[0], pixel[1], pixel[2], pixel[3]};
        };
        const auto red = [](const auto& pixel) { return pixel[0] > 150 && pixel[1] < 105 && pixel[3] == 255; };
        const auto green = [](const auto& pixel) { return pixel[1] > 150 && pixel[0] < 105 && pixel[3] == 255; };
        const auto first_step = sample(kInputWidth / 2 + kStepX / 2, kInputHeight / 2 + kStepY / 2);
        const auto second_step = sample(kInputWidth / 2 + 3 * kStepX / 2, kInputHeight / 2 + 3 * kStepY / 2);
        const bool expected = red(sample(kInputWidth / 4, kInputHeight / 4)) &&
            green(sample(3 * kInputWidth / 4, 3 * kInputHeight / 4)) &&
            (offset >= 1 ? red(first_step) : green(first_step)) &&
            (offset >= 2 ? red(second_step) : green(second_step));
        std::printf("  Frame %u (%s), jitter [%+.4f,%+.4f], moving samples RG [%u,%u] [%u,%u]%s\n",
                    index + 1, reset ? "reset" : "history", jitter.x, jitter.y,
                    unsigned(first_step[0]), unsigned(first_step[1]), unsigned(second_step[0]),
                    unsigned(second_step[1]), expected ? "" : " (unexpected pixels)");
        readback->Unmap(0, &none);
        if (!expected) return false;
    }
    return true;
}

bool RunResolution(ID3D12Device* device, const XeSS& xess, xess_2d_t resolution,
                   xess_quality_settings_t quality) {
    xess_context_handle_t context{};
    if (!Check(xess.create(device, &context), "Create context")) return false;

    const auto run = [&] {
        const auto driver = xess.driver(context);
        if (driver == XESS_RESULT_WARNING_OLD_DRIVER) {
            std::puts("XeSS reports an older driver.");
        } else if (!Check(driver, "Check driver")) {
            return false;
        }
        xess_2d_t optimal{}, minimum{}, maximum{};
        if (!Check(xess.get_resolution(context, &resolution, quality, &optimal, &minimum, &maximum),
                   "Query input resolution")) return false;
        std::printf("XeSS-SR %ux%u -> %ux%u (optimal %ux%u, supported %ux%u to %ux%u)\n",
                    kInputWidth, kInputHeight, resolution.x, resolution.y, optimal.x, optimal.y,
                    minimum.x, minimum.y, maximum.x, maximum.y);
        if (optimal.x != kInputWidth || optimal.y != kInputHeight) return false;

        xess_d3d12_init_params_t settings{};
        settings.outputResolution = resolution;
        settings.qualitySetting = quality;
        settings.initFlags = XESS_INIT_FLAG_INVERTED_DEPTH | XESS_INIT_FLAG_LDR_INPUT_COLOR;
        return Check(xess.init(context, &settings), "Initialize context") &&
            RunFrames(device, xess, context, resolution);
    };
    const bool passed = run();
    return Check(xess.destroy(context), "Destroy context") && passed;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc != 2 || !std::filesystem::path(argv[1]).is_absolute()) return 1;
    HMODULE library = LoadLibraryExW(argv[1], nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!library) {
        std::fprintf(stderr, "XeSS library load error: %lu\n", GetLastError());
        return 2;
    }
    const XeSS xess(library);
    xess_version_t version{};
    if (!xess.Loaded() || !Check(xess.version(&version), "Get runtime version")) {
        FreeLibrary(library);
        return 3;
    }
    std::printf("XeSS-SR runtime %u.%u.%u\n", version.major, version.minor, version.patch);

    ComPtr<ID3D12Debug> debug;
    if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)))) debug->EnableDebugLayer();
    const auto device = OpenDevice();
    ComPtr<ID3D12InfoQueue> messages;
    if (device && SUCCEEDED(device.As(&messages))) {
        D3D12_MESSAGE_SEVERITY severity[]{D3D12_MESSAGE_SEVERITY_CORRUPTION, D3D12_MESSAGE_SEVERITY_ERROR};
        D3D12_INFO_QUEUE_FILTER filter{};
        filter.AllowList.NumSeverities = ARRAYSIZE(severity);
        filter.AllowList.pSeverityList = severity;
        messages->AddStorageFilterEntries(&filter);
        messages->ClearStoredMessages();
    }
    const bool passed = device &&
        RunResolution(device.Get(), xess, {1920, 1080}, XESS_QUALITY_SETTING_ULTRA_QUALITY) &&
        RunResolution(device.Get(), xess, {2560, 1440}, XESS_QUALITY_SETTING_BALANCED);
    FreeLibrary(library);
    if (messages && messages->GetNumStoredMessages() != 0) {
        std::fprintf(stderr, "The D3D12 debug layer reported %llu errors.\n",
                     messages->GetNumStoredMessages());
        return 4;
    }
    if (!passed) return 5;
    std::puts("PASS: XeSS-SR produced valid output with motion, jitter and history resets at both resolutions.");
    return 0;
}
