#pragma once

#include <array>
#include <memory>
#include <span>
#include <vector>

#include "Core/Types.hpp"

namespace VS::Render {
// Ordered, integer-color presentation commands. The original page image stays
// on the CPU for game readbacks; these commands replace its scaled rasterizer.
struct RasterCommand {
  std::array<std::array<i32, 4>, 3> vertices{};  // x, y, RGB/15-bit color, UV
  std::array<i32, 4> clip{};                     // inclusive
  std::array<u32, 4> state{};                    // flags, source, width, window
  std::array<i32, 4> origin{};                   // page x/y, palette, margin
  std::array<i32, 4> mapping{};                  // native X and Y ratios
};
static_assert(sizeof(RasterCommand) == 112);
struct RasterGpuStorage;
struct RasterSource {
  int width = 0, height = 0;
  std::vector<u32> pixels;
  std::shared_ptr<const RasterGpuStorage> gpu;
};
struct RasterFrame {
  std::span<const RasterCommand> commands;
  std::span<const std::shared_ptr<const RasterSource>> sources;
};
inline constexpr u32 kRasterTextured = 1;
inline constexpr u32 kRasterGouraud = 2;
inline constexpr u32 kRasterSemi = 4;
inline constexpr u32 kRasterRaw = 8;
inline constexpr u32 kRasterDither = 16;
inline constexpr u32 kRasterMaskSet = 32;
inline constexpr u32 kRasterMaskCheck = 64;
inline constexpr u32 kRasterLit = 128;
// Triangle coordinates use 24.8 fixed point when precise geometry is supplied.
inline constexpr u32 kRasterSubpixel = 1 << 16;
inline constexpr u32 kRasterHdTexture = 1 << 17;
inline constexpr int kRasterSubpixelScale = 256;
inline constexpr u32 kRasterTriangle = 0;
inline constexpr u32 kRasterPaint = 1 << 8;
inline constexpr u32 kRasterUpload = 2 << 8;
inline constexpr u32 kRasterLine = 3 << 8;
inline constexpr u32 kRasterRectangle = 4 << 8;
inline constexpr u32 kRasterSnapshot = 5 << 8;
inline constexpr u32 kRasterClearMask = 6 << 8;
}  // namespace VS::Render
