#pragma once

#include <filesystem>
#include <fstream>
#include <vector>

namespace rex::graphics::d3d12 {
namespace {

bool SaveSceneBmp(const std::filesystem::path& path, uint32_t width, uint32_t height,
                    const void* pixels, uint32_t pitch) {
  BITMAPFILEHEADER header{};
  BITMAPINFOHEADER info{};
  static_assert(sizeof(header) == 14 && sizeof(info) == 40);
  header.bfType = 0x4d42;
  header.bfOffBits = sizeof(header) + sizeof(info);
  header.bfSize = header.bfOffBits + width * height * 4;
  info.biSize = sizeof(info);
  info.biWidth = width;
  info.biHeight = -static_cast<LONG>(height);
  info.biPlanes = 1;
  info.biBitCount = 32;
  info.biCompression = BI_RGB;
  std::ofstream file(path, std::ios::binary);
  file.write(reinterpret_cast<const char*>(&header), sizeof(header));
  file.write(reinterpret_cast<const char*>(&info), sizeof(info));
  std::vector<uint32_t> row(width);
  for (uint32_t y = 0; y < height && file; ++y) {
    const auto* src = reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(pixels) + y * pitch);
    for (uint32_t x = 0; x < width; ++x) {
      const uint32_t value = src[x];
      row[x] = 0xff000000u | ((value & 0xffu) << 16) | (value & 0xff00u) |
               ((value >> 16) & 0xffu);
    }
    file.write(reinterpret_cast<const char*>(row.data()), width * sizeof(uint32_t));
  }
  file.close();
  return bool(file);
}

}  // namespace
}  // namespace rex::graphics::d3d12
