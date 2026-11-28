#include "HdUi.hpp"

#include <SDL3/SDL_log.h>
#include <SDL3/SDL_system.h>
#include <jni.h>

#include <algorithm>
#include <compare>
#include <cstdio>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>

#include "Render/PageSpace.hpp"

#define XXH_INLINE_ALL
#include "../third_party/xxhash.h"

namespace VS::Android::HdUi {
namespace {
using VS::Render::PageSpace;

struct Replacement {
  std::string name;
  u64 hash = 0;
  Image image;
  bool tried = false;
};

struct PageKey {
  int x, y, palette_x, palette_y;
  auto operator<=>(const PageKey&) const = default;
};

std::unordered_map<u64, std::vector<Replacement>> by_palette;
std::map<PageKey, std::vector<Replacement*>> matches;
std::vector<Replacement*> pending;
const Image* battle_digits = nullptr;
const Image* battle_miss_font = nullptr;

bool Overlaps(int x, int y, int w, int h, int a, int b, int c, int d) {
  return x < a + c && x + w > a && y < b + d && y + h > b;
}

bool IsKnown(std::span<const u8> known, usize first, usize count) {
  return known.empty() || std::ranges::all_of(known.subspan(first, count),
                                             [](u8 word) { return word != 0; });
}

std::optional<u64> HashCrop(std::span<const u16> vram, int x, int y,
                             const Image& image, std::span<const u8> known) {
  XXH3_state_t hash;
  XXH3_64bits_reset(&hash);
  const int left = x + image.u / 4;
  const int words = (image.u + image.width) / 4 - image.u / 4;
  for (int row = 0; row < image.height; ++row) {
    const auto start = static_cast<usize>(y + image.v + row) * PageSpace::Width + left;
    if (!IsKnown(known, start, words)) return std::nullopt;
    XXH3_64bits_update(&hash, vram.data() + start, words * sizeof(u16));
  }
  return XXH3_64bits_digest(&hash);
}

void Decode(Replacement& replacement) {
  auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
  if (!env || env->PushLocalFrame(5) != JNI_OK) return;
  auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
  if (activity) {
    auto type = env->GetObjectClass(activity);
    auto method =
        env->GetMethodID(type, "decodeHdUiTexture", "(Ljava/lang/String;II)[I");
    if (method) {
      auto name = env->NewStringUTF(replacement.name.c_str());
      auto& image = replacement.image;
      const int width = image.width * Scale, height = image.height * Scale;
      auto array = static_cast<jintArray>(
          env->CallObjectMethod(activity, method, name, width, height));
      if (array && env->GetArrayLength(array) == width * height) {
        image.argb.resize(width * height);
        env->GetIntArrayRegion(array, 0, width * height,
                               reinterpret_cast<jint*>(image.argb.data()));
        SDL_Log("HD UI matched %s", replacement.name.c_str());
      }
    }
  }
  if (env->ExceptionCheck()) {
    env->ExceptionDescribe();
    env->ExceptionClear();
  }
  if (replacement.image.argb.empty())
    SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "Could not decode HD UI texture %s",
                replacement.name.c_str());
  env->PopLocalFrame(nullptr);
}

const Image* LoadBattleFont(u64 palette, u64 hash, int top, int width, int height) {
  const auto entries = by_palette.find(palette);
  if (entries == by_palette.end()) return nullptr;
  const auto font = std::ranges::find_if(entries->second, [&](const auto& replacement) {
    const auto& image = replacement.image;
    return replacement.hash == hash && image.u == 0 && image.v == top &&
           image.width == width && image.height == height;
  });
  if (font == entries->second.end()) return nullptr;
  font->tried = true;
  Decode(*font);
  return font->image.argb.empty() ? nullptr : &font->image;
}
}  // namespace

u32 Image::Sample(int x, int y) const {
  x = std::clamp(x - u * Scale, 0, width * Scale - 1);
  y = std::clamp(y - v * Scale, 0, height * Scale - 1);
  return argb[static_cast<usize>(y) * width * Scale + x];
}

