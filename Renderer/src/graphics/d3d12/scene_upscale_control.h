#pragma once

#include <charconv>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string_view>
#include <utility>

namespace rex::graphics::d3d12 {
namespace {

enum class SceneUpscaler { kOff, kFsr31, kXeSS };

constexpr std::string_view UpscalerKey(SceneUpscaler mode) {
  switch (mode) {
    case SceneUpscaler::kOff: return "Off";
    case SceneUpscaler::kFsr31: return "FSR31";
    case SceneUpscaler::kXeSS: return "XeSS";
  }
  return "Off";
}

struct SceneUpscaleRequest {
  uint64_t sequence;
  SceneUpscaler mode;
};

class SceneUpscaleControl {
 public:
  explicit SceneUpscaleControl(std::filesystem::path path) : path_(std::move(path)) {}

  std::optional<SceneUpscaleRequest> Poll() {
    const auto now = std::chrono::steady_clock::now();
    if (path_.empty() || now < next_poll_) return std::nullopt;
    next_poll_ = now + std::chrono::milliseconds(100);
    std::ifstream file(path_, std::ios::binary);
    char buffer[32];
    file.read(buffer, sizeof(buffer));
    if (file.gcount() == std::streamsize(sizeof(buffer)) || !file.eof()) return std::nullopt;
    std::string_view input(buffer, size_t(file.gcount()));
    const auto separator = input.find(' ');
    if (separator == std::string_view::npos) return std::nullopt;
    uint64_t sequence = 0;
    const auto [end, error] = std::from_chars(input.data(), input.data() + separator, sequence);
    if (error != std::errc{} || end != input.data() + separator || sequence <= last_sequence_) {
      return std::nullopt;
    }
    const auto key = input.substr(separator + 1);
    for (auto mode : {SceneUpscaler::kOff, SceneUpscaler::kFsr31, SceneUpscaler::kXeSS}) {
      if (key == UpscalerKey(mode)) {
        last_sequence_ = sequence;
        return SceneUpscaleRequest{sequence, mode};
      }
    }
    return std::nullopt;
  }

  void Reply(uint64_t sequence, SceneUpscaler mode, std::string_view result) const {
    auto status = path_;
    status += L".status";
    auto temporary = status;
    temporary += L".tmp";
    std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
    file << sequence << ' ' << UpscalerKey(mode) << ' ' << result;
    file.close();
    if (file && MoveFileExW(temporary.c_str(), status.c_str(), MOVEFILE_REPLACE_EXISTING)) return;
    std::error_code error;
    std::filesystem::remove(temporary, error);
  }

 private:
  const std::filesystem::path path_;
  uint64_t last_sequence_ = 0;
  std::chrono::steady_clock::time_point next_poll_{};
};

}  // namespace
}  // namespace rex::graphics::d3d12
