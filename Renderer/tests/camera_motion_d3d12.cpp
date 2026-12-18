#include <DirectXPackedVector.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

constexpr DXGI_FORMAT kMotionFormat = DXGI_FORMAT_R16G16_FLOAT;

struct MotionConstants {
    UINT width, height;
    UINT history_valid = 1;
    float clear_depth = 0.0f;
    std::array<float, 16> transform{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    std::array<float, 2> current_jitter_px{}, jitter_padding{};
    UINT depth_bytes = 0, depth_pitch = 0, endian = 0, float_depth = 0;
};
static_assert(sizeof(MotionConstants) == 28 * sizeof(UINT));

void Check(HRESULT hr, const char* operation) {
    if (FAILED(hr)) {
        std::fprintf(stderr, "%s failed (0x%08lx)\n", operation, static_cast<unsigned long>(hr));
        throw std::runtime_error(operation);
    }
}

std::vector<char> ReadBinary(const char* path) {
    std::ifstream file(path, std::ios::binary);
    std::vector<char> bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    if (bytes.empty()) throw std::runtime_error("missing compiled shader or root signature");
    return bytes;
}

D3D12_RESOURCE_DESC Texture(UINT width, UINT height, DXGI_FORMAT format, D3D12_RESOURCE_FLAGS flags) {
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = width;
    desc.Height = height;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = format;
    desc.SampleDesc.Count = 1;
    desc.Flags = flags;
    return desc;
}

D3D12_RESOURCE_DESC Buffer(UINT64 bytes) {
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = bytes;
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return desc;
}

ComPtr<ID3D12Resource> Allocate(ID3D12Device* device, const D3D12_RESOURCE_DESC& desc,
                               D3D12_HEAP_TYPE heap_type, D3D12_RESOURCE_STATES state) {
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = heap_type;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    ComPtr<ID3D12Resource> resource;
    Check(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr,
                                          IID_PPV_ARGS(&resource)), "CreateCommittedResource");
    return resource;
}

void Transition(ID3D12GraphicsCommandList* list, ID3D12Resource* resource,
                D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
    list->ResourceBarrier(1, &barrier);
}

D3D12_TEXTURE_COPY_LOCATION TextureLocation(ID3D12Resource* resource) {
    D3D12_TEXTURE_COPY_LOCATION location{};
    location.pResource = resource;
    location.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    return location;
}

D3D12_TEXTURE_COPY_LOCATION PlacedLocation(ID3D12Resource* resource,
                                           const D3D12_PLACED_SUBRESOURCE_FOOTPRINT& footprint) {
    D3D12_TEXTURE_COPY_LOCATION location{};
    location.pResource = resource;
    location.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    location.PlacedFootprint = footprint;
    return location;
}

struct TestCase {
    const char* name;
    MotionConstants constants;
};

std::array<double, 2> Expected(const MotionConstants& constants, UINT x, UINT y, float depth) {
    if (!constants.history_valid || !std::isfinite(depth) || depth < 0 || depth > 1 ||
        depth == constants.clear_depth) return {};
    const double u = (x + 0.5 - constants.current_jitter_px[0]) / constants.width;
    const double v = (y + 0.5 - constants.current_jitter_px[1]) / constants.height;
    const double input[]{2 * u - 1, 1 - 2 * v, depth, 1};
    double previous[4]{};
    for (size_t row = 0; row < 4; ++row) {
        for (size_t col = 0; col < 4; ++col) {
            previous[row] += constants.transform[row * 4 + col] * input[col];
        }
    }
    if (previous[3] <= 1e-6) return {};
    const double dx = ((previous[0] / previous[3] + 1) * 0.5 - u) * constants.width;
    const double dy = ((1 - previous[1] / previous[3]) * 0.5 - v) * constants.height;
    if (std::abs(dx) > 65504 || std::abs(dy) > 65504) return {};
    return {dx, dy};
}

size_t TiledTexel(UINT x, UINT y, UINT pitch) {
    const UINT aligned = (pitch + 31) & ~31u;
    const UINT macro = ((x >> 5) + (y >> 5) * (aligned >> 5)) << 9;
    const UINT micro = ((x & 7) + ((y & 14) << 2)) << 2;
    const UINT offset = macro + ((micro & ~15u) << 1) + (micro & 15) + ((y & 1) << 4);
    const UINT byte_address = ((offset & ~511u) << 3) + ((y & 16) << 7) + ((offset & 448) << 2) +
                              (((((y & 8) >> 2) + (x >> 3)) & 3) << 6) + (offset & 63);
    return byte_address / sizeof(uint32_t);
}

