#pragma once

#include <memory>

#include "fsr31_scene_Unpack.h"
#include "fsr31_scene_Composite.h"
#include "scene_probe_bmp.h"
#include "scene_upscale_control.h"
#ifdef MAJIN_HAS_FSR31_PROBE
#include <ffx_api/ffx_upscale.h>
#include <ffx_api/dx12/ffx_api_dx12.h>
#endif
#ifdef MAJIN_HAS_XESS_SR
#include "xess_sr_live.h"
#endif

namespace rex::graphics::d3d12 {
namespace {

// Commands are submitted to the guest renderer's direct queue between the final
// resolve and gamma pass. The fence protects command allocators between frames.
class SceneUpscaleLive {
 public:
  static constexpr uint32_t kInputWidth = 1280, kInputHeight = 720;
  struct PackedColors {
    ID3D12Resource* buffer = nullptr;
    uint32_t before_offset = 0, after_offset = 0;
    uint32_t before_length = 0, after_length = 0, layout = 0;
  };

  explicit SceneUpscaleLive(SceneUpscaler provider) : provider_(provider) {}

  ~SceneUpscaleLive() {
#ifdef MAJIN_HAS_FSR31_PROBE
    if (context_) destroy_(&context_, nullptr);
    if (library_) FreeLibrary(library_);
#endif
  }

  std::array<float, 2> JitterForFrame(uint64_t swap) const {
    if (!swap || jitter_offsets_.empty() || failed_) return {};
    return jitter_offsets_[(swap - 1) % jitter_offsets_.size()];
  }

  bool Prepare(ID3D12Device* device, uint32_t width, uint32_t height) {
    if (!failed_ && !list_ && !Initialize(device, width, height)) Disable("initialization");
    return !failed_;
  }

  bool failed() const { return failed_; }

  ID3D12Resource* Render(D3D12CommandProcessor& processor, const PackedColors& colors,
                         ID3D12Resource* depth, ID3D12Resource* motion, uint64_t swap,
                         uint32_t width, uint32_t height, bool capture,
                         const std::array<float, 2>& jitter = {}) {
    const auto& provider = processor.GetD3D12Provider();
    auto* device = provider.GetDevice();
    auto* queue = provider.GetDirectQueue();
    if (!Prepare(device, width, height)) return nullptr;
    auto& commands = slots_[next_slot_];
    if (commands.submission > fence_->GetCompletedValue()) return nullptr;
    if (FAILED(commands.allocator->Reset()) || FAILED(list_->Reset(commands.allocator.Get(), nullptr))) {
      Disable("reset commands");
      return nullptr;
    }
    const uint32_t params[]{kInputWidth, kInputHeight, width, height,
                            colors.before_length, colors.after_length, colors.layout};
    Transition(colors.buffer, D3D12_RESOURCE_STATE_COPY_DEST, kRead);
    Transition(before_.Get(), kRead, kWrite);
    Transition(after_.Get(), kRead, kWrite);
    Bind(unpack_.Get(), unpack_root_.Get(), params);
    auto unpack_handle = descriptors_->GetGPUDescriptorHandleForHeapStart();
    unpack_handle.ptr += UINT64(3) * descriptor_increment_;
    list_->SetComputeRootDescriptorTable(3, unpack_handle);
    const auto base = colors.buffer->GetGPUVirtualAddress();
    list_->SetComputeRootShaderResourceView(1, base + colors.before_offset);
    list_->SetComputeRootShaderResourceView(2, base + colors.after_offset);
    list_->Dispatch((kInputWidth + 7) / 8, (kInputHeight + 7) / 8, 1);
    Transition(before_.Get(), kWrite, kRead);
    Transition(after_.Get(), kWrite, kRead);
    Transition(colors.buffer, kRead, D3D12_RESOURCE_STATE_COPY_DEST);
    Transition(depth, kWrite, kRead);
    Transition(motion, kWrite, kRead);

    const auto now = std::chrono::steady_clock::now();
    const bool jittered = jitter[0] != 0.0f || jitter[1] != 0.0f;
    const bool reset = !last_swap_ || last_swap_ + 1 != swap || last_jittered_ != jittered;
    if (!Dispatch(depth, motion, width, height, jitter, reset, now)) {
      list_->Close();
      Disable("provider dispatch");
      return nullptr;
    }

    Transition(depth, kRead, kWrite);
    Transition(motion, kRead, kWrite);
    Transition(upscaled_.Get(), kWrite, kRead);
    Transition(composed_.Get(), kRead, kWrite);
    Bind(composite_.Get(), composite_root_.Get(), params);
    list_->SetComputeRootDescriptorTable(1, descriptors_->GetGPUDescriptorHandleForHeapStart());
    list_->Dispatch((width + 7) / 8, (height + 7) / 8, 1);
    Transition(composed_.Get(), kWrite, kRead);

    const bool save = capture && PrepareReadback(device);
    if (save) {
      CaptureImage(upscaled_.Get(), 0);
      CaptureImage(composed_.Get(), 1);
    }
    Transition(upscaled_.Get(), kRead, kWrite);
    if (FAILED(list_->Close())) {
      Disable("close commands");
      return nullptr;
    }
    ID3D12CommandList* lists[]{list_.Get()};
    queue->ExecuteCommandLists(1, lists);
    processor.NotifyQueueOperationsDoneDirectly();
    commands.submission = ++submission_;
    if (FAILED(queue->Signal(fence_.Get(), submission_))) {
      Disable("queue signal");
      return nullptr;
    }
    next_slot_ = (next_slot_ + 1) % slots_.size();
    last_swap_ = swap;
    last_jittered_ = jittered;
    last_time_ = now;
    if (save && SUCCEEDED(fence_->SetEventOnCompletion(submission_, nullptr)) &&
        SUCCEEDED(device->GetDeviceRemovedReason())) {
      SaveCapture(width, height, swap);
    }
    return composed_.Get();
  }

