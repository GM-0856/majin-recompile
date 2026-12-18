// Exercise the renderer's actual decode, upscale and HUD composite on D3D12.
#include <algorithm>
#include <array>
#include <chrono>
#include <string>
#include <vector>

#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#define FMT_HEADER_ONLY
#include <fmt/format.h>

#define REXGPU_WARN(...) fmt::print(__VA_ARGS__), fmt::print("\n")
#define REXGPU_INFO(...) fmt::print(__VA_ARGS__), fmt::print("\n")
#define REXCVAR_GET(name) std::string()

#include "d3d12_upscale_test_utils.h"

namespace rex::ui::d3d12::util {
const D3D12_HEAP_PROPERTIES kHeapPropertiesDefault{D3D12_HEAP_TYPE_DEFAULT};
const D3D12_HEAP_PROPERTIES kHeapPropertiesReadback{D3D12_HEAP_TYPE_READBACK};
void FillBufferResourceDesc(D3D12_RESOURCE_DESC& desc, UINT64 size, D3D12_RESOURCE_FLAGS flags) {
    desc = Buffer(size);
    desc.Flags = flags;
}
}

namespace rex::graphics::d3d12 {
struct TestProvider {
    ID3D12Device* device;
    ID3D12CommandQueue* queue;
    ID3D12Device* GetDevice() const { return device; }
    ID3D12CommandQueue* GetDirectQueue() const { return queue; }
};
struct D3D12CommandProcessor {
    TestProvider provider;
    const TestProvider& GetD3D12Provider() const { return provider; }
    void NotifyQueueOperationsDoneDirectly() {}
};
}

#include "../src/graphics/d3d12/scene_upscale_live.h"
#include "../src/graphics/d3d12/fsr31_scene_resolve.h"

