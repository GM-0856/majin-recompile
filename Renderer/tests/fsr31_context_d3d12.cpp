#include <DirectXPackedVector.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <cstdio>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>

#include <ffx_api/ffx_api.h>
#include <ffx_api/ffx_upscale.h>
#include <ffx_api/dx12/ffx_api_dx12.h>

#include "d3d12_upscale_test_utils.h"

namespace {

constexpr UINT kInputWidth = 1280, kInputHeight = 720;
constexpr UINT kOutputWidth = 1920, kOutputHeight = 1080;

bool RunFrames(ID3D12Device* device, ffxContext& context, decltype(&ffxDispatch) dispatch,
               decltype(&ffxQuery) query) {
    UINT render_width = 0, render_height = 0;
    ffxQueryDescUpscaleGetRenderResolutionFromQualityMode quality{};
    quality.header.type = FFX_API_QUERY_DESC_TYPE_UPSCALE_GETRENDERRESOLUTIONFROMQUALITYMODE;
    quality.qualityMode = FFX_UPSCALE_QUALITY_MODE_QUALITY;
    quality.displayWidth = kOutputWidth;
    quality.displayHeight = kOutputHeight;
    quality.pOutRenderWidth = &render_width;
    quality.pOutRenderHeight = &render_height;
    if (query(&context, &quality.header) != FFX_API_RETURN_OK ||
        render_width != kInputWidth || render_height != kInputHeight) return false;
    int32_t phases = 0;
    ffxQueryDescUpscaleGetJitterPhaseCount jitter_count{};
    jitter_count.header.type = FFX_API_QUERY_DESC_TYPE_UPSCALE_GETJITTERPHASECOUNT;
    jitter_count.renderWidth = kInputWidth;
    jitter_count.displayWidth = kOutputWidth;
    jitter_count.pOutPhaseCount = &phases;
    if (query(&context, &jitter_count.header) != FFX_API_RETURN_OK || phases < 2) return false;
    FfxApiFloatCoords2D jitter[2]{};
    for (int32_t i = 0; i < 2; ++i) {
        ffxQueryDescUpscaleGetJitterOffset offset{};
        offset.header.type = FFX_API_QUERY_DESC_TYPE_UPSCALE_GETJITTEROFFSET;
        offset.index = i;
        offset.phaseCount = phases;
        offset.pOutX = &jitter[i].x;
        offset.pOutY = &jitter[i].y;
        if (query(&context, &offset.header) != FFX_API_RETURN_OK ||
            !std::isfinite(jitter[i].x) || !std::isfinite(jitter[i].y)) return false;
    }

    const auto input = [&](DXGI_FORMAT format) {
        return Resource(device, Texture(kInputWidth, kInputHeight, format), D3D12_HEAP_TYPE_DEFAULT,
                        D3D12_RESOURCE_STATE_COPY_DEST);
    };
    const auto color = input(DXGI_FORMAT_R8G8B8A8_UNORM);
    const auto translated_color = input(DXGI_FORMAT_R8G8B8A8_UNORM);
    const auto depth = input(DXGI_FORMAT_R32_FLOAT);
    const auto motion = input(DXGI_FORMAT_R16G16_FLOAT);
    const auto translated_motion = input(DXGI_FORMAT_R16G16_FLOAT);
    const auto output_desc = Texture(kOutputWidth, kOutputHeight, DXGI_FORMAT_R8G8B8A8_UNORM,
                                     D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    const auto output = Resource(device, output_desc, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 bytes = 0;
    device->GetCopyableFootprints(&output_desc, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
    const auto readback = Resource(device, Buffer(bytes), D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
    if (!color || !translated_color || !depth || !motion || !translated_motion || !output || !readback) return false;

    D3D12_COMMAND_QUEUE_DESC queue_desc{};
    queue_desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;
    if (FAILED(device->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&queue))) ||
        FAILED(device->CreateCommandAllocator(queue_desc.Type, IID_PPV_ARGS(&allocator))) ||
        FAILED(device->CreateCommandList(0, queue_desc.Type, allocator.Get(), nullptr, IID_PPV_ARGS(&list))) ||
        FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)))) return false;

    constexpr int kShift = 64;
    const auto pixel_color = [](UINT x, int shift, float jitter_x) {
        return float(x) + 0.5f < float(kInputWidth / 2 + shift) + jitter_x ? 0xff2040c0u : 0xff20c040u;
    };
    ComPtr<ID3D12Resource> color_upload, translated_color_upload, depth_upload, motion_upload, translated_motion_upload;
    if (!Upload(device, list.Get(), color.Get(), color_upload,
                [&](UINT x, UINT) { return pixel_color(x, 0, jitter[0].x); }) ||
        !Upload(device, list.Get(), translated_color.Get(), translated_color_upload,
                [&](UINT x, UINT) { return pixel_color(x, kShift, jitter[1].x); }) ||
        !Upload(device, list.Get(), depth.Get(), depth_upload, [](UINT, UINT) { return 0x3e800000u; }) ||
        !Upload(device, list.Get(), motion.Get(), motion_upload, [](UINT, UINT) { return 0u; }) ||
        !Upload(device, list.Get(), translated_motion.Get(), translated_motion_upload,
                [kShift](UINT, UINT) {
                    return uint32_t(DirectX::PackedVector::XMConvertFloatToHalf(-float(kShift)));
                })) return false;

