#pragma once

#include <filesystem>
#include "scene_probe_bmp.h"

#include <ffx_api/ffx_api.h>
#include <ffx_api/ffx_upscale.h>
#include <ffx_api/dx12/ffx_api_dx12.h>

namespace rex::graphics::d3d12 {
namespace {

// Synchronous and limited to F10. The preview is never sent to the presenter.
class Fsr31ScenePreview {
 public:
  static constexpr uint32_t kWidth = 1280, kHeight = 720;
  static constexpr uint32_t kOutputWidth = 1920, kOutputHeight = 1080;

  ~Fsr31ScenePreview() {
    if (context_) destroy_(&context_, nullptr);
    if (library_) FreeLibrary(library_);
  }

  void Run(ID3D12Device* device, ID3D12CommandQueue* queue, uint64_t swap,
           const uint32_t* rgba, ID3D12Resource* depth, ID3D12Resource* motion,
           const std::filesystem::path& log_path) {
    if (failed_ || log_path.empty()) return;
    const bool reset = !last_swap_ || last_swap_ + 1 != swap;
    if ((!context_ && !Initialize(device)) ||
        !Dispatch(device, queue, rgba, depth, motion, reset)) {
      failed_ = true;
      REXGPU_WARN("[Majin scene probe] fsr31 swap={} preview disabled after an initialization or dispatch failure", swap);
      return;
    }
    last_swap_ = swap;
    const auto filename = PreviewPath(log_path, "fsr31", swap);
    const D3D12_RANGE range{0, static_cast<SIZE_T>(output_bytes_)}, none{};
    void* mapped = nullptr;
    if (FAILED(readback_->Map(0, &range, &mapped))) {
      REXGPU_WARN("[Majin scene probe] fsr31 swap={} readback unavailable", swap);
      return;
    }
    const bool exported = SaveSceneBmp(filename, kOutputWidth, kOutputHeight, mapped,
                                  output_footprint_.Footprint.RowPitch);
    readback_->Unmap(0, &none);
    if (!exported) {
      REXGPU_WARN("[Majin scene probe] fsr31 swap={} preview write failed", swap);
      return;
    }
    const auto source = PreviewPath(log_path, "fsr31-source", swap);
    const bool source_exported = SaveSceneBmp(source, kWidth, kHeight, rgba, kWidth * 4);
    REXGPU_INFO("[Majin scene probe] fsr31 swap={} input=1280x720 output=1920x1080 history={} "
                "jitter=0,0 file={} source={}", swap, reset ? "reset" : "reuse",
                filename.filename().string(), source_exported ? source.filename().string() : "unavailable");
  }

 private:
  using Resource = Microsoft::WRL::ComPtr<ID3D12Resource>;

  static std::filesystem::path PreviewPath(const std::filesystem::path& log_path,
                                           const char* suffix, uint64_t swap) {
    auto name = log_path.stem();
    name += fmt::format("-{}-{}.bmp", suffix, swap);
    return log_path.parent_path() / name;
  }
  static Resource Allocate(ID3D12Device* device, const D3D12_RESOURCE_DESC& desc,
                           D3D12_HEAP_TYPE type, D3D12_RESOURCE_STATES state) {
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = type;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    Resource resource;
    device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state,
                                    nullptr, IID_PPV_ARGS(&resource));
    return resource;
  }

  Resource CreateImage(ID3D12Device* device, uint32_t width, uint32_t height,
                       D3D12_RESOURCE_STATES state, D3D12_RESOURCE_FLAGS flags,
                       D3D12_PLACED_SUBRESOURCE_FOOTPRINT& footprint, uint64_t& bytes) {
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = width;
    desc.Height = height;
    desc.DepthOrArraySize = desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Flags = flags;
    device->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
    return Allocate(device, desc, D3D12_HEAP_TYPE_DEFAULT, state);
  }

  bool Initialize(ID3D12Device* device) {
    std::wstring executable(32768, L'\0');
    const auto length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    if (!length || length >= executable.size()) return false;
    executable.resize(length);
    const auto dll = std::filesystem::path(executable).parent_path() / L"amd_fidelityfx_dx12.dll";
    if (!dll.is_absolute()) return false;
    library_ = LoadLibraryExW(dll.c_str(), nullptr,
                             LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!library_) return false;
    const auto create = reinterpret_cast<decltype(&ffxCreateContext)>(GetProcAddress(library_, "ffxCreateContext"));
    dispatch_ = reinterpret_cast<decltype(&ffxDispatch)>(GetProcAddress(library_, "ffxDispatch"));
    destroy_ = reinterpret_cast<decltype(&ffxDestroyContext)>(GetProcAddress(library_, "ffxDestroyContext"));
    if (!create || !dispatch_ || !destroy_) return false;
    ffxCreateBackendDX12Desc backend{};
    backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;
    backend.device = device;
    ffxCreateContextDescUpscale setup{};
    setup.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
    setup.header.pNext = &backend.header;
    setup.maxRenderSize = {kWidth, kHeight};
    setup.maxUpscaleSize = {kOutputWidth, kOutputHeight};
    setup.flags = FFX_UPSCALE_ENABLE_DEPTH_INVERTED | FFX_UPSCALE_ENABLE_AUTO_EXPOSURE;
    if (const auto result = create(&context_, &setup.header, nullptr); result != FFX_API_RETURN_OK) {
      REXGPU_WARN("[Majin scene probe] fsr31 create result={}", uint32_t(result));
      return false;
    }

    uint64_t upload_bytes = 0;
    color_ = CreateImage(device, kWidth, kHeight, D3D12_RESOURCE_STATE_COPY_DEST,
                         D3D12_RESOURCE_FLAG_NONE, color_footprint_, upload_bytes);
    output_ = CreateImage(device, kOutputWidth, kOutputHeight, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                          D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, output_footprint_, output_bytes_);
    D3D12_RESOURCE_DESC buffer{};
    ui::d3d12::util::FillBufferResourceDesc(buffer, upload_bytes, D3D12_RESOURCE_FLAG_NONE);
    upload_ = Allocate(device, buffer, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
    ui::d3d12::util::FillBufferResourceDesc(buffer, output_bytes_, D3D12_RESOURCE_FLAG_NONE);
    readback_ = Allocate(device, buffer, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
    constexpr auto direct = D3D12_COMMAND_LIST_TYPE_DIRECT;
    return color_ && output_ && upload_ && readback_ &&
           SUCCEEDED(device->CreateCommandAllocator(direct, IID_PPV_ARGS(&allocator_))) &&
           SUCCEEDED(device->CreateCommandList(0, direct, allocator_.Get(), nullptr, IID_PPV_ARGS(&list_))) &&
           SUCCEEDED(list_->Close()) &&
           SUCCEEDED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)));
  }

