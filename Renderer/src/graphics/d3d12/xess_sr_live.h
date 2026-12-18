#pragma once

#include <xess/xess_d3d12.h>

namespace rex::graphics::d3d12 {
namespace {

class XeSSLiveProvider {
 public:
  XeSSLiveProvider() = default;
  XeSSLiveProvider(const XeSSLiveProvider&) = delete;
  XeSSLiveProvider& operator=(const XeSSLiveProvider&) = delete;

  ~XeSSLiveProvider() {
    if (context_) destroy_(context_);
    if (library_) FreeLibrary(library_);
  }

  bool Initialize(ID3D12Device* device, const std::filesystem::path& dll,
                  uint32_t input_width, uint32_t input_height,
                  uint32_t width, uint32_t height, uint32_t slots) {
    library_ = LoadLibraryExW(dll.c_str(), nullptr,
                            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!library_) {
      REXGPU_WARN("[Majin XeSS live] could not load libxess.dll, Windows error {}", GetLastError());
      return false;
    }
    const auto create = Load<decltype(&xessD3D12CreateContext)>("xessD3D12CreateContext");
    const auto init = Load<decltype(&xessD3D12Init)>("xessD3D12Init");
    const auto get_resolution = Load<decltype(&xessGetOptimalInputResolution)>("xessGetOptimalInputResolution");
    const auto get_properties = Load<decltype(&xessGetProperties)>("xessGetProperties");
    const auto check_driver = Load<decltype(&xessIsOptimalDriver)>("xessIsOptimalDriver");
    destroy_ = Load<decltype(destroy_)>("xessDestroyContext");
    execute_ = Load<decltype(execute_)>("xessD3D12Execute");
    if (!create || !init || !get_resolution || !get_properties || !check_driver || !destroy_ || !execute_) {
      REXGPU_WARN("[Majin XeSS live] libxess.dll is missing required exports");
      return false;
    }
    if (!Check(create(device, &context_), "create context")) return false;
    const auto driver = check_driver(context_);
    if (driver == XESS_RESULT_WARNING_OLD_DRIVER) {
      REXGPU_WARN("[Majin XeSS live] the current graphics driver is older than recommended by XeSS");
    } else if (!Check(driver, "check driver")) {
      return false;
    }

    xess_d3d12_init_params_t setup{};
    setup.outputResolution = {width, height};
    setup.qualitySetting = height == 1080 ? XESS_QUALITY_SETTING_ULTRA_QUALITY : XESS_QUALITY_SETTING_BALANCED;
    setup.initFlags = XESS_INIT_FLAG_INVERTED_DEPTH | XESS_INIT_FLAG_LDR_INPUT_COLOR |
                      XESS_INIT_FLAG_EXTERNAL_DESCRIPTOR_HEAP;
    xess_2d_t optimal{}, minimum{}, maximum{};
    if (!Check(get_resolution(context_, &setup.outputResolution, setup.qualitySetting,
                              &optimal, &minimum, &maximum), "query input resolution")) return false;
    if (optimal.x != input_width || optimal.y != input_height) {
      REXGPU_WARN("[Majin XeSS live] preset requires {}x{} instead of {}x{}",
                  optimal.x, optimal.y, input_width, input_height);
      return false;
    }
    if (!Check(init(context_, &setup), "initialize")) return false;

    xess_properties_t properties{};
    if (!Check(get_properties(context_, &setup.outputResolution, &properties), "query descriptor count")) {
      return false;
    }
    // Each command allocator has its own descriptors until its GPU fence completes.
    const auto count = uint64_t(properties.requiredDescriptorCount) * slots;
    const auto type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    const auto increment = device->GetDescriptorHandleIncrementSize(type);
    if (!count || count > UINT32_MAX / increment) return false;
    descriptor_bytes_per_slot_ = properties.requiredDescriptorCount * increment;
    const D3D12_DESCRIPTOR_HEAP_DESC heap{
        type, static_cast<UINT>(count), D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
    if (FAILED(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&descriptors_)))) return false;
    REXGPU_INFO("[Majin XeSS live] configured {}x{} to {}x{} preset={} descriptors_per_frame={}",
                input_width, input_height, width, height, height == 1080 ? "ultra_quality" : "balanced",
                properties.requiredDescriptorCount);
    return true;
  }

  bool Dispatch(ID3D12GraphicsCommandList* list, ID3D12Resource* color, ID3D12Resource* depth,
                ID3D12Resource* motion, ID3D12Resource* output, uint32_t width, uint32_t height,
                uint32_t slot, const std::array<float, 2>& jitter, bool reset) const {
    xess_d3d12_execute_params_t frame{};
    frame.pColorTexture = color;
    frame.pDepthTexture = depth;
    frame.pVelocityTexture = motion;
    frame.pOutputTexture = output;
    frame.jitterOffsetX = jitter[0];
    frame.jitterOffsetY = jitter[1];
    frame.exposureScale = 1.0f;
    frame.resetHistory = reset;
    frame.inputWidth = width;
    frame.inputHeight = height;
    frame.pDescriptorHeap = descriptors_.Get();
    frame.descriptorHeapOffset = slot * descriptor_bytes_per_slot_;
    return Check(execute_(context_, list, &frame), "dispatch");
  }

 private:
  template <typename Function>
  Function Load(const char* name) const {
    return reinterpret_cast<Function>(GetProcAddress(library_, name));
  }

  static bool Check(xess_result_t result, const char* operation) {
    if (result == XESS_RESULT_SUCCESS) return true;
    REXGPU_WARN("[Majin XeSS live] {} status={}", operation, int(result));
    return false;
  }

  HMODULE library_ = nullptr;
  xess_context_handle_t context_ = nullptr;
  decltype(&xessDestroyContext) destroy_ = nullptr;
  decltype(&xessD3D12Execute) execute_ = nullptr;
  Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> descriptors_;
  uint32_t descriptor_bytes_per_slot_ = 0;
};

}  // namespace
}  // namespace rex::graphics::d3d12
