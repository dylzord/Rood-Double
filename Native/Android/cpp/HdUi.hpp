#pragma once

#include <span>
#include <vector>

#include "Core/Types.hpp"

namespace VS::Android::HdUi {

inline constexpr int Scale = 8;

struct Image {
  int u = 0, v = 0, width = 0, height = 0;
  std::vector<u32> argb;

  u32 Sample(int x, int y) const;
};

void Load();
void DecodePending();
void Invalidate(int x, int y, int width, int height);
const Image* BattleLabel(int page_x, int page_y, u16 clut,
                         int left, int top, int right, int bottom);
const Image* Find(std::span<const u16> vram, int page_x, int page_y, u16 clut,
                  int left, int top, int right, int bottom,
                  std::span<const u8> known = {});

}  // namespace VS::Android::HdUi