 private:
  using Resource = Microsoft::WRL::ComPtr<ID3D12Resource>;
  static constexpr auto kWrite = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
  static constexpr auto kRead = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
  static constexpr auto kFormat = DXGI_FORMAT_R8G8B8A8_UNORM;

  static Resource Allocate(ID3D12Device* device, const D3D12_HEAP_PROPERTIES& heap,
                           const D3D12_RESOURCE_DESC& desc, D3D12_RESOURCE_STATES state) {
    Resource resource;
    device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr,
                                    IID_PPV_ARGS(&resource));
    return resource;
  }

  static Resource Texture(ID3D12Device* device, uint32_t width, uint32_t height,
                          D3D12_RESOURCE_STATES state) {
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = width;
    desc.Height = height;
    desc.DepthOrArraySize = desc.MipLevels = 1;
    desc.Format = kFormat;
    desc.SampleDesc.Count = 1;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    return Allocate(device, ui::d3d12::util::kHeapPropertiesDefault, desc, state);
  }

  bool Initialize(ID3D12Device* device, uint32_t width, uint32_t height) {
    std::wstring executable(32768, L'\0');
    const auto length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    if (!length || length >= executable.size()) return false;
    executable.resize(length);
    const auto directory = std::filesystem::path(executable).parent_path();
    if (!directory.is_absolute() || !InitializeProvider(device, directory, width, height)) return false;

    before_ = Texture(device, kInputWidth, kInputHeight, kRead);
    after_ = Texture(device, kInputWidth, kInputHeight, kRead);
    upscaled_ = Texture(device, width, height, kWrite);
    composed_ = Texture(device, width, height, kRead);
    if (!before_ || !after_ || !upscaled_ || !composed_ ||
        FAILED(device->CreateRootSignature(0, kMajinFsrSceneUnpack, sizeof(kMajinFsrSceneUnpack),
                                           IID_PPV_ARGS(&unpack_root_))) ||
        FAILED(device->CreateRootSignature(0, kMajinFsrSceneComposite, sizeof(kMajinFsrSceneComposite),
                                           IID_PPV_ARGS(&composite_root_)))) return false;
    D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline{};
    pipeline.pRootSignature = unpack_root_.Get();
    pipeline.CS = {kMajinFsrSceneUnpack, sizeof(kMajinFsrSceneUnpack)};
    if (FAILED(device->CreateComputePipelineState(&pipeline, IID_PPV_ARGS(&unpack_)))) return false;
    pipeline.pRootSignature = composite_root_.Get();
    pipeline.CS = {kMajinFsrSceneComposite, sizeof(kMajinFsrSceneComposite)};
    if (FAILED(device->CreateComputePipelineState(&pipeline, IID_PPV_ARGS(&composite_)))) return false;

    D3D12_DESCRIPTOR_HEAP_DESC descriptors{};
    descriptors.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    descriptors.NumDescriptors = 6;
    descriptors.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(device->CreateDescriptorHeap(&descriptors, IID_PPV_ARGS(&descriptors_)))) return false;
    auto handle = descriptors_->GetCPUDescriptorHandleForHeapStart();
    descriptor_increment_ = device->GetDescriptorHandleIncrementSize(descriptors.Type);
    for (auto* texture : {before_.Get(), after_.Get(), upscaled_.Get()}) {
      device->CreateShaderResourceView(texture, nullptr, handle);
      handle.ptr += descriptor_increment_;
    }
    for (auto* texture : {before_.Get(), after_.Get(), composed_.Get()}) {
      device->CreateUnorderedAccessView(texture, nullptr, nullptr, handle);
      handle.ptr += descriptor_increment_;
    }
    constexpr auto direct = D3D12_COMMAND_LIST_TYPE_DIRECT;
    for (auto& slot : slots_) {
      if (FAILED(device->CreateCommandAllocator(direct, IID_PPV_ARGS(&slot.allocator)))) return false;
    }
    return SUCCEEDED(device->CreateCommandList(0, direct, slots_[0].allocator.Get(), nullptr,
                                                IID_PPV_ARGS(&list_))) &&
           SUCCEEDED(list_->Close()) &&
           SUCCEEDED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)));
  }

  bool InitializeProvider(ID3D12Device* device, const std::filesystem::path& directory,
                          uint32_t width, uint32_t height) {
#ifdef MAJIN_HAS_XESS_SR
    if (provider_ == SceneUpscaler::kXeSS) {
      if (!xess_.Initialize(device, directory / L"libxess.dll", kInputWidth, kInputHeight,
                            width, height, uint32_t(slots_.size()))) return false;
      const uint32_t phases = 8 * width * width / (kInputWidth * kInputWidth);
      jitter_offsets_.resize(phases);
      for (uint32_t phase = 0; phase < phases; ++phase) {
        jitter_offsets_[phase] = {Halton(phase + 1, 2) - 0.5f, Halton(phase + 1, 3) - 0.5f};
      }
      return true;
    }
#endif
#ifdef MAJIN_HAS_FSR31_PROBE
    if (provider_ == SceneUpscaler::kFsr31) return InitializeFsr(device, directory, width, height);
#endif
    return false;
  }

  bool Dispatch(ID3D12Resource* depth, ID3D12Resource* motion, uint32_t width, uint32_t height,
                const std::array<float, 2>& jitter, bool reset, std::chrono::steady_clock::time_point now) {
#ifdef MAJIN_HAS_XESS_SR
    if (provider_ == SceneUpscaler::kXeSS) {
      return xess_.Dispatch(list_.Get(), before_.Get(), depth, motion, upscaled_.Get(),
                            kInputWidth, kInputHeight, uint32_t(next_slot_), jitter, reset);
    }
#endif
#ifdef MAJIN_HAS_FSR31_PROBE
    const float frame_time = reset ? 1000.0f / 30.0f :
        std::clamp(std::chrono::duration<float, std::milli>(now - last_time_).count(), 1.0f, 100.0f);
    return DispatchFsr(depth, motion, width, height, jitter, reset, frame_time);
#else
    return false;
#endif
  }

