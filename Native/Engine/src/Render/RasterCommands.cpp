#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <utility>

#include "Render/PageSpace.hpp"
#ifdef ROOD_ANDROID
#include "HdUi.hpp"
#include "Render/VulkanRenderer.hpp"
#endif

namespace VS::Render {
namespace {
#ifdef ROOD_ANDROID
// Keep pending sources small enough for the mobile storage-buffer limit.
constexpr usize kPendingSourceBytes = 40 * 1024 * 1024;
constexpr usize kPendingCommands = 32 * 1024;
// Palette updates can accumulate on an offscreen target for many frames.
// Each captured source takes a GPU allocation even for a few pixels.
constexpr usize kPendingSources = 512;
#endif
u32 Color(int r, int g, int b) {
  return static_cast<u32>(r | (g << 8) | (b << 16));
}
bool Overlaps(PageSpace::Rect a, PageSpace::Rect b) {
  return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h &&
         b.y < a.y + a.h;
}
bool OverlapsWrapped(PageSpace::Rect a, PageSpace::Rect b) {
  return Overlaps(a, b) ||
         (b.x + b.w > PageSpace::Width &&
          Overlaps(a, {0, b.y, b.x + b.w - PageSpace::Width, b.h}));
}
}  // namespace

void PageSpace::InvalidateRasterTextures(Rect area) const {
#ifdef ROOD_ANDROID
  Android::HdUi::Invalidate(area.x, area.y, area.w, area.h);
#endif
  if (!GpuRaster()) return;
  const bool wrapped = area.x < 0 || area.y < 0 || area.x + area.w > Width ||
                       area.y + area.h > Height;
  std::erase_if(m_rasterTextures, [&](const auto& entry) {
    return wrapped || OverlapsWrapped(area, entry.area);
  });
}

void PageSpace::ClearRasterCommands(const Surface& surface) const {
  surface.commands.clear();
  surface.sources.clear();
  surface.raster_source_bytes = 0;
#ifdef ROOD_ANDROID
  surface.raster_changed = false;
  surface.asset_writes = {};
#endif
}

#ifdef ROOD_ANDROID
void PageSpace::ReserveGpuRaster(Surface& surface, usize bytes) {
  if (surface.commands.size() >= kPendingCommands ||
      surface.sources.size() >= kPendingSources ||
      surface.raster_source_bytes + bytes > kPendingSourceBytes) {
    if (!FlushGpuSurface(surface, true))
      throw std::runtime_error("Vulkan could not compact its pending draw commands");
  }
  if (surface.raster_source_bytes + bytes > kPendingSourceBytes)
    throw std::runtime_error("Vulkan texture exceeds the drawing buffer limit");
}
#endif

void PageSpace::AppendRasterCommand(Surface& surface, RasterCommand command) {
#ifdef ROOD_ANDROID
  if (surface.dirty) return;
  const auto kind = command.state[0] & 0xf00;
  if (kind != kRasterClearMask && kind != kRasterUpload && kind != kRasterSnapshot) {
    surface.raster_changed = true;
    const auto& a = command.vertices[0];
    const auto& b = command.vertices[1];
    const auto& c = command.vertices[2];
    int x0 = std::min(a[0], b[0]), y0 = std::min(a[1], b[1]);
    int x1 = std::max(a[0], b[0]), y1 = std::max(a[1], b[1]);
    if (kind == kRasterTriangle) {
      x0 = std::min(x0, c[0]);
      y0 = std::min(y0, c[1]);
      x1 = std::max(x1, c[0]);
      y1 = std::max(y1, c[1]);
    } else if (kind == kRasterRectangle || kind == kRasterPaint) {
      --x1;
      --y1;
    }
    x0 = std::max(x0, command.clip[0]);
    y0 = std::max(y0, command.clip[1]);
    x1 = std::min(x1, command.clip[2]);
    y1 = std::min(y1, command.clip[3]);
    if (x0 <= x1 && y0 <= y1) {
      const auto& area = surface.area;
      // ResolveVram samples at floor(logical * scale). Invert that mapping
      // at both edges so adjacent menu strips do not appear to overlap.
      const auto resolve_bound = [](int p, int origin, PixelScale scale, int size) {
        const int edge = std::max(0, p - origin);
        return std::min(size, (edge * scale.denominator + scale.numerator - 1) /
                                  scale.numerator);
      };
      x0 = area.x + resolve_bound(x0, surface.margin, surface.scaleX, area.w);
      y0 = area.y + resolve_bound(y0, 0, surface.scaleY, area.h);
      x1 = area.x + resolve_bound(x1 + 1, surface.margin, surface.scaleX, area.w);
      y1 = area.y + resolve_bound(y1 + 1, 0, surface.scaleY, area.h);
      if (x0 < x1 && y0 < y1) {
        auto& previous = surface.asset_writes;
        if (previous.w > 0 && previous.h > 0) {
          x0 = std::min(x0, previous.x);
          y0 = std::min(y0, previous.y);
          x1 = std::max(x1, previous.x + previous.w);
          y1 = std::max(y1, previous.y + previous.h);
        }
        previous = {x0, y0, x1 - x0, y1 - y0};
      }
    }
  }
#endif
  surface.commands.push_back(command);
}

u32 PageSpace::RasterSourceIndex(Surface& surface,
                                 std::shared_ptr<const RasterSource> source) {
  const auto found = std::ranges::find(surface.sources, source);
  if (found != surface.sources.end())
    return static_cast<u32>(found - surface.sources.begin());
  const usize words = source->gpu ? static_cast<usize>(source->width) * source->height
                                  : source->pixels.size();
  surface.raster_source_bytes += words * sizeof(u32);
  surface.sources.push_back(std::move(source));
  return static_cast<u32>(surface.sources.size() - 1);
}

std::shared_ptr<const RasterSource> PageSpace::RasterTexture(Rect area, Rect sampled) {
#ifdef ROOD_ANDROID
  FlushGpuSurfaces(sampled);
#else
  (void)sampled;
#endif
  const auto found = std::ranges::find_if(m_rasterTextures, [&](const auto& entry) {
    const auto cached = entry.area;
    return cached.x == area.x && cached.y == area.y && cached.w == area.w &&
           cached.h == area.h;
  });
  if (found != m_rasterTextures.end()) return found->source;

#ifdef ROOD_ANDROID
  auto source = LightingRenderer().CaptureVram(area.x, area.y, area.w, area.h);
#else
  auto source = std::make_shared<RasterSource>();
  source->width = area.w;
  source->height = area.h;
  source->pixels.resize(static_cast<usize>(area.w) * area.h);
  for (int y = 0; y < area.h; ++y)
    for (int x = 0; x < area.w; ++x)
      source->pixels[static_cast<usize>(y) * area.w + x] = At(area.x + x, area.y + y);
#endif
  constexpr usize cache_entries = 128;
  if (m_rasterTextures.size() == cache_entries)
    m_rasterTextures.erase(m_rasterTextures.begin());
  m_rasterTextures.push_back({area, source});
  return source;
}

RasterCommand PageSpace::RasterState(const Prim& p, u32 kind, Rect uv) {
  auto& surface = *ActiveSurface();
  RasterCommand command{};
  command.clip = {m_areaX1, m_areaY1, m_areaX2, m_areaY2};
  SetRasterMapping(command, surface);
  command.state[0] =
      kind | (p.textured ? kRasterTextured : 0) |
      (p.gouraud ? kRasterGouraud : 0) | (p.semi ? kRasterSemi : 0) |
      (p.raw ? kRasterRaw : 0) |
      (m_dither && (p.gouraud || (p.textured && !p.raw)) ? kRasterDither : 0) |
      (m_maskSet ? kRasterMaskSet : 0) | (m_maskCheck ? kRasterMaskCheck : 0) |
      (m_litPrimitive && !p.semi ? kRasterLit : 0) |
      (static_cast<u32>(m_depth) << 12) | (static_cast<u32>(m_semiMode) << 14);
#ifdef ROOD_ANDROID
  if (const auto* image = p.replacement) {
    auto found = std::ranges::find_if(m_rasterHdTextures, [&](const auto& entry) {
      return entry.first == image;
    });
    if (found == m_rasterHdTextures.end()) {
      constexpr int scale = Android::HdUi::Scale;
      auto source = std::make_shared<RasterSource>();
      source->width = image->width * scale;
      source->height = image->height * scale;
      source->pixels = {static_cast<u32>(image->u * scale),
                        static_cast<u32>(image->v * scale),
                        static_cast<u32>(source->width),
                        static_cast<u32>(source->height)};
      source->pixels.insert(source->pixels.end(), image->argb.begin(), image->argb.end());
      m_rasterHdTextures.emplace_back(image, std::move(source));
      found = std::prev(m_rasterHdTextures.end());
    }
    command.state[0] = (command.state[0] | kRasterHdTexture) & ~kRasterDither;
    ReserveGpuRaster(surface, found->second->pixels.size() * sizeof(u32));
    command.state[1] = RasterSourceIndex(surface, found->second);
    return command;
  }
#endif
  if (p.textured) {
    const int width = m_depth == 0 ? 64 : m_depth == 1 ? 128 : 256;
    const int colors = m_depth == 0 ? 16 : m_depth == 1 ? 256 : 0;
    const int cx = (p.clut & 63) * 16, cy = (p.clut >> 6) & 511;
    const Rect page{m_pageX, m_pageY, width, 256};
    const Rect palette{cx, cy, colors, 1};
    // Resolve any outstanding writes before taking either input snapshot.
#ifdef ROOD_ANDROID
    const auto window_extent = [](int start, int length, u32 mask, u32 offset) {
      const int fixed = static_cast<int>(offset & mask);
      const int variable = 255 & ~static_cast<int>(mask);
      if (length >= 256) return std::pair{fixed, fixed | variable};
      if (mask == 0 && start >= 0 && start + length <= 256)
        return std::pair{start, start + length - 1};
      int lo = 255, hi = 0;
      for (int i = 0; i < length; ++i) {
        const int coordinate = ((start + i) & variable) | fixed;
        lo = std::min(lo, coordinate);
        hi = std::max(hi, coordinate);
      }
      return std::pair{lo, hi};
    };
    const auto [u0, u1] = window_extent(uv.x, uv.w, m_winMaskX, m_winOffX);
    const auto [v0, v1] = window_extent(uv.y, uv.h, m_winMaskY, m_winOffY);
    const int pixels_per_word = 256 / width;
    const int left = u0 / pixels_per_word, right = u1 / pixels_per_word;
    const Rect sampled{m_pageX + left, m_pageY + v0, right - left + 1, v1 - v0 + 1};
    if (colors) FlushGpuSurfaces(palette);
    ReserveGpuRaster(surface, (width * 256 + colors) * sizeof(u32));
#else
    (void)uv;
    const auto sampled = page;
#endif
    const auto texture = RasterTexture(page, sampled);
    const auto clut = colors ? RasterTexture(palette, palette) : nullptr;
    command.state[1] = RasterSourceIndex(surface, texture);
    if (clut)
      command.origin[2] = static_cast<i32>(RasterSourceIndex(surface, clut));
    command.state[2] = static_cast<u32>(width);
    command.state[3] =
        m_winMaskX | (m_winMaskY << 8) | (m_winOffX << 16) | (m_winOffY << 24);
  }
#ifdef ROOD_ANDROID
  else {
    ReserveGpuRaster(surface, 0);
  }
#endif
  return command;
}

void PageSpace::SetRasterMapping(RasterCommand& command, const Surface& surface) {
  command.origin = {surface.area.x, surface.area.y, 0, surface.margin};
  command.mapping = {surface.scaleX.numerator, surface.scaleX.denominator,
                     surface.scaleY.numerator, surface.scaleY.denominator};
}

void PageSpace::RecordTriangle(const Vertex& a, const Vertex& b,
                               const Vertex& c, const Prim& p) {
  auto& surface = *ActiveSurface();
  if (surface.dirty) return;
  const int u = std::min({a.u, b.u, c.u}), v = std::min({a.v, b.v, c.v});
  auto command = RasterState(p, kRasterTriangle,
      {u, v, std::max({a.u, b.u, c.u}) - u + 1,
       std::max({a.v, b.v, c.v}) - v + 1});
#ifdef ROOD_ANDROID
  const bool precise = false;
#else
  const bool precise = a.precise && b.precise && c.precise;
#endif
  if (precise) command.state[0] |= kRasterSubpixel;
  const Vertex* vertices[]{&a, &b, &c};
  for (int i = 0; i < 3; ++i) {
    const auto& v = *vertices[i];
    const int x =
        precise
            ? static_cast<int>(std::lround(v.precise_x * kRasterSubpixelScale))
            : v.x;
    const int y =
        precise
            ? static_cast<int>(std::lround(v.precise_y * kRasterSubpixelScale))
            : v.y;
    command.vertices[i] = {x, y, static_cast<i32>(Color(v.r, v.g, v.b)),
                           (v.u & 65535) | (v.v << 16)};
  }
  AppendRasterCommand(surface, command);
}

void PageSpace::RecordPaint(Surface& surface, i32 x, i32 y, u16 color,
                            bool blend) {
  if (surface.dirty) return;
  const int local_x = x - surface.area.x, local_y = y - surface.area.y;
  if (local_x < 0 || local_y < 0 || local_x >= surface.area.w ||
      local_y >= surface.area.h)
    return;
  const int dx = surface.scaleX.Map(local_x) + surface.margin;
  const int dy = surface.scaleY.Map(local_y);
  const int right = surface.scaleX.Map(local_x + 1) + surface.margin;
  const int bottom = surface.scaleY.Map(local_y + 1);
  if (right <= dx || bottom <= dy) return;
#ifdef ROOD_ANDROID
  ReserveGpuRaster(surface, 0);
#endif
  RasterCommand command{};
  command.vertices[0] = {dx, dy, color, 0};
  command.vertices[1] = {right, bottom, 0, 0};
  command.clip = {0, 0, surface.width - 1, surface.height - 1};
  command.state[0] = kRasterPaint | (blend ? kRasterSemi : 0) |
                     (m_maskSet ? kRasterMaskSet : 0) |
                     (m_maskCheck ? kRasterMaskCheck : 0) |
                     (static_cast<u32>(m_semiMode) << 14);
  // Text and flat HUD spans usually contain long runs of the same color.
  if (!surface.commands.empty()) {
    auto& previous = surface.commands.back();
    if (previous.state == command.state && previous.vertices[0][1] == dy &&
        previous.vertices[0][2] == color && previous.vertices[1][0] == dx &&
        previous.vertices[1][1] == bottom) {
      previous.vertices[1][0] = right;
      return;
    }
  }
  AppendRasterCommand(surface, command);
}

void PageSpace::RecordUpload(Surface& surface, Rect area,
                             std::optional<u16> uniform, bool sides) {
  const int x0 = std::max(area.x, surface.area.x);
  const int x1 = std::min(area.x + area.w, surface.area.x + surface.area.w);
  const int y0 = std::max(area.y, surface.area.y);
  const int y1 = std::min(area.y + area.h, surface.area.y + surface.area.h);
  if (x0 >= x1 || y0 >= y1) return;
  const bool covers_page = x0 == surface.area.x && x1 == surface.area.x + surface.area.w &&
                           y0 == surface.area.y && y1 == surface.area.y + surface.area.h;
  const bool full_width =
      sides && x0 == surface.area.x && x1 == surface.area.x + surface.area.w;
  if (covers_page && (sides || surface.dirty)) {
    ClearRasterCommands(surface);
    surface.dirty = false;
    surface.world = false;
  }
  if (surface.dirty) return;
  const int width = uniform ? 1 : x1 - x0;
  const int height = uniform ? 1 : y1 - y0;
#ifdef ROOD_ANDROID
  ReserveGpuRaster(surface, static_cast<usize>(width) * height * sizeof(u32));
#endif
  std::shared_ptr<const RasterSource> source;
#ifdef ROOD_ANDROID
  if (!uniform)
    source = LightingRenderer().CaptureVram(x0, y0, width, height);
  else
#endif
  {
  auto data = std::make_shared<RasterSource>();
  data->width = width;
  data->height = height;
  if (uniform) {
    data->pixels.push_back(*uniform);
  } else {
    data->pixels.reserve(static_cast<usize>(width) * height);
    for (int y = y0; y < y1; ++y)
      for (int x = x0; x < x1; ++x) data->pixels.push_back(At(x, y));
  }
  source = std::move(data);
  }
  RasterCommand command{};
  command.vertices[0] = {
      full_width ? 0 : surface.scaleX.Map(x0 - surface.area.x) + surface.margin,
      surface.scaleY.Map(y0 - surface.area.y), 0, 0};
  command.vertices[1] = {full_width
                             ? surface.width
                             : surface.scaleX.Map(x1 - surface.area.x) + surface.margin,
                         surface.scaleY.Map(y1 - surface.area.y), 0, 0};
  command.vertices[2] = {x0, y0, source->height, 0};
  command.clip = {0, 0, surface.width - 1, surface.height - 1};
  SetRasterMapping(command, surface);
  command.state = {kRasterUpload, RasterSourceIndex(surface, source),
                   static_cast<u32>(source->width), 0};
  AppendRasterCommand(surface, command);
}
}  // namespace VS::Render