  void Transition(ID3D12Resource* resource, D3D12_RESOURCE_STATES before,
                  D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
    list_->ResourceBarrier(1, &barrier);
  }

  void CopyImage(ID3D12Resource* texture, ID3D12Resource* buffer,
                 const D3D12_PLACED_SUBRESOURCE_FOOTPRINT& footprint, bool to_texture) {
    D3D12_TEXTURE_COPY_LOCATION image{};
    image.pResource = texture;
    image.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    D3D12_TEXTURE_COPY_LOCATION linear{};
    linear.pResource = buffer;
    linear.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    linear.PlacedFootprint = footprint;
    list_->CopyTextureRegion(to_texture ? &image : &linear, 0, 0, 0,
                             to_texture ? &linear : &image, nullptr);
  }

  bool Dispatch(ID3D12Device* device, ID3D12CommandQueue* queue, const uint32_t* rgba,
                ID3D12Resource* depth, ID3D12Resource* motion, bool reset) {
    const D3D12_RANGE none{};
    void* mapped = nullptr;
    if (FAILED(upload_->Map(0, &none, &mapped))) return false;
    for (uint32_t y = 0; y < kHeight; ++y) {
      std::memcpy(static_cast<uint8_t*>(mapped) + y * color_footprint_.Footprint.RowPitch,
                  rgba + y * kWidth, kWidth * sizeof(uint32_t));
    }
    upload_->Unmap(0, nullptr);
    if (FAILED(allocator_->Reset()) || FAILED(list_->Reset(allocator_.Get(), nullptr))) return false;
    constexpr auto uav = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    constexpr auto read = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    CopyImage(color_.Get(), upload_.Get(), color_footprint_, true);
    Transition(color_.Get(), D3D12_RESOURCE_STATE_COPY_DEST, read);
    Transition(depth, uav, read);
    Transition(motion, uav, read);

    ffxDispatchDescUpscale frame{};
    frame.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
    frame.commandList = list_.Get();
    frame.color = ffxApiGetResourceDX12(color_.Get());
    frame.depth = ffxApiGetResourceDX12(depth);
    frame.motionVectors = ffxApiGetResourceDX12(motion);
    frame.output = ffxApiGetResourceDX12(output_.Get(), FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
    frame.motionVectorScale = {1.0f, 1.0f};
    frame.renderSize = {kWidth, kHeight};
    frame.upscaleSize = {kOutputWidth, kOutputHeight};
    frame.reset = reset;
    // This capture uses Original mode. Optical camera parameters are provisional.
    frame.frameTimeDelta = 1000.0f / 30.0f;
    frame.preExposure = 1.0f;
    frame.cameraNear = 0.1f;
    frame.cameraFar = 1000.0f;
    frame.cameraFovAngleVertical = 1.0472f;
    frame.viewSpaceToMetersFactor = 1.0f;
    if (const auto result = dispatch_(&context_, &frame.header); result != FFX_API_RETURN_OK) {
      list_->Close();
      REXGPU_WARN("[Majin scene probe] fsr31 dispatch result={}", uint32_t(result));
      return false;
    }
    Transition(color_.Get(), read, D3D12_RESOURCE_STATE_COPY_DEST);
    Transition(depth, read, uav);
    Transition(motion, read, uav);
    Transition(output_.Get(), uav, D3D12_RESOURCE_STATE_COPY_SOURCE);
    CopyImage(output_.Get(), readback_.Get(), output_footprint_, false);
    Transition(output_.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, uav);
    if (FAILED(list_->Close())) return false;
    ID3D12CommandList* lists[]{list_.Get()};
    queue->ExecuteCommandLists(1, lists);
    const auto submitted = ++submission_;
    return SUCCEEDED(queue->Signal(fence_.Get(), submitted)) &&
           SUCCEEDED(fence_->SetEventOnCompletion(submitted, nullptr)) &&
           SUCCEEDED(device->GetDeviceRemovedReason());
  }

  HMODULE library_ = nullptr;
  ffxContext context_ = nullptr;
  decltype(&ffxDispatch) dispatch_ = nullptr;
  decltype(&ffxDestroyContext) destroy_ = nullptr;
  Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator_;
  Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> list_;
  Microsoft::WRL::ComPtr<ID3D12Fence> fence_;
  Resource color_, output_, upload_, readback_;
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT color_footprint_{}, output_footprint_{};
  uint64_t output_bytes_ = 0, submission_ = 0, last_swap_ = 0;
  bool failed_ = false;
};

}  // namespace
}  // namespace rex::graphics::d3d12