#ifdef MAJIN_HAS_XESS_SR
  static float Halton(uint32_t index, uint32_t base) {
    float value = 0.0f, fraction = 1.0f;
    for (; index; index /= base) {
      fraction /= float(base);
      value += fraction * float(index % base);
    }
    return value;
  }
#endif

#ifdef MAJIN_HAS_FSR31_PROBE
  bool InitializeFsr(ID3D12Device* device, const std::filesystem::path& directory,
                     uint32_t width, uint32_t height) {
    const auto dll = directory / L"amd_fidelityfx_dx12.dll";
    library_ = LoadLibraryExW(dll.c_str(), nullptr,
                             LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!library_) return false;
    const auto create = reinterpret_cast<decltype(&ffxCreateContext)>(GetProcAddress(library_, "ffxCreateContext"));
    const auto query = reinterpret_cast<decltype(&ffxQuery)>(GetProcAddress(library_, "ffxQuery"));
    dispatch_ = reinterpret_cast<decltype(&ffxDispatch)>(GetProcAddress(library_, "ffxDispatch"));
    destroy_ = reinterpret_cast<decltype(&ffxDestroyContext)>(GetProcAddress(library_, "ffxDestroyContext"));
    if (!create || !query || !dispatch_ || !destroy_) return false;
    ffxCreateBackendDX12Desc backend{};
    backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;
    backend.device = device;
    ffxCreateContextDescUpscale setup{};
    setup.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
    setup.header.pNext = &backend.header;
    setup.maxRenderSize = {kInputWidth, kInputHeight};
    setup.maxUpscaleSize = {width, height};
    setup.flags = FFX_UPSCALE_ENABLE_DEPTH_INVERTED | FFX_UPSCALE_ENABLE_AUTO_EXPOSURE;
    if (const auto status = create(&context_, &setup.header, nullptr); status != FFX_API_RETURN_OK) {
      REXGPU_WARN("[Majin FSR live] provider create status={}", uint32_t(status));
      return false;
    }
    return InitializeFsrJitter(query, width);
  }

  bool DispatchFsr(ID3D12Resource* depth, ID3D12Resource* motion, uint32_t width, uint32_t height,
                   const std::array<float, 2>& jitter, bool reset, float frame_time) {
    ffxDispatchDescUpscale frame{};
    frame.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
    frame.commandList = list_.Get();
    frame.color = ffxApiGetResourceDX12(before_.Get());
    frame.depth = ffxApiGetResourceDX12(depth);
    frame.motionVectors = ffxApiGetResourceDX12(motion);
    frame.output = ffxApiGetResourceDX12(upscaled_.Get(), FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
    frame.motionVectorScale = {1.0f, 1.0f};
    frame.renderSize = {kInputWidth, kInputHeight};
    frame.upscaleSize = {width, height};
    frame.jitterOffset = {jitter[0], jitter[1]};
    frame.reset = reset;
    frame.frameTimeDelta = frame_time;
    frame.preExposure = 1.0f;
    // The camera projection parameters remain provisional.
    frame.cameraNear = 0.1f;
    frame.cameraFar = 1000.0f;
    frame.cameraFovAngleVertical = 1.0472f;
    frame.viewSpaceToMetersFactor = 1.0f;
    const auto status = dispatch_(&context_, &frame.header);
    if (status == FFX_API_RETURN_OK) return true;
    REXGPU_WARN("[Majin FSR live] provider dispatch status={}", uint32_t(status));
    return false;
  }

  bool InitializeFsrJitter(decltype(&ffxQuery) query, uint32_t width) {
    int32_t phases = 0;
    ffxQueryDescUpscaleGetJitterPhaseCount count{};
    count.header.type = FFX_API_QUERY_DESC_TYPE_UPSCALE_GETJITTERPHASECOUNT;
    count.renderWidth = kInputWidth;
    count.displayWidth = width;
    count.pOutPhaseCount = &phases;
    if (query(&context_, &count.header) != FFX_API_RETURN_OK || phases < 2 || phases > 64) return false;
    jitter_offsets_.resize(phases);
    ffxQueryDescUpscaleGetJitterOffset offset{};
    offset.header.type = FFX_API_QUERY_DESC_TYPE_UPSCALE_GETJITTEROFFSET;
    offset.phaseCount = phases;
    for (int32_t i = 0; i < phases; ++i) {
      auto& jitter = jitter_offsets_[i];
      offset.index = i;
      offset.pOutX = &jitter[0];
      offset.pOutY = &jitter[1];
      if (query(&context_, &offset.header) != FFX_API_RETURN_OK ||
          !std::isfinite(jitter[0]) || !std::isfinite(jitter[1]) ||
          std::abs(jitter[0]) > 0.5f || std::abs(jitter[1]) > 0.5f) return false;
    }
    return true;
  }
#endif

  void Bind(ID3D12PipelineState* pipeline, ID3D12RootSignature* root, const uint32_t (&params)[7]) {
    ID3D12DescriptorHeap* heaps[]{descriptors_.Get()};
    list_->SetDescriptorHeaps(1, heaps);
    list_->SetComputeRootSignature(root);
    list_->SetPipelineState(pipeline);
    list_->SetComputeRoot32BitConstants(0, std::size(params), params, 0);
  }

  void Transition(ID3D12Resource* resource, D3D12_RESOURCE_STATES before,
                  D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
    list_->ResourceBarrier(1, &barrier);
  }

  bool PrepareReadback(ID3D12Device* device) {
    if (readback_) return true;
    UINT64 bytes;
    const auto desc = composed_->GetDesc();
    device->GetCopyableFootprints(&desc, 0, 1, 0, &footprint_, nullptr, nullptr, &bytes);
    readback_stride_ = (bytes + D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT - 1) &
                       ~(UINT64(D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT) - 1);
    D3D12_RESOURCE_DESC buffer;
    ui::d3d12::util::FillBufferResourceDesc(buffer, readback_stride_ * 2, D3D12_RESOURCE_FLAG_NONE);
    readback_ = Allocate(device, ui::d3d12::util::kHeapPropertiesReadback, buffer,
                         D3D12_RESOURCE_STATE_COPY_DEST);
    return bool(readback_);
  }

  void CaptureImage(ID3D12Resource* texture, uint32_t index) {
    D3D12_TEXTURE_COPY_LOCATION src{};
    src.pResource = texture;
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    D3D12_TEXTURE_COPY_LOCATION dst{};
    dst.pResource = readback_.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint = footprint_;
    dst.PlacedFootprint.Offset = readback_stride_ * index;
    Transition(texture, kRead, D3D12_RESOURCE_STATE_COPY_SOURCE);
    list_->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    Transition(texture, D3D12_RESOURCE_STATE_COPY_SOURCE, kRead);
  }

  void SaveCapture(uint32_t width, uint32_t height, uint64_t swap) const {
    const auto log = REXCVAR_GET(log_file);
    if (log.empty()) return;
    const auto path = std::filesystem::u8path(log);
    void* mapped = nullptr;
    const D3D12_RANGE range{0, static_cast<SIZE_T>(readback_stride_) * 2}, none{};
    if (FAILED(readback_->Map(0, &range, &mapped))) return;
    const char* stages[]{"scene", "hud"};
    for (size_t index = 0; index < std::size(stages); ++index) {
      auto name = path.stem();
      name += fmt::format("-{}-live-{}-{}-{}.bmp", provider_ == SceneUpscaler::kXeSS ? "xess" : "fsr",
                          height, swap, stages[index]);
      if (SaveSceneBmp(path.parent_path() / name, width, height,
                                     static_cast<const uint8_t*>(mapped) + readback_stride_ * index,
                                     footprint_.Footprint.RowPitch)) {
        REXGPU_INFO("[Majin {} live] capture={}x{} frame={} stage={} file={}",
                    Name(), width, height, swap, stages[index], name.string());
      }
    }
    readback_->Unmap(0, &none);
  }

  void Disable(const char* reason) {
    failed_ = true;
    REXGPU_WARN("[Majin {} live] disabled after {}; using regular presentation", Name(), reason);
  }

  const char* Name() const { return provider_ == SceneUpscaler::kXeSS ? "XeSS" : "FSR"; }

  const SceneUpscaler provider_;
#ifdef MAJIN_HAS_XESS_SR
  XeSSLiveProvider xess_;
#endif
#ifdef MAJIN_HAS_FSR31_PROBE
  HMODULE library_ = nullptr;
  ffxContext context_ = nullptr;
  decltype(&ffxDispatch) dispatch_ = nullptr;
  decltype(&ffxDestroyContext) destroy_ = nullptr;
#endif
  Microsoft::WRL::ComPtr<ID3D12RootSignature> unpack_root_, composite_root_;
  Microsoft::WRL::ComPtr<ID3D12PipelineState> unpack_, composite_;
  Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> descriptors_;
  uint32_t descriptor_increment_ = 0;
  Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> list_;
  Microsoft::WRL::ComPtr<ID3D12Fence> fence_;
  struct Commands {
    Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator;
    uint64_t submission = 0;
  };
  std::array<Commands, 3> slots_{};
  size_t next_slot_ = 0;
  Resource before_, after_, upscaled_, composed_, readback_;
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint_{};
  uint64_t readback_stride_ = 0, submission_ = 0, last_swap_ = 0;
  std::chrono::steady_clock::time_point last_time_{};
  std::vector<std::array<float, 2>> jitter_offsets_;
  bool last_jittered_ = false;
  bool failed_ = false;
};