    ffxDispatchDescUpscale frame{};
    frame.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
    frame.commandList = list.Get();
    frame.depth = ffxApiGetResourceDX12(depth.Get());
    frame.output = ffxApiGetResourceDX12(output.Get(), FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
    frame.motionVectorScale = {1.0f, 1.0f};
    frame.renderSize = {kInputWidth, kInputHeight};
    frame.upscaleSize = {kOutputWidth, kOutputHeight};
    frame.frameTimeDelta = 1000.0f / 30.0f;
    frame.preExposure = 1.0f;
    frame.cameraNear = 0.1f;
    frame.cameraFar = 1000.0f;
    frame.cameraFovAngleVertical = 1.0472f;
    frame.viewSpaceToMetersFactor = 1.0f;
    const auto src = Location(output.Get()), dst = Location(readback.Get(), &footprint);

    for (UINT64 index = 1; index <= 2; ++index) {
        frame.reset = index == 1;
        frame.jitterOffset = jitter[index - 1];
        frame.color = ffxApiGetResourceDX12(frame.reset ? color.Get() : translated_color.Get());
        frame.motionVectors = ffxApiGetResourceDX12(frame.reset ? motion.Get() : translated_motion.Get());
        const auto result = dispatch(&context, &frame.header);
        if (result != FFX_API_RETURN_OK) {
            std::fprintf(stderr, "FSR dispatch error: %u\n", unsigned(result));
            return false;
        }
        Transition(list.Get(), output.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
        list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
        Transition(list.Get(), output.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        if (FAILED(list->Close())) return false;
        ID3D12CommandList* lists[]{list.Get()};
        queue->ExecuteCommandLists(1, lists);
        if (FAILED(queue->Signal(fence.Get(), index)) || FAILED(fence->SetEventOnCompletion(index, nullptr)) ||
            FAILED(device->GetDeviceRemovedReason())) return false;

        const D3D12_RANGE read_range{0, static_cast<SIZE_T>(bytes)}, none{};
        void* data = nullptr;
        if (FAILED(readback->Map(0, &read_range, &data))) return false;
        const auto* row = static_cast<const uint8_t*>(data) + (kOutputHeight / 2) * footprint.Footprint.RowPitch;
        const auto* left = row + (kOutputWidth / 4) * 4;
        const auto* boundary = row + (kOutputWidth / 2 + 3 * kShift / 4) * 4;
        const auto* right = row + (3 * kOutputWidth / 4) * 4;
        const bool shifted_edge = frame.reset ? boundary[1] > 160 : boundary[0] > 160;
        const bool expected = shifted_edge && left[0] > 160 && left[1] < 92 && right[1] > 160 && right[0] < 92;
        std::printf("Frame %llu (%s): moved-region RGB %u,%u,%u; jitter %.4f,%.4f\n",
                    static_cast<unsigned long long>(index), frame.reset ? "reset" : "history",
                    boundary[0], boundary[1], boundary[2], frame.jitterOffset.x, frame.jitterOffset.y);
        readback->Unmap(0, &none);
        if (!expected) return false;
        if (index < 2 && (FAILED(allocator->Reset()) || FAILED(list->Reset(allocator.Get(), nullptr)))) return false;
    }
    return true;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc != 2 || !std::filesystem::path(argv[1]).is_absolute()) return 1;
    HMODULE provider = LoadLibraryExW(argv[1], nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!provider) {
        std::fprintf(stderr, "FidelityFX library load error: %lu\n", GetLastError());
        return 2;
    }
    const auto create = reinterpret_cast<decltype(&ffxCreateContext)>(GetProcAddress(provider, "ffxCreateContext"));
    const auto query = reinterpret_cast<decltype(&ffxQuery)>(GetProcAddress(provider, "ffxQuery"));
    const auto dispatch = reinterpret_cast<decltype(&ffxDispatch)>(GetProcAddress(provider, "ffxDispatch"));
    const auto destroy = reinterpret_cast<decltype(&ffxDestroyContext)>(GetProcAddress(provider, "ffxDestroyContext"));
    if (!create || !query || !dispatch || !destroy) return 3;

    ComPtr<IDXGIFactory6> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return 4;
    ComPtr<ID3D12Device> device;
    for (UINT i = 0; ; ++i) {
        ComPtr<IDXGIAdapter1> adapter;
        const HRESULT hr = factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                                               IID_PPV_ARGS(&adapter));
        if (hr == DXGI_ERROR_NOT_FOUND) break;
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(hr) || FAILED(adapter->GetDesc1(&desc))) return 5;
        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
        if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)))) {
            std::printf("Adapter: %ls\n", desc.Description);
            break;
        }
    }
    if (!device) return 6;

    ffxCreateBackendDX12Desc backend{};
    backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;
    backend.device = device.Get();
    ffxCreateContextDescUpscale setup{};
    setup.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
    setup.header.pNext = &backend.header;
    setup.maxRenderSize = {kInputWidth, kInputHeight};
    setup.maxUpscaleSize = {kOutputWidth, kOutputHeight};
    setup.flags = FFX_UPSCALE_ENABLE_DEPTH_INVERTED | FFX_UPSCALE_ENABLE_AUTO_EXPOSURE;
    ffxContext context{};
    const auto result = create(&context, &setup.header, nullptr);
    if (result != FFX_API_RETURN_OK) {
        std::fprintf(stderr, "FSR context error: %u\n", unsigned(result));
        return 7;
    }
    ffxQueryGetProviderVersion version{};
    version.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
    const auto version_result = query(&context, &version.header);
    if (version_result == FFX_API_RETURN_OK && version.versionName) {
        std::printf("PASS: %s context, 1280x720 to 1920x1080\n", version.versionName);
    }
    const bool version_ok = version_result == FFX_API_RETURN_OK && version.versionName;
    const bool passed = version_ok && RunFrames(device.Get(), context, dispatch, query);
    const auto destroy_result = destroy(&context, nullptr);
    FreeLibrary(provider);
    if (!passed || destroy_result != FFX_API_RETURN_OK) return 8;
    std::puts("PASS: FSR 3.1 dispatched and produced valid color across two frames.");
    return 0;
}