namespace {

using rex::graphics::d3d12::FsrResolveMarker;
using rex::graphics::d3d12::MatchesPalHudOverlay;
using rex::graphics::d3d12::MatchesUsaHudPresentation;
using rex::graphics::d3d12::SceneUpscaleLive;
using rex::graphics::d3d12::SceneUpscaleSession;
using rex::graphics::d3d12::SceneUpscaler;

constexpr UINT kInputWidth = SceneUpscaleLive::kInputWidth;
constexpr UINT kInputHeight = SceneUpscaleLive::kInputHeight;
#ifdef MAJIN_HAS_XESS_SR
constexpr auto kProvider = SceneUpscaler::kXeSS;
constexpr auto kProviderName = "XeSS-SR";
#else
constexpr auto kProvider = SceneUpscaler::kFsr31;
constexpr auto kProviderName = "FSR 3.1";
#endif

constexpr std::array<FsrResolveMarker, 6> kPalOverlayTrace{{
    {893, 1, 897, 897}, {897, 0, 0, 0}, {921, 2, 922, 924},
    {929, 0, 0, 0}, {987, 0, 0, 0}, {988, 0, 0, 0},
}};
static_assert(MatchesPalHudOverlay(kPalOverlayTrace));
constexpr std::array<FsrResolveMarker, 6> kPalLongOverlayTrace{{
    {852, 1, 856, 856}, {856, 0, 0, 0}, {880, 2, 881, 884},
    {897, 0, 0, 0}, {972, 0, 0, 0}, {973, 0, 0, 0},
}};
static_assert(MatchesPalHudOverlay(kPalLongOverlayTrace));
constexpr std::array<FsrResolveMarker, 6> kPalMultipleOverlayReads{{
    {100, 1, 104, 104}, {104, 0, 0, 0}, {128, 5, 129, 143},
    {147, 0, 0, 0}, {271, 0, 0, 0}, {272, 0, 0, 0},
}};
static_assert(MatchesPalHudOverlay(kPalMultipleOverlayReads));
constexpr std::array<FsrResolveMarker, 6> kPalOverlayReadBeforeResolve{{
    {836, 1, 840, 840}, {840, 0, 0, 0}, {864, 5, 865, 878},
    {878, 0, 0, 0}, {999, 0, 0, 0}, {1000, 0, 0, 0},
}};
static_assert(MatchesPalHudOverlay(kPalOverlayReadBeforeResolve));
static_assert([] {
    auto trace = kPalOverlayTrace;
    trace[2].last_read = trace[3].after_draw + 1;
    return !MatchesPalHudOverlay(trace);
}());
static_assert([] {
    auto trace = kPalOverlayTrace;
    ++trace[5].after_draw;
    return !MatchesPalHudOverlay(trace);
}());
static_assert([] {
    auto trace = kPalOverlayTrace;
    trace[2].reads = 0;
    return !MatchesPalHudOverlay(trace);
}());
constexpr std::array<FsrResolveMarker, 5> kUsaHudPresentationTrace{{
    {639, 1, 643, 643}, {643, 0, 0, 0}, {671, 0, 0, 0},
    {721, 0, 0, 0}, {723, 0, 0, 0},
}};
static_assert(MatchesUsaHudPresentation(kUsaHudPresentationTrace, 723));
constexpr std::array<FsrResolveMarker, 5> kUsaLongPresentationTrace{{
    {434, 1, 438, 438}, {438, 0, 0, 0}, {466, 0, 0, 0},
    {523, 0, 0, 0}, {532, 0, 0, 0},
}};
static_assert(MatchesUsaHudPresentation(kUsaLongPresentationTrace, 532));
static_assert(!MatchesUsaHudPresentation(kUsaLongPresentationTrace, 533));
constexpr std::array<FsrResolveMarker, 5> kUsaPauseTrace{{
    {80, 1, 84, 84}, {84, 0, 0, 0}, {108, 0, 0, 0},
    {201, 0, 0, 0}, {214, 0, 0, 0},
}};
static_assert(!MatchesUsaHudPresentation(kUsaPauseTrace, 214));
static_assert([] {
    auto trace = kUsaHudPresentationTrace;
    trace[3].reads = 1;
    return !MatchesUsaHudPresentation(trace, 723);
}());

uint32_t TiledOffset(uint32_t x, uint32_t y) {
    const uint32_t major = ((x >> 5) + (y >> 5) * (kInputWidth >> 5)) << 9;
    const uint32_t minor = ((x & 7) + ((y & 14) << 2)) << 2;
    const uint32_t mixed = major + ((minor & ~15u) << 1) + (minor & 15) + ((y & 1) << 4);
    return ((mixed & ~511u) << 3) + ((y & 16) << 7) + ((mixed & 448) << 2) +
           (((((y & 8) >> 2) + (x >> 3)) & 3) << 6) + (mixed & 63);
}

bool CheckHudComposite(ID3D12Device* device, ID3D12GraphicsCommandList* list,
                       ID3D12CommandQueue* queue, ID3D12Fence* fence) {
    constexpr auto format = DXGI_FORMAT_R8G8B8A8_UNORM;
    constexpr auto default_heap = D3D12_HEAP_TYPE_DEFAULT;
    constexpr auto write = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    constexpr auto copy_dest = D3D12_RESOURCE_STATE_COPY_DEST;
    const auto before = Resource(device, Texture(8, 4, format), default_heap, copy_dest);
    const auto after = Resource(device, Texture(8, 4, format), default_heap, copy_dest);
    const auto scene = Resource(device, Texture(16, 8, format), default_heap, copy_dest);
    const auto output_desc = Texture(16, 8, format, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    const auto output = Resource(device, output_desc, default_heap, write);
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 bytes = 0;
    device->GetCopyableFootprints(&output_desc, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
    const auto readback = Resource(device, Buffer(bytes), D3D12_HEAP_TYPE_READBACK, copy_dest);
    if (!before || !after || !scene || !output || !readback) return false;

    constexpr uint32_t original = 0xff406080u;
    constexpr uint32_t reconstructed = 0xff788ca0u;
    constexpr std::array native{original, 0xff020202u, 0xff925838u, 0xff203040u};
    ComPtr<ID3D12Resource> before_upload, after_upload, scene_upload;
    if (!Upload(device, list, before.Get(), before_upload, [](UINT, UINT) { return original; }) ||
        !Upload(device, list, after.Get(), after_upload, [&](UINT x, UINT) { return native[x / 2]; }) ||
        !Upload(device, list, scene.Get(), scene_upload, [](UINT, UINT) { return reconstructed; })) {
        return false;
    }

    ComPtr<ID3D12RootSignature> root;
    ComPtr<ID3D12PipelineState> pipeline;
    ComPtr<ID3D12DescriptorHeap> heap;
    constexpr auto composite = kMajinFsrSceneComposite;
    if (FAILED(device->CreateRootSignature(0, composite, sizeof(kMajinFsrSceneComposite),
                                           IID_PPV_ARGS(&root)))) return false;
    D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline_desc{};
    pipeline_desc.pRootSignature = root.Get();
    pipeline_desc.CS = {composite, sizeof(kMajinFsrSceneComposite)};
    const D3D12_DESCRIPTOR_HEAP_DESC heap_desc{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 6,
        D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
    if (FAILED(device->CreateComputePipelineState(&pipeline_desc, IID_PPV_ARGS(&pipeline))) ||
        FAILED(device->CreateDescriptorHeap(&heap_desc, IID_PPV_ARGS(&heap)))) return false;
    auto cpu = heap->GetCPUDescriptorHandleForHeapStart();
    const auto increment = device->GetDescriptorHandleIncrementSize(heap_desc.Type);
    for (auto* image : {before.Get(), after.Get(), scene.Get()}) {
        device->CreateShaderResourceView(image, nullptr, cpu);
        cpu.ptr += increment;
    }
    cpu.ptr += 2 * increment;
    device->CreateUnorderedAccessView(output.Get(), nullptr, nullptr, cpu);

    ID3D12DescriptorHeap* heaps[]{heap.Get()};
    const uint32_t params[]{8, 4, 16, 8, 0, 0, 0};
    list->SetDescriptorHeaps(1, heaps);
    list->SetComputeRootSignature(root.Get());
    list->SetPipelineState(pipeline.Get());
    list->SetComputeRoot32BitConstants(0, ARRAYSIZE(params), params, 0);
    list->SetComputeRootDescriptorTable(1, heap->GetGPUDescriptorHandleForHeapStart());
    list->Dispatch(2, 1, 1);
    Transition(list, output.Get(), write, D3D12_RESOURCE_STATE_COPY_SOURCE);
    const auto src = Location(output.Get()), dst = Location(readback.Get(), &footprint);
    list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    if (FAILED(list->Close())) return false;
    ID3D12CommandList* commands[]{list};
    queue->ExecuteCommandLists(1, commands);
    if (FAILED(queue->Signal(fence, 1)) || FAILED(fence->SetEventOnCompletion(1, nullptr)) ||
        FAILED(device->GetDeviceRemovedReason())) return false;

    void* mapped = nullptr;
    const D3D12_RANGE range{0, static_cast<SIZE_T>(bytes)}, none{};
    if (FAILED(readback->Map(0, &range, &mapped))) return false;
    const auto* pixels = static_cast<const uint32_t*>(mapped);
    const bool correct = pixels[1] == reconstructed && pixels[5] == native[1] &&
                         pixels[9] == native[2] && pixels[13] == native[3];
    std::printf("Tutorial composite: scene=%08x dark panel=%08x illustration=%08x translucent panel=%08x\n",
                pixels[1], pixels[5], pixels[9], pixels[13]);
    readback->Unmap(0, &none);
    return correct;
}

bool CheckOutput(ID3D12Device* device, uint32_t width, uint32_t height) {
    using rex::graphics::d3d12::D3D12CommandProcessor;
    constexpr uint32_t slot_bytes = 4 * 1024 * 1024;
    constexpr auto write = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    constexpr auto read = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    constexpr auto dst = D3D12_RESOURCE_STATE_COPY_DEST;
    constexpr auto default_heap = D3D12_HEAP_TYPE_DEFAULT;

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
    const auto submit = [&](uint64_t value) {
        if (FAILED(list->Close())) return false;
        ID3D12CommandList* commands[]{list.Get()};
        queue->ExecuteCommandLists(1, commands);
        return SUCCEEDED(queue->Signal(fence.Get(), value)) &&
               SUCCEEDED(fence->SetEventOnCompletion(value, nullptr)) &&
               SUCCEEDED(device->GetDeviceRemovedReason());
    };
    const auto reset = [&] {
        return SUCCEEDED(allocator->Reset()) && SUCCEEDED(list->Reset(allocator.Get(), nullptr));
    };
    // The original compositor leaked a deliberately brighter reconstruction
    // through the guest's dark panel, illustration and preblended transparency.
    if (!CheckHudComposite(device, list.Get(), queue.Get(), fence.Get()) || !reset()) return false;

    const auto packed = Resource(device, Buffer(2 * slot_bytes), default_heap, dst);
    const auto upload = Resource(device, Buffer(2 * slot_bytes), D3D12_HEAP_TYPE_UPLOAD,
                                 D3D12_RESOURCE_STATE_GENERIC_READ);
    const auto depth = Resource(device, Texture(kInputWidth, kInputHeight, DXGI_FORMAT_R32_FLOAT,
                                D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS), default_heap, dst);
    const auto motion = Resource(device, Texture(kInputWidth, kInputHeight, DXGI_FORMAT_R16G16_FLOAT,
                                 D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS), default_heap, dst);
    if (!packed || !upload || !depth || !motion) return false;
    const D3D12_RANGE none{};
    void* mapped = nullptr;
    if (FAILED(upload->Map(0, &none, &mapped))) return false;
    auto* words = static_cast<uint32_t*>(mapped);
    for (uint32_t y = 0; y < kInputHeight; ++y) {
        for (uint32_t x = 0; x < kInputWidth; ++x) {
            const auto offset = TiledOffset(x, y) / 4;
            const bool in_hud = x >= 160 && x < 480 && y >= 80 && y < 240;
            words[offset] = 0xffb07040u;
            words[offset + slot_bytes / 4] = in_hud ? 0xff20c0d0u : words[offset];
        }
    }
    upload->Unmap(0, nullptr);
    list->CopyBufferRegion(packed.Get(), 0, upload.Get(), 0, 2 * slot_bytes);
    ComPtr<ID3D12Resource> depth_upload, motion_upload;
    if (!Upload(device, list.Get(), depth.Get(), depth_upload, [](UINT, UINT) { return 0x3e800000u; }) ||
        !Upload(device, list.Get(), motion.Get(), motion_upload, [](UINT, UINT) { return 0u; })) return false;
    Transition(list.Get(), depth.Get(), read, write);
    Transition(list.Get(), motion.Get(), read, write);
    if (!submit(2)) return false;

    D3D12CommandProcessor processor{{device, queue.Get()}};
    SceneUpscaleSession session(kProvider);
    const auto desc = Texture(width, height, DXGI_FORMAT_R8G8B8A8_UNORM);
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 bytes = 0;
    device->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
    const auto readback = Resource(device, Buffer(bytes), D3D12_HEAP_TYPE_READBACK, dst);
    if (!readback) return false;
    const auto target = Location(readback.Get(), &footprint);
    // Exercise the allocator ring, a skipped frame, and a HUD toggle in both directions.
    uint64_t completed = 2;
    for (const uint64_t frame : {1u, 2u, 3u, 4u, 6u, 7u, 8u, 9u}) {
#if defined(MAJIN_HAS_FSR31_PROBE) && defined(MAJIN_HAS_XESS_SR)
        const auto mode = frame < 3 || frame >= 8 ? SceneUpscaler::kFsr31 :
            frame == 6 ? SceneUpscaler::kOff : SceneUpscaler::kXeSS;
        if (frame == 3 && (session.Switch(mode, device, width, height, [] { return false; }) != "queue" ||
                          session.mode() != SceneUpscaler::kFsr31)) return false;
        if (session.Switch(mode, device, width, height, [&] {
                return fence->GetCompletedValue() >= completed;
            }) != "applied" || session.mode() != mode) return false;
        if (mode == SceneUpscaler::kOff) {
            if (session.effect()) return false;
            continue;
        }
#endif
        auto& live = session.GetOrCreate();
        const bool show_hud = (frame & 1) != 0;
        SceneUpscaleLive::PackedColors colors{packed.Get(), 0, show_hud ? slot_bytes : 0,
                                              slot_bytes, slot_bytes, 0};
        auto* output = live.Render(processor, colors, depth.Get(), motion.Get(), frame,
                                   width, height, false, live.JitterForFrame(frame));
        if (!output || output->GetDesc().Width != width || output->GetDesc().Height != height || !reset()) return false;
        const auto jitter = live.JitterForFrame(frame);
        const uint64_t phases = width == 1920 ? 18 : 32;
        const auto repeated = live.JitterForFrame(frame + phases);
        if (jitter != repeated || std::abs(jitter[0]) > 0.5f || std::abs(jitter[1]) > 0.5f) return false;
        if (frame <= 2) {
            const std::array<float, 2> expected = frame == 1 ?
                std::array<float, 2>{0.0f, -1.0f / 6.0f} : std::array<float, 2>{-0.25f, 1.0f / 6.0f};
            if (std::abs(jitter[0] - expected[0]) > 1e-5f ||
                std::abs(jitter[1] - expected[1]) > 1e-5f) return false;
        }
        Transition(list.Get(), output, read, D3D12_RESOURCE_STATE_COPY_SOURCE);
        const auto src = Location(output);
        list->CopyTextureRegion(&target, 0, 0, 0, &src, nullptr);
        Transition(list.Get(), output, D3D12_RESOURCE_STATE_COPY_SOURCE, read);
        if (!submit(frame + 2)) return false;
        completed = frame + 2;
        const D3D12_RANGE range{0, static_cast<SIZE_T>(bytes)};
        mapped = nullptr;
        if (FAILED(readback->Map(0, &range, &mapped))) return false;
        const auto sample = [&](uint32_t x, uint32_t y) {
            return static_cast<const uint8_t*>(mapped) + y * footprint.Footprint.RowPitch + x * 4;
        };
        const auto* hud = sample(width / 4, height / 5);
        const auto* scene = sample(3 * width / 4, 3 * height / 4);
        const bool expected_scene = scene[0] < 100 && scene[2] > 140;
        const bool expected_hud = show_hud ? hud[0] > 170 && hud[2] < 70 : hud[0] < 100 && hud[2] > 140;
        std::printf("%ux%u frame %llu HUD %s RGB %u,%u,%u scene RGB %u,%u,%u\n",
                    width, height, static_cast<unsigned long long>(frame), show_hud ? "on" : "off",
                    hud[0], hud[1], hud[2], scene[0], scene[1], scene[2]);
        readback->Unmap(0, &none);
        if (!expected_scene || !expected_hud) return false;
    }
    std::printf("%ux%u: validated %s jitter sequence and wrap.\n", width, height, kProviderName);
    return true;
}

#if defined(MAJIN_HAS_FSR31_PROBE) && defined(MAJIN_HAS_XESS_SR)
bool CheckSwitchProtocol() {
    using rex::graphics::d3d12::SceneUpscaleControl;
    const auto path = std::filesystem::current_path() /
        (L"upscale-bench-" + std::to_wstring(GetCurrentProcessId()) + L".request");
    SceneUpscaleControl control(path);
    auto status = path;
    status += L".status";
    const auto publish = [&](const char* message) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << message;
        out.close();
        Sleep(110);
        return control.Poll();
    };
    const auto accepted = publish("1 XeSS");
    const auto duplicate = publish("1 Off");
    const auto invalid = publish("2 Unknown");
    const auto off = publish("2 Off");
    control.Reply(2, SceneUpscaler::kOff, "applied");
    std::ifstream reply(status);
    std::string response;
    std::getline(reply, response);
    reply.close();
    std::filesystem::remove(path);
    std::filesystem::remove(status);
    return accepted && accepted->mode == SceneUpscaler::kXeSS && !duplicate && !invalid &&
        off && off->mode == SceneUpscaler::kOff && response == "2 Off applied";
}
#endif

}  // namespace

int main() {
    ComPtr<ID3D12Debug> debug;
    if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)))) debug->EnableDebugLayer();
    ComPtr<IDXGIFactory6> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return 1;
    ComPtr<IDXGIAdapter1> adapter;
    if (FAILED(factory->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                                   IID_PPV_ARGS(&adapter)))) return 2;
    ComPtr<ID3D12Device> device;
    if (FAILED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)))) return 3;
    if (!CheckOutput(device.Get(), 1920, 1080) || !CheckOutput(device.Get(), 2560, 1440)) return 4;
#if defined(MAJIN_HAS_FSR31_PROBE) && defined(MAJIN_HAS_XESS_SR)
    if (!CheckSwitchProtocol()) return 6;
    std::puts("PASS: FSR -> XeSS -> Off -> XeSS -> FSR with the same queue and HUD at both output sizes.");
#endif
    ComPtr<ID3D12InfoQueue> messages;
    if (SUCCEEDED(device.As(&messages))) {
        for (UINT64 i = 0; i < messages->GetNumStoredMessages(); ++i) {
            SIZE_T size = 0;
            if (FAILED(messages->GetMessage(i, nullptr, &size))) continue;
            std::vector<uint8_t> buffer(size);
            auto* message = reinterpret_cast<D3D12_MESSAGE*>(buffer.data());
            if (SUCCEEDED(messages->GetMessage(i, message, &size)) &&
                message->Severity <= D3D12_MESSAGE_SEVERITY_ERROR) {
                std::fprintf(stderr, "%s\n", message->pDescription);
                return 5;
            }
        }
    }
    std::printf("PASS: live decode, %s and HUD composition at 1080p and 1440p.\n", kProviderName);
    return 0;
}