class SceneUpscaleSession {
 public:
  explicit SceneUpscaleSession(SceneUpscaler mode) : mode_(mode) {}

  SceneUpscaler mode() const { return mode_; }
  SceneUpscaleLive* effect() const { return effect_.get(); }

  SceneUpscaleLive& GetOrCreate() {
    if (!effect_) effect_ = std::make_unique<SceneUpscaleLive>(mode_);
    return *effect_;
  }

  void Release() { effect_.reset(); }

  template <typename WaitForQueue>
  std::string_view Switch(SceneUpscaler mode, ID3D12Device* device, uint32_t width, uint32_t height,
                          WaitForQueue wait_for_queue) {
    if (mode == mode_ && (mode == SceneUpscaler::kOff || (effect_ && !effect_->failed()))) {
      return "applied";
    }
    if (!wait_for_queue()) return "queue";
    std::unique_ptr<SceneUpscaleLive> next;
    if (mode != SceneUpscaler::kOff) {
      next = std::make_unique<SceneUpscaleLive>(mode);
      if (!next->Prepare(device, width, height)) return "unavailable";
    }
    effect_ = std::move(next);
    mode_ = mode;
    return "applied";
  }

 private:
  SceneUpscaler mode_;
  std::unique_ptr<SceneUpscaleLive> effect_;
};

}  // namespace
}  // namespace rex::graphics::d3d12
