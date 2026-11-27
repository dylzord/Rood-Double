#pragma once

#include <emmintrin.h>

#include <algorithm>

#include "Core/Types.hpp"

namespace VS::Render {
// Untextured rectangles have a constant source color. Paint eight 15-bit
// pixels at a time instead of invoking the full texture shader per pixel.
inline void PaintSolidSpan(u16* destination, usize count, u16 color, bool blend,
                           int mode, bool set_mask, bool check_mask) {
  const u16 mask = set_mask ? 0x8000 : 0;
  if (!blend && !check_mask) {
    std::fill_n(destination, count, static_cast<u16>(color | mask));
    return;
  }
  const auto zero = _mm_setzero_si128(), limit = _mm_set1_epi16(31);
  const auto red = _mm_set1_epi16(color & 31);
  const auto green = _mm_set1_epi16((color >> 5) & 31);
  const auto blue = _mm_set1_epi16((color >> 10) & 31);
  const auto mix = [&](const __m128i old, const __m128i source) {
    switch (mode) {
      case 0:
        return _mm_srli_epi16(_mm_add_epi16(old, source), 1);
      case 1:
        return _mm_min_epi16(limit, _mm_add_epi16(old, source));
      case 2:
        return _mm_max_epi16(zero, _mm_sub_epi16(old, source));
      default:
        return _mm_min_epi16(limit,
                             _mm_add_epi16(old, _mm_srli_epi16(source, 2)));
    }
  };
  usize i = 0;
  for (; i + 8 <= count; i += 8) {
    const auto old =
        _mm_loadu_si128(reinterpret_cast<const __m128i*>(destination + i));
    auto r = red, g = green, b = blue;
    if (blend) {
      r = mix(_mm_and_si128(old, limit), red);
      g = mix(_mm_and_si128(_mm_srli_epi16(old, 5), limit), green);
      b = mix(_mm_and_si128(_mm_srli_epi16(old, 10), limit), blue);
    }
    auto value =
        _mm_or_si128(_mm_or_si128(r, _mm_slli_epi16(g, 5)),
                     _mm_or_si128(_mm_slli_epi16(b, 10),
                                  _mm_set1_epi16(static_cast<short>(mask))));
    if (check_mask) {
      const auto keep = _mm_srai_epi16(old, 15);
      value =
          _mm_or_si128(_mm_and_si128(keep, old), _mm_andnot_si128(keep, value));
    }
    _mm_storeu_si128(reinterpret_cast<__m128i*>(destination + i), value);
  }
  for (; i < count; ++i) {
    const u16 old = destination[i];
    if (check_mask && (old & 0x8000)) continue;
    const auto channel = [&](int shift) {
      const int source = (color >> shift) & 31, target = (old >> shift) & 31;
      if (!blend) return source;
      switch (mode) {
        case 0:
          return (target + source) >> 1;
        case 1:
          return std::min(31, target + source);
        case 2:
          return std::max(0, target - source);
        default:
          return std::min(31, target + (source >> 2));
      }
    };
    destination[i] = static_cast<u16>(channel(0) | (channel(5) << 5) |
                                      (channel(10) << 10) | mask);
  }
}
}  // namespace VS::Render