void Load() {
  battle_digits = nullptr;
  battle_miss_font = nullptr;
  pending.clear();
  matches.clear();
  by_palette.clear();
  auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
  if (!env || env->PushLocalFrame(5) != JNI_OK) return;
  auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
  int count = 0, available = 0;
  if (activity) {
    auto type = env->GetObjectClass(activity);
    auto method =
        env->GetMethodID(type, "listHdUiTextures", "()[Ljava/lang/String;");
    auto files =
        method
            ? static_cast<jobjectArray>(env->CallObjectMethod(activity, method))
            : nullptr;
    available = files ? env->GetArrayLength(files) : 0;
    for (int i = 0; i < available; ++i) {
      auto file = static_cast<jstring>(env->GetObjectArrayElement(files, i));
      const char* name = env->GetStringUTFChars(file, nullptr);
      if (!name) break;
      Replacement replacement;
      auto& image = replacement.image;
      unsigned long long hash = 0, palette = 0;
      int end = 0;
      const int fields = std::sscanf(
          name, "texpage-STP4-%16llx-%16llx-64x256-%d-%d-%dx%d-P0-15.png%n",
          &hash, &palette, &image.u, &image.v, &image.width, &image.height,
          &end);
      if (fields == 6 && end > 0 && name[end] == '\0' && image.u >= 0 &&
          image.v >= 0 && image.width > 0 && image.height > 0 &&
          image.u <= 256 - image.width && image.v <= 256 - image.height) {
        replacement.name = name;
        replacement.hash = hash;
        by_palette[palette].push_back(std::move(replacement));
        ++count;
      }
      env->ReleaseStringUTFChars(file, name);
      env->DeleteLocalRef(file);
    }
  }
  if (env->ExceptionCheck()) {
    env->ExceptionDescribe();
    env->ExceptionClear();
  }
  env->PopLocalFrame(nullptr);
  SDL_Log("HD UI loaded %d of %d replacement entries", count, available);

  // Bind floating combat feedback up front so even the first popup is HD.
  battle_digits = LoadBattleFont(0x9F8A5175F34347CA, 0x0F13A213B8EAF218, 0, 144, 12);
  battle_miss_font = LoadBattleFont(0x949BF2FB15C35AF8, 0xC5DBCE552D387569, 75, 252, 21);
}

void DecodePending() {
  // The rasterizer runs inside the game fiber. Enter Java from the SDL
  // thread's original stack once the game has yielded back to the host.
  for (auto* replacement : pending) Decode(*replacement);
  pending.clear();
}

void Invalidate(int x, int y, int width, int height) {
  if (matches.empty()) return;
  if (x < 0 || y < 0 || x + width > PageSpace::Width ||
      y + height > PageSpace::Height) {
    matches.clear();
    return;
  }
  std::erase_if(matches, [&](const auto& entry) {
    const auto& key = entry.first;
    return Overlaps(x, y, width, height, key.x, key.y, 64, 256) ||
           Overlaps(x, y, width, height, key.palette_x, key.palette_y, 16, 1);
  });
}

const Image* BattleLabel(int page_x, int page_y, u16 clut,
                         int left, int top, int right, int bottom) {
  if (page_x != 768 || page_y != 0) return nullptr;
  // Battle_DrawActorValueLabel submits one 8x12 quad per digit from U=64.
  constexpr u16 digit_palette = (223 << 6) | (832 / 16);
  if (clut == digit_palette &&
      left >= 64 && right <= 144 && left % 8 == 0 && right == left + 8 &&
      top == 0 && bottom == 12)
    return battle_digits;
  // Battle_DrawLockedFloatingLabel draws MISS from the M, I and S glyphs.
  constexpr u16 miss_palette = (223 << 6) | (864 / 16);
  if (clut == miss_palette && top == 86 && bottom == 96 &&
      ((left == 100 && right == 111) || (left == 70 && right == 74) ||
       (left == 160 && right == 169)))
    return battle_miss_font;
  return nullptr;
}

const Image* Find(std::span<const u16> vram, int page_x, int page_y, u16 clut,
                  int left, int top, int right, int bottom,
                  std::span<const u8> known) {
  if (by_palette.empty()) return nullptr;
  const PageKey key{page_x, page_y, (clut & 63) * 16, (clut >> 6) & 511};
  auto [entry, inserted] = matches.try_emplace(key);
  auto& images = entry->second;
  if (inserted) {
    const auto start = static_cast<usize>(key.palette_y) * PageSpace::Width +
                       key.palette_x;
    if (!IsKnown(known, start, 16)) return nullptr;
    const auto* palette = vram.data() + start;
    const auto hash = XXH3_64bits(palette, 16 * sizeof(u16));
    const auto candidates = by_palette.find(hash);
    if (candidates != by_palette.end()) {
      for (auto& replacement : candidates->second) {
        if (HashCrop(vram, page_x, page_y, replacement.image, known) ==
            replacement.hash)
          images.push_back(&replacement);
      }
    }
  }
  Replacement* best = nullptr;
  for (auto* replacement : images) {
    const auto& image = replacement->image;
    if (left >= image.u && top >= image.v && right <= image.u + image.width &&
        bottom <= image.v + image.height &&
        (!best ||
         image.width * image.height < best->image.width * best->image.height))
      best = replacement;
  }
  if (!best) return nullptr;
  if (!best->tried) {
    pending.push_back(best);
    best->tried = true;
  }
  return best->image.argb.empty() ? nullptr : &best->image;
}

}  // namespace VS::Android::HdUi