void Run(const char* shader_path, const char* root_path, UINT width, UINT height, UINT endian = 0,
         bool tiled = false, bool float_depth = false) {
    const auto shader = ReadBinary(shader_path);
    const auto root_bytes = ReadBinary(root_path);
    ComPtr<IDXGIFactory6> factory;
    Check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "CreateDXGIFactory1");
    ComPtr<ID3D12Device> device;
    for (UINT i = 0; !device; ++i) {
        ComPtr<IDXGIAdapter1> adapter;
        HRESULT hr = factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                                         IID_PPV_ARGS(&adapter));
        if (hr == DXGI_ERROR_NOT_FOUND) break;
        Check(hr, "EnumAdapterByGpuPreference");
        DXGI_ADAPTER_DESC1 desc{};
        Check(adapter->GetDesc1(&desc), "GetDesc1");
        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
        if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)))) {
            std::printf("Adapter: %ls\n", desc.Description);
        }
    }
    if (!device) throw std::runtime_error("no hardware D3D12 adapter");
    D3D12_FEATURE_DATA_FORMAT_SUPPORT support{kMotionFormat};
    Check(device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof(support)),
          "CheckFeatureSupport");
    if (!(support.Support2 & D3D12_FORMAT_SUPPORT2_UAV_TYPED_STORE)) {
        throw std::runtime_error("R16G16_FLOAT UAV stores unsupported");
    }

    ComPtr<ID3D12RootSignature> root;
    Check(device->CreateRootSignature(0, tiled ? shader.data() : root_bytes.data(),
                                     tiled ? shader.size() : root_bytes.size(), IID_PPV_ARGS(&root)),
          "CreateRootSignature");
    D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline_desc{};
    pipeline_desc.pRootSignature = root.Get();
    pipeline_desc.CS = {shader.data(), shader.size()};
    ComPtr<ID3D12PipelineState> pipeline;
    Check(device->CreateComputePipelineState(&pipeline_desc, IID_PPV_ARGS(&pipeline)),
          "CreateComputePipelineState");

    const auto depth_desc = Texture(width, height, DXGI_FORMAT_R32_FLOAT, D3D12_RESOURCE_FLAG_NONE);
    const auto motion_desc = Texture(width, height, kMotionFormat, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    const auto motion = Allocate(device.Get(), motion_desc, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT depth_footprint{}, motion_footprint{};
    UINT64 upload_size{}, readback_size{};
    device->GetCopyableFootprints(&depth_desc, 0, 1, 0, &depth_footprint, nullptr, nullptr, &upload_size);
    device->GetCopyableFootprints(&motion_desc, 0, 1, 0, &motion_footprint, nullptr, nullptr, &readback_size);
    if (tiled) upload_size = ((width + 31) & ~31u) * ((height + 31) & ~31u) * sizeof(uint32_t);
    const auto depth = Allocate(device.Get(), tiled ? Buffer(upload_size) : depth_desc,
                                D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST);
    ComPtr<ID3D12Resource> decoded_depth;
    if (tiled) {
        decoded_depth = Allocate(device.Get(), Texture(width, height, DXGI_FORMAT_R32_FLOAT,
                                                       D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS),
                                 D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    }
    const auto upload = Allocate(device.Get(), Buffer(upload_size), D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
    const auto readback = Allocate(device.Get(), Buffer(readback_size), D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);

    std::vector<float> samples(size_t(width) * height);
    for (size_t i = 0; i < samples.size(); ++i) samples[i] = 0.05f + float(i) / float(2 * samples.size());
    samples[0] = 0.0f;
    samples[1] = std::numeric_limits<float>::quiet_NaN();
    samples[2] = 1.25f;
    const D3D12_RANGE no_write{0, 0};
    void* mapped = nullptr;
    Check(upload->Map(0, &no_write, &mapped), "Map upload");
    if (tiled) {
        std::memset(mapped, 0, size_t(upload_size));
        auto* words = static_cast<uint32_t*>(mapped);
        for (UINT y = 0; y < height; ++y) {
            for (UINT x = 0; x < width; ++x) {
                const UINT index = y * width + x;
                const UINT fraction_bits = (index * 977) & 0xfffff;
                const UINT exponent = index % 16;
                const UINT encoded = float_depth ? (exponent << 20) | fraction_bits :
                                                   (index * 6311) & 0xffffff;
                const float fraction = float(fraction_bits) / 1048576.0f;
                samples[index] = float_depth ? std::ldexp(exponent ? 1 + fraction : fraction,
                                                          exponent ? int(exponent) - 16 : -15) :
                                              float(encoded) / 16777215.0f;
                UINT word = (encoded << 8) | (index & 0xff);
                if (endian == 1 || endian == 2) {
                    word = ((word & 0xff00ff00u) >> 8) | ((word & 0x00ff00ffu) << 8);
                }
                if (endian & 2) word = (word >> 16) | (word << 16);
                words[TiledTexel(x, y, width)] = word;
            }
        }
    } else {
        for (UINT y = 0; y < height; ++y) {
            std::memcpy(static_cast<char*>(mapped) + y * depth_footprint.Footprint.RowPitch,
                        &samples[y * width], width * sizeof(float));
        }
    }
    upload->Unmap(0, nullptr);

    D3D12_DESCRIPTOR_HEAP_DESC heap_desc{};
    heap_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    heap_desc.NumDescriptors = tiled ? 3 : 2;
    heap_desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    ComPtr<ID3D12DescriptorHeap> descriptors;
    Check(device->CreateDescriptorHeap(&heap_desc, IID_PPV_ARGS(&descriptors)), "CreateDescriptorHeap");
    auto handle = descriptors->GetCPUDescriptorHandleForHeapStart();
    D3D12_SHADER_RESOURCE_VIEW_DESC raw_view{};
    raw_view.Format = DXGI_FORMAT_R32_TYPELESS;
    raw_view.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
    raw_view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    raw_view.Buffer.NumElements = UINT(upload_size / 4);
    raw_view.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
    device->CreateShaderResourceView(depth.Get(), tiled ? &raw_view : nullptr, handle);
    const UINT descriptor_size = device->GetDescriptorHandleIncrementSize(heap_desc.Type);
    handle.ptr += descriptor_size;
    device->CreateUnorderedAccessView(motion.Get(), nullptr, nullptr, handle);
    if (tiled) {
        handle.ptr += descriptor_size;
        device->CreateUnorderedAccessView(decoded_depth.Get(), nullptr, nullptr, handle);
    }

    D3D12_COMMAND_QUEUE_DESC queue_desc{};
    queue_desc.Type = D3D12_COMMAND_LIST_TYPE_COMPUTE;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;
    Check(device->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&queue)), "CreateCommandQueue");
    Check(device->CreateCommandAllocator(queue_desc.Type, IID_PPV_ARGS(&allocator)), "CreateCommandAllocator");
    Check(device->CreateCommandList(0, queue_desc.Type, allocator.Get(), pipeline.Get(), IID_PPV_ARGS(&list)),
          "CreateCommandList");
    Check(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "CreateFence");

    MotionConstants stationary{width, height};
    stationary.depth_bytes = UINT(upload_size);
    stationary.depth_pitch = width;
    stationary.endian = endian;
    stationary.float_depth = float_depth;
    stationary.clear_depth = tiled && !float_depth ? 1.0f : 0.0f;
    auto translated = stationary;
    translated.transform[3] = 2.0f * 2.75f / float(width);
    translated.transform[7] = 2.0f * 1.5f / float(height);
    auto perspective = translated;
    perspective.transform[2] = 0.42f;
    perspective.transform[6] = -0.25f;
    perspective.transform[14] = 0.3f;
    auto reset = translated;
    reset.history_valid = 0;
    auto behind = translated;
    behind.transform[15] = -1.0f;
    auto overflow = translated;
    overflow.transform[3] = 1e6f;
    auto jittered_stationary = stationary;
    jittered_stationary.current_jitter_px = {0.375f, -0.25f};
    auto jittered_perspective = perspective;
    jittered_perspective.current_jitter_px = jittered_stationary.current_jitter_px;
    const TestCase cases[]{{"stationary", stationary}, {"translation including offscreen history", translated},
                           {"depth-dependent perspective", perspective}, {"history reset", reset},
                           {"invalid previous W", behind}, {"half-float overflow", overflow},
                           {"stationary with jitter", jittered_stationary},
                           {"depth-dependent perspective with jitter", jittered_perspective}};

    const auto upload_location = PlacedLocation(upload.Get(), depth_footprint);
    const auto depth_location = TextureLocation(depth.Get());
    const auto motion_location = TextureLocation(motion.Get());
    const auto readback_location = PlacedLocation(readback.Get(), motion_footprint);
    if (tiled) list->CopyBufferRegion(depth.Get(), 0, upload.Get(), 0, upload_size);
    else list->CopyTextureRegion(&depth_location, 0, 0, 0, &upload_location, nullptr);
    Transition(list.Get(), depth.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);

    UINT64 submitted = 0;
    for (const auto& test : cases) {
        ID3D12DescriptorHeap* heaps[]{descriptors.Get()};
        list->SetDescriptorHeaps(1, heaps);
        list->SetComputeRootSignature(root.Get());
        list->SetComputeRoot32BitConstants(0, tiled ? 28 : 24, &test.constants, 0);
        auto gpu_table = descriptors->GetGPUDescriptorHandleForHeapStart();
        list->SetComputeRootDescriptorTable(1, gpu_table);
        if (tiled) {
            for (UINT table : {2u, 3u}) {
                gpu_table.ptr += descriptor_size;
                list->SetComputeRootDescriptorTable(table, gpu_table);
            }
            D3D12_RESOURCE_BARRIER order_depth{};
            order_depth.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
            order_depth.UAV.pResource = decoded_depth.Get();
            list->ResourceBarrier(1, &order_depth);
        }
        list->Dispatch((width + 7) / 8, (height + 7) / 8, 1);
        Transition(list.Get(), motion.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
        list->CopyTextureRegion(&readback_location, 0, 0, 0, &motion_location, nullptr);
        Transition(list.Get(), motion.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        Check(list->Close(), "Close command list");
        ID3D12CommandList* lists[]{list.Get()};
        queue->ExecuteCommandLists(1, lists);
        Check(queue->Signal(fence.Get(), ++submitted), "Signal fence");
        // The null event waits synchronously for this standalone test only.
        Check(fence->SetEventOnCompletion(submitted, nullptr), "Wait for fence");
        Check(device->GetDeviceRemovedReason(), "GetDeviceRemovedReason");

        const D3D12_RANGE read_range{0, static_cast<SIZE_T>(readback_size)};
        Check(readback->Map(0, &read_range, &mapped), "Map motion results");
        double max_error = 0;
        bool matches = true;
        for (UINT y = 0; y < height; ++y) {
            const auto* row = reinterpret_cast<const uint16_t*>(static_cast<const char*>(mapped) +
                                                               y * motion_footprint.Footprint.RowPitch);
            for (UINT x = 0; x < width; ++x) {
                const auto expected = Expected(test.constants, x, y, samples[y * width + x]);
                for (size_t axis = 0; axis < 2; ++axis) {
                    const double actual = DirectX::PackedVector::XMConvertHalfToFloat(row[2 * x + axis]);
                    const double error = std::abs(actual - expected[axis]);
                    max_error = std::max(max_error, error);
                    // A typed half-float store can differ by one representable step.
                    const double tolerance = 0.00012 + 0.001 * std::abs(expected[axis]);
                    const bool within_tolerance = std::isfinite(actual) && error <= tolerance;
                    if (!within_tolerance && matches) {
                        std::fprintf(stderr, "Pixel (%u,%u) axis %zu depth %.4f: GPU %.6f, expected %.6f\n",
                                     x, y, axis, samples[y * width + x], actual, expected[axis]);
                    }
                    matches &= within_tolerance;
                }
            }
        }
        readback->Unmap(0, &no_write);
        if (!matches) throw std::runtime_error(test.name);
        std::printf("PASS: %ux%u %s %s; max error %.6f px\n", width, height,
                    tiled ? (float_depth ? "D24FS8" : "D24S8") : "R32F", test.name, max_error);
        Check(allocator->Reset(), "Reset command allocator");
        Check(list->Reset(allocator.Get(), pipeline.Get()), "Reset command list");
    }
    Check(list->Close(), "Close command list after tests");
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 4) return 2;
    try {
        Run(argv[1], argv[2], 13, 11);
        Run(argv[1], argv[2], 1280, 720);
        Run(argv[3], argv[2], 1280, 720, 2, true, true);
        Run(argv[3], argv[2], 65, 67, 3, true, false);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Camera motion test failed: %s\n", error.what());
        return 1;
    }
}
