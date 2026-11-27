#pragma once

#include <algorithm>
#include <array>

namespace VS::Render {
inline constexpr std::array<int, 4> kResolutionScales{1, 2, 3, 4};
struct PresentationSettings {
  int resolution_scale = 1;
  bool widescreen_3d = false;
  int output_width = 0;
  int output_height = 0;

  bool NativeOutput() const { return output_width > 0 && output_height > 0; }
};
inline int PresentationWidth(int width, int activeHeight,
                             const PresentationSettings& settings) {
  const int nativeWidth = width * settings.resolution_scale;
  if (!settings.widescreen_3d) return nativeWidth;
  const int denominator = (activeHeight > 240 ? 480 : 240) * 3;
  // Small offscreen targets retain their authored width, without overscan.
  return std::max(
      nativeWidth,
      (nativeWidth * activeHeight * 4 + denominator - 1) / denominator);
}
}  // namespace VS::Render
