#include "Render/PageSpace.hpp"

#include <emmintrin.h>

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "Core/Log.hpp"
#include "PixelSpan.hpp"  // NOLINT(build/include_subdir): local renderer helper
#ifdef ROOD_ANDROID
#include "HdUi.hpp"
#include "Render/VulkanRenderer.hpp"
#endif

namespace VS::Render {

namespace {

constexpr i32 kDither[4][4] = {
    {-4, 0, -3, 1},
    {2, -2, 3, -1},
    {-3, 1, -4, 0},
    {3, -1, 2, -2}};  // NOLINT(whitespace/indent_namespace)

i32 Sext11(u32 v) { return static_cast<i32>(v << 21) >> 21; }

i32 Clamp(i32 v, i32 lo, i32 hi) { return v < lo ? lo : (v > hi ? hi : v); }

i32 Unscale(i32 coordinate, int scale) {
  // Keep the selectable divisors constant in the pixel loop. A runtime divide
  // for each dither coordinate is expensive even for power-of-two scales.
  switch (scale) {
    case 2:
      return coordinate / 2;
    case 3:
      return coordinate / 3;
    case 4:
      return coordinate / 4;
    default:
      return coordinate;
  }
}

u32 Expand(u16 c) {
  const u32 r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
  return 0xFF000000u | ((b << 3 | b >> 2) << 16) | ((g << 3 | g >> 2) << 8) |
         (r << 3 | r >> 2);
}

}  // namespace

PageSpace::PageSpace() : m_px(static_cast<usize>(Width) * Height, 0)
#ifdef ROOD_ANDROID
                        , m_uploadKnown(m_px.size(), 1)
#endif
{}

std::expected<EffectPathTraceRange, std::string> EffectPathTraceRange::Parse(
    std::string_view text) {
  const auto colon = text.find(':');
  EffectPathTraceRange range{};
  const auto number = [](std::string_view value, u64& output) {
    const auto parsed =
        std::from_chars(value.data(), value.data() + value.size(), output);
    return parsed.ec == std::errc{} &&  // NOLINT(whitespace/braces)
           parsed.ptr == value.data() + value.size();
  };
  if (colon == std::string_view::npos ||
      !number(text.substr(0, colon), range.first) ||
      !number(text.substr(colon + 1), range.last) || range.first == 0 ||
      range.last < range.first) {
    return std::unexpected(
        "--trace-effect-paths requires first:last positive logical ticks");
  }
  return range;
}

void PageSpace::ConfigureEffectPathTrace(
    std::optional<EffectPathTraceRange> range) {
  if (range && (range->first == 0 || range->last < range->first)) {
    throw std::invalid_argument("Invalid effect-path trace range");
  }
  m_effectTraceRange = range;
  m_effectTrace = false;
}

void PageSpace::SetEffectPathTraceTick(u64 tick) {
  m_effectTrace = m_effectTraceRange && tick >= m_effectTraceRange->first &&
                  tick <= m_effectTraceRange->last;
  if (m_effectTrace) {
    VS_LOG_TRACE("effect-path", "{{\"kind\":\"frame\",\"logical_tick\":{}}}",
                 tick);
  }
}

void PageSpace::TracePrimitive(const u32* command,
                               std::span<const Vertex> vertices,
                               const Prim& primitive) const {
  if (!m_effectTrace || !primitive.semi ||
      !Core::IsLogEnabled(Core::LogLevel::Trace, "effect-path")) {
    return;
  }
  std::string points;
  for (const auto& vertex : vertices) {
    if (!points.empty()) points += ',';
    points += std::format(
        "{{\"screen\":[{},{}],\"raster\":[{},{}],"
        "\"uv\":[{},{}],\"rgb\":[{},{},{}]}}",
        vertex.x - m_offX, vertex.y - m_offY, vertex.x, vertex.y, vertex.u,
        vertex.v, vertex.r, vertex.g, vertex.b);
  }
  VS_LOG_TRACE(
      "effect-path",
      "{{\"kind\":\"primitive\",\"command_address\":{},\"opcode\":{},"
      "\"textured\":{},\"raw\":{},\"clut\":{},\"texture_page\":[{},{}],"
      "\"texture_depth\":{},\"blend\":{},\"draw_offset\":[{},{}],"
      "\"draw_area\":[{},{},{},{}],\"display\":[{},{},{},{}],"
      "\"display_lines\":[{},{}],"
      "\"vertices\":[{}]}}",
      reinterpret_cast<std::uintptr_t>(command), *command >> 24,
      primitive.textured, primitive.raw, primitive.clut, m_pageX, m_pageY,
      m_depth, m_semiMode, m_offX, m_offY, m_areaX1, m_areaY1, m_areaX2,
      m_areaY2, m_display.area.x, m_display.area.y, m_display.area.w,
      m_display.area.h, m_display.screenY, m_display.screenH, points);
}

PageSpace& GamePages() {
  static PageSpace pages;
  return pages;
}

// ------------------------------------------------------------------------------------------------
// transfers

void PageSpace::Fill(Rect r, u8 red, u8 green, u8 blue) {
  ++m_revision;
  InvalidateRasterTextures(r);
  const u16 c =
      static_cast<u16>((red >> 3) | ((green >> 3) << 5) | ((blue >> 3) << 10));
#ifdef ROOD_ANDROID
  if (GpuRaster() && r.w > 0 && r.h > 0) {
    FlushGpuSurfaces(r, true);
    LightingRenderer().WriteVram(r.x, r.y, r.w, r.h, {}, c, false, false);
  }
#endif
  for (i32 y = 0; y < r.h; ++y) {
    for (i32 x = 0; x < r.w; ++x) {
      const auto index = ((r.y + y) & (Height - 1)) * Width + ((r.x + x) & (Width - 1));
      m_px[index] = c;
#ifdef ROOD_ANDROID
      if (GpuRaster()) m_uploadKnown[index] = 1;
#endif
    }
  }
  SyncSurfaces(r, true, c);
}

void PageSpace::Upload(Rect r, const u16* pixels) {
  ++m_revision;
  InvalidateRasterTextures(r);
#ifdef ROOD_ANDROID
  if (GpuRaster() && r.w > 0 && r.h > 0) {
    FlushGpuSurfaces(r, !m_maskCheck);
    LightingRenderer().WriteVram(r.x, r.y, r.w, r.h,
        {pixels, static_cast<usize>(r.w) * r.h}, {}, m_maskSet, m_maskCheck);
  }
#endif
  for (i32 y = 0; y < r.h; ++y) {
    for (i32 x = 0; x < r.w; ++x) {
      const auto index = ((r.y + y) & (Height - 1)) * Width + ((r.x + x) & (Width - 1));
#ifdef ROOD_ANDROID
      if (GpuRaster()) {
        if (m_maskCheck && !m_uploadKnown[index]) continue;
        m_uploadKnown[index] = 1;
      }
#endif
      u16& d = m_px[index];
      if (m_maskCheck && (d & 0x8000)) {
        continue;
      }
      d = static_cast<u16>(pixels[y * r.w + x] | (m_maskSet ? 0x8000 : 0));
    }
  }
  SyncSurfaces(r);
}

void PageSpace::Download(Rect r, u16* pixels) const {
#ifdef ROOD_ANDROID
  if (GpuRaster() && r.w > 0 && r.h > 0) {
    FlushGpuSurfaces(r);
    LightingRenderer().ReadVram(r.x, r.y, r.w, r.h,
                               {pixels, static_cast<usize>(r.w) * r.h});
    return;
  }
#endif
  for (i32 y = 0; y < r.h; ++y) {
    for (i32 x = 0; x < r.w; ++x) {
      pixels[y * r.w + x] = At(r.x + x, r.y + y);
    }
  }
}

std::span<const u16> PageSpace::Pixels() const {
#ifdef ROOD_ANDROID
  if (GpuRaster()) {
    // Keep the upload-only cache for HD matching separate from readback.
    m_vramReadback.resize(static_cast<usize>(Width) * Height);
    Download({0, 0, Width, Height}, m_vramReadback.data());
    return m_vramReadback;
  }
#endif
  return m_px;
}

void PageSpace::Copy(Rect src, i32 dstX, i32 dstY) {
  ++m_revision;
  const Rect dst{dstX, dstY, src.w, src.h};
#ifdef ROOD_ANDROID
  if (GpuRaster() && src.w > 0 && src.h > 0) {
    FlushGpuSurfaces(src);
    FlushGpuSurfaces(dst);
    auto& renderer = LightingRenderer();
    const auto pixels = renderer.CaptureVram(src.x, src.y, src.w, src.h);
    renderer.WriteVram(dstX, dstY, *pixels, m_maskSet, m_maskCheck);
  }
#endif
  InvalidateRasterTextures(dst);
  std::optional<Surface> native_source;
  for (const auto& surface : m_surfaces)
    if (!surface.dirty && surface.area.x == src.x && surface.area.y == src.y &&
        surface.area.w == src.w && surface.area.h == src.h)
      native_source = surface;
  std::vector<u16> tmp(static_cast<usize>(src.w) * src.h);
#ifdef ROOD_ANDROID
  std::vector<u8> known;
  if (GpuRaster()) {
    known.resize(tmp.size());
    for (i32 y = 0; y < src.h; ++y)
      for (i32 x = 0; x < src.w; ++x) {
        const auto index = ((src.y + y) & (Height - 1)) * Width + ((src.x + x) & (Width - 1));
        const auto offset = static_cast<usize>(y) * src.w + x;
        tmp[offset] = m_px[index];
        known[offset] = m_uploadKnown[index];
      }
  } else
#endif
    Download(src, tmp.data());
  for (i32 y = 0; y < src.h; ++y) {
    for (i32 x = 0; x < src.w; ++x) {
      const auto index = ((dstY + y) & (Height - 1)) * Width + ((dstX + x) & (Width - 1));
      u16& d = m_px[index];
#ifdef ROOD_ANDROID
      if (GpuRaster() && m_maskCheck && !m_uploadKnown[index]) continue;
#endif
      if (m_maskCheck && (d & 0x8000)) {
        continue;
      }
      const auto offset = static_cast<usize>(y) * src.w + x;
      d = static_cast<u16>(tmp[offset] | (m_maskSet ? 0x8000 : 0));
#ifdef ROOD_ANDROID
      if (GpuRaster()) m_uploadKnown[index] = known[offset];
#endif
    }
  }
  SyncSurfaces(dst);
  if (native_source && !m_maskCheck && !m_maskSet) {
    for (auto& surface : m_surfaces) {
      if (surface.area.x == dstX && surface.area.y == dstY &&
          surface.area.w == src.w && surface.area.h == src.h) {
        surface.pixels = native_source->pixels;
        surface.world_mask = native_source->world_mask;
        surface.triangles = native_source->triangles;
        surface.commands = native_source->commands;
        surface.sources = native_source->sources;
        surface.raster_source_bytes = native_source->raster_source_bytes;
#ifdef ROOD_ANDROID
        surface.raster_changed = native_source->raster_changed;
        surface.asset_writes = native_source->asset_writes;
#endif
        surface.world = native_source->world;
        surface.dirty = false;
      }
    }
  }
}

// ------------------------------------------------------------------------------------------------
// state

void PageSpace::SetDrawArea(i32 x1, i32 y1, i32 x2, i32 y2) {
  m_areaX1 = Clamp(x1, 0, Width - 1);
  m_areaY1 = Clamp(y1, 0, Height - 1);
  m_areaX2 = Clamp(x2, 0, Width - 1);
  m_areaY2 = Clamp(y2, 0, Height - 1);
}

void PageSpace::SetDrawOffset(i32 x, i32 y) {
  m_offX = x;
  m_offY = y;
}

void PageSpace::SetTexturePage(u16 tpage) {
  m_pageX = (tpage & 0xF) * 64;
  m_pageY = (tpage & 0x10) ? 256 : 0;
  m_semiMode = (tpage >> 5) & 3;
  m_depth = (tpage >> 7) & 3;
}

void PageSpace::SetTextureWindow(u32 w) {
  m_winMaskX = (w & 0x1F) * 8;
  m_winMaskY = ((w >> 5) & 0x1F) * 8;
  m_winOffX = ((w >> 10) & 0x1F) * 8;
  m_winOffY = ((w >> 15) & 0x1F) * 8;
}

// ------------------------------------------------------------------------------------------------
// commands

usize PageSpace::Execute(std::span<const u32> w, bool world,
                         const Render_PrimitiveGeometry* geometry) {
  return Execute(w, world ? PrimitiveSpace::kWorld : PrimitiveSpace::kUi,
                 geometry);
}
usize PageSpace::Execute(std::span<const u32> w, PrimitiveSpace space,
                         const Render_PrimitiveGeometry* geometry) {
  const bool world = space == PrimitiveSpace::kWorld;
  m_previewPrimitive = space == PrimitiveSpace::kPreview;
  ++m_revision;
  m_mirrorUi = !world && !m_previewPrimitive;
  m_litPrimitive = world && geometry != nullptr;
  if (w.empty()) {
    return 0;
  }
  const u32 cmd = w[0] >> 24;
#ifdef ROOD_ANDROID
  if (GpuRaster() && cmd >= 0x20 && cmd < 0x80) EnsureGpuDrawSurface();
#endif
  auto color = [](u32 word) { return word & 0xFFFFFF; };
  auto vertexAt = [&](u32 xy, u32 col) {
    return Vertex{Sext11(xy) + m_offX,
                  Sext11(xy >> 16) + m_offY,
                  static_cast<i32>(col & 0xFF),
                  static_cast<i32>((col >> 8) & 0xFF),
                  static_cast<i32>((col >> 16) & 0xFF),
                  0,
                  0};
  };

  if (cmd == 0x02 && w.size() >= 3) {  // fill
    const u32 c = color(w[0]);
    Fill(
        {static_cast<i32>(w[1] & 0x3F0), static_cast<i32>((w[1] >> 16) & 0x1FF),
         static_cast<i32>(((w[2] & 0x3FF) + 15) & ~15),
         static_cast<i32>((w[2] >> 16) & 0x1FF)},
        static_cast<u8>(c), static_cast<u8>(c >> 8), static_cast<u8>(c >> 16));
    return 3;
  }
  if (cmd >= 0x20 && cmd < 0x40) {  // polygon
    Prim p;
    p.gouraud = cmd & 0x10;
    const bool quad = cmd & 0x08;
    p.textured = cmd & 0x04;
    p.semi = cmd & 0x02;
    p.raw = cmd & 0x01;
    const int n = quad ? 4 : 3;
    const usize required =
        1 + n + (p.gouraud ? n - 1 : 0) + (p.textured ? n : 0);
    if (w.size() < required) {
      return 0;
    }
    Vertex v[4]{};
    usize i = 1;
    u32 col = color(w[0]);
    for (int k = 0; k < n; ++k) {
      if (p.gouraud && k > 0) {
        col = color(w[i++]);
      }
      if (i >= w.size()) {
        return w.size();
      }
      v[k] = vertexAt(w[i++], col);
      if (p.textured) {
        const u32 uv = w[i++];
        v[k].u = static_cast<i32>(uv & 0xFF);
        v[k].v = static_cast<i32>((uv >> 8) & 0xFF);
        if (k == 0) {
          p.clut = static_cast<u16>(uv >> 16);
        } else if (k == 1) {
          SetTexturePage(static_cast<u16>(uv >> 16));
        }
      }
    }
    TracePrimitive(w.data(), std::span(v, static_cast<usize>(n)), p);
    if ((world || m_previewPrimitive) && geometry && geometry->count == n &&
        geometry->precise) {
      for (int k = 0; k < n; ++k) {
        v[k].precise = true;
        v[k].precise_x = geometry->screen[k][0] + m_offX;
        v[k].precise_y = geometry->screen[k][1] + m_offY;
      }
    }
    if (m_graphics.vulkan && world && geometry && geometry->count == n &&
        !p.semi) {
      if (auto* surface = ActiveSurface()) {
        const auto add = [&](int a, int b, int c) {
          SceneTriangle triangle{};
          const int corners[3]{a, b, c};
          for (int j = 0; j < 3; ++j) {
            const int k = corners[j];
            auto& vertex = triangle.vertices[j];
            std::copy_n(geometry->position[k], 3, vertex.position.begin());
            std::copy_n(geometry->previous[k], 3, vertex.previous.begin());
            vertex.previous[3] = 1;
            vertex.position[3] = geometry->depth[k];
            vertex.screen_uv = {
                (v[k].precise ? v[k].precise_x : v[k].x) - surface->area.x,
                (v[k].precise ? v[k].precise_y : v[k].y) - surface->area.y,
                static_cast<float>(v[k].u), static_cast<float>(v[k].v)};
            vertex.color = {v[k].r / 128.0f, v[k].g / 128.0f, v[k].b / 128.0f,
                            1};
          }
          const u32 page = static_cast<u32>(m_pageX / 64) |
                           (m_pageY ? 16u : 0u) |
                           static_cast<u32>(m_depth << 7);
          triangle.material = {page, p.clut,
                               (p.textured ? 1u : 0u) | (p.raw ? 2u : 0u),
                               geometry->room ? 1u : 0u};
          surface->triangles.push_back(triangle);
        };
        add(0, 1, 2);
        if (quad) add(1, 2, 3);
      }
    }
    bool full_background = false;
    if (auto* surface = ActiveSurface();
        surface && !world && !p.textured && quad) {
      const auto bounds = surface->area;
      const auto [left, right] = std::minmax_element(
          v, v + n, [](const auto& a, const auto& b) { return a.x < b.x; });
      const auto [top, bottom] = std::minmax_element(
          v, v + n, [](const auto& a, const auto& b) { return a.y < b.y; });
      full_background = left->x <= bounds.x &&
                        right->x >= bounds.x + bounds.w && top->y <= bounds.y &&
                        bottom->y >= bounds.y + bounds.h;
    }
#ifdef ROOD_ANDROID
    if (p.textured && ActiveSurface() && m_depth == 0) {
      Prim hd = p;
      // Floating values are projected from the world and may inherit a texture window.
      hd.replacement = quad ? Android::HdUi::BattleDigit(m_pageX, m_pageY, p.clut,
          v[0].u, v[0].v, v[3].u, v[3].v) : nullptr;
      if (!hd.replacement && m_mirrorUi && m_winMaskX == 0 && m_winMaskY == 0) {
        const auto [left, right] = std::minmax_element(v, v + n, [](auto a, auto b) { return a.u < b.u; });
        const auto [top, bottom] = std::minmax_element(v, v + n, [](auto a, auto b) { return a.v < b.v; });
        const Rect uv{left->u, top->v, right->u - left->u + 1, bottom->v - top->v + 1};
        if (!GpuRaster() || CanReplaceGpuTexture(p.clut, uv))
          hd.replacement = Android::HdUi::Find(m_px, m_pageX, m_pageY, p.clut,
              left->u, top->v, right->u, bottom->v,
              GpuRaster() ? std::span<const u8>(m_uploadKnown) : std::span<const u8>{});
      }
      if (hd.replacement && !GpuRaster()) {
        EnhancedPolygon(std::span(v, static_cast<usize>(n)), hd);
        m_mirrorUi = false;
      }
      if (GpuRaster()) p.replacement = hd.replacement;
    }
    if (GpuRaster()) {
      EnhancedPolygon(std::span(v, static_cast<usize>(n)), p, full_background);
      return i;
    }
#endif
    if (world || m_previewPrimitive || full_background)
      EnhancedPolygon(std::span(v, static_cast<usize>(n)), p, full_background);
    if (full_background) m_mirrorUi = false;
    Triangle(v[0], v[1], v[2], p);
    if (quad) {
      Triangle(v[1], v[2], v[3], p);
    }
    return i;
  }
  if (cmd >= 0x40 && cmd < 0x60) {  // line / polyline
    Prim p;
    p.gouraud = cmd & 0x10;
    p.semi = cmd & 0x02;
    const bool poly = cmd & 0x08;
    if (w.size() < (p.gouraud ? 4u : 3u)) {
      return 0;
    }
    usize i = 1;
    u32 col = color(w[0]);
    Vertex prev = vertexAt(w[i++], col);
    for (;;) {
      if (i >= w.size()) {
        break;
      }
      if (poly && (w[i] & 0xF000F000) == 0x50005000) {
        ++i;
        break;
      }
      if (p.gouraud) {
        col = color(w[i++]);
      }
      if (i >= w.size()) {
        break;
      }
      Vertex next = vertexAt(w[i++], col);
      if (m_effectTrace && p.semi) {
        const std::array segment{prev, next};
        TracePrimitive(w.data(), segment, p);
      }
#ifdef ROOD_ANDROID
      if (GpuRaster()) {
        EnhancedLine(prev, next, p);
      } else {
#endif
      if (world || m_previewPrimitive) EnhancedLine(prev, next, p);
      Line(prev, next, p);
#ifdef ROOD_ANDROID
      }
#endif
      prev = next;
      if (!poly) {
        break;
      }
    }
    return i;
  }
  if (cmd >= 0x60 && cmd < 0x80) {  // rectangle / sprite
    Prim p;
    p.textured = cmd & 0x04;
    p.semi = cmd & 0x02;
    p.raw = cmd & 0x01;
    const usize required =
        2 + (p.textured ? 1 : 0) + (((cmd >> 3) & 3) == 0 ? 1 : 0);
    if (w.size() < required) {
      return 0;
    }
    usize i = 1;
    const u32 col = color(w[0]);
    const u32 xy = w[i++];
    i32 u = 0, v = 0;
    if (p.textured) {
      const u32 uv = w[i++];
      u = static_cast<i32>(uv & 0xFF);
      v = static_cast<i32>((uv >> 8) & 0xFF);
      p.clut = static_cast<u16>(uv >> 16);
    }
    i32 rw = 1, rh = 1;
    switch ((cmd >> 3) & 3) {
      case 0:
        rw = static_cast<i32>(w[i] & 0x3FF),
        rh = static_cast<i32>((w[i] >> 16) & 0x1FF), ++i;
        break;
      case 1:
        rw = rh = 1;
        break;
      case 2:
        rw = rh = 8;
        break;
      default:
        rw = rh = 16;
        break;
    }
    const auto origin = vertexAt(xy, col);
    if (m_effectTrace && p.semi) {
      std::array<Vertex, 4> corners{origin, origin, origin, origin};
      corners[1].x += rw;
      corners[2].y += rh;
      corners[3].x += rw;
      corners[3].y += rh;
      for (usize corner = 0; corner < corners.size(); ++corner) {
        corners[corner].u = u + ((corner & 1) ? rw : 0);
        corners[corner].v = v + ((corner & 2) ? rh : 0);
      }
      TracePrimitive(w.data(), corners, p);
    }
    const auto* surface = ActiveSurface();
    const bool full_background =
        surface && !p.textured && origin.x <= surface->area.x &&
        origin.y <= surface->area.y &&
        origin.x + rw >= surface->area.x + surface->area.w &&
        origin.y + rh >= surface->area.y + surface->area.h;
#ifdef ROOD_ANDROID
    if (p.textured && rw > 0 && rh > 0 && m_mirrorUi && surface && m_depth == 0 &&
        m_winMaskX == 0 && m_winMaskY == 0 &&
        (!GpuRaster() || CanReplaceGpuTexture(p.clut, {u, v, rw, rh}))) {
      Prim hd = p;
      hd.replacement = Android::HdUi::Find(m_px, m_pageX, m_pageY, p.clut,
            u, v, u + rw - 1, v + rh - 1,
            GpuRaster() ? std::span<const u8>(m_uploadKnown) : std::span<const u8>{});
      if (hd.replacement && !GpuRaster()) {
        EnhancedRectangle(origin.x, origin.y, rw, rh, u, v, col, hd);
        m_mirrorUi = false;
      }
      if (GpuRaster()) p.replacement = hd.replacement;
    }
    if (GpuRaster()) {
      EnhancedRectangle(origin.x, origin.y, rw, rh, u, v, col, p);
      return i;
    }
#endif
    if (world || m_previewPrimitive || full_background)
      EnhancedRectangle(origin.x, origin.y, rw, rh, u, v, col, p);
    if (full_background) m_mirrorUi = false;
    Rectangle(origin.x, origin.y, rw, rh, u, v, col, p);
    return i;
  }
  if (cmd == 0x80 && w.size() >= 4) {  // copy within the page space
    Copy(
        {static_cast<i32>(w[1] & 0x3FF), static_cast<i32>((w[1] >> 16) & 0x1FF),
         static_cast<i32>(((w[3] - 1) & 0x3FF) + 1),
         static_cast<i32>((((w[3] >> 16) - 1) & 0x1FF) + 1)},
        static_cast<i32>(w[2] & 0x3FF), static_cast<i32>((w[2] >> 16) & 0x1FF));
    return 4;
  }
  switch (cmd) {
    case 0xE1:
      SetTexturePage(static_cast<u16>(w[0] & 0x1FF));
      m_dither = (w[0] >> 9) & 1;
      return 1;
    case 0xE2:
      SetTextureWindow(w[0]);
      return 1;
    case 0xE3:
      m_areaX1 = static_cast<i32>(w[0] & 0x3FF);
      m_areaY1 = static_cast<i32>((w[0] >> 10) & 0x1FF);
      return 1;
    case 0xE4:
      m_areaX2 = static_cast<i32>(w[0] & 0x3FF);
      m_areaY2 = static_cast<i32>((w[0] >> 10) & 0x1FF);
      return 1;
    case 0xE5:
      m_offX = Sext11(w[0]), m_offY = Sext11(w[0] >> 11);
      return 1;
    case 0xE6:
      m_maskSet = w[0] & 1, m_maskCheck = (w[0] >> 1) & 1;
      return 1;
    case 0x00:
    case 0x01:
    default:
      return 1;  // no-op, cache clear, or unsupported command
  }
}

// ------------------------------------------------------------------------------------------------
// pixels

[[clang::always_inline]] u16 PageSpace::Texel(i32 u, i32 v, u16 clut) const {
  u = (u & ~static_cast<i32>(m_winMaskX)) |
      static_cast<i32>(m_winOffX & m_winMaskX);
  v = (v & ~static_cast<i32>(m_winMaskY)) |
      static_cast<i32>(m_winOffY & m_winMaskY);
  u &= 0xFF;
  v &= 0xFF;
  const i32 cx = (clut & 0x3F) * 16, cy = (clut >> 6) & 0x1FF;
  switch (m_depth) {
    case 0: {
      const u16 word = At(m_pageX + u / 4, m_pageY + v);
      return At(cx + ((word >> ((u & 3) * 4)) & 0xF), cy);
    }
    case 1: {
      const u16 word = At(m_pageX + u / 2, m_pageY + v);
      return At(cx + ((word >> ((u & 1) * 8)) & 0xFF), cy);
    }
    default:
      return At(m_pageX + u, m_pageY + v);
  }
}

[[clang::always_inline]] void PageSpace::Plot(i32 x, i32 y, i32 r, i32 g, i32 b,
                                              i32 u, i32 v, const Prim& p,
                                              bool dither) {
  if (x < m_areaX1 || x > m_areaX2 || y < m_areaY1 || y > m_areaY2) {
    return;
  }
  Surface* surface = ActiveSurface();
  if (m_nativeDraw && (!surface || x < 0 || y < 0 || x >= surface->width ||
                       y >= surface->height))
    return;
  i32 rr, gg, bb;
  bool blend = p.semi;
  u16 top = 0;
  int alpha = 255;
#ifdef ROOD_ANDROID
  if (p.replacement) {
    const u32 pixel = p.replacement->Sample(u, v);
    if (!pixel) return;
    alpha = pixel >> 24;
    if (alpha == 0) return;
    const bool stp = alpha <= 128;
    blend = p.semi && stp;
    top = stp ? 0x8000 : 0;
    alpha = stp ? std::min(255, alpha * 2) : 255;
    rr = (pixel >> 16) & 255;
    gg = (pixel >> 8) & 255;
    bb = pixel & 255;
    if (!p.raw) {
      rr = rr * r >> 7;
      gg = gg * g >> 7;
      bb = bb * b >> 7;
    }
    dither = false;
  } else
#endif
  if (p.textured) {
    const u16 t = Texel(u, v, p.clut);
    if (t == 0) {
      return;  // fully transparent texel
    }
    blend = p.semi && (t & 0x8000);
    top = t & 0x8000;
    const i32 tr = (t & 31) << 3, tg = ((t >> 5) & 31) << 3,
              tb = ((t >> 10) & 31) << 3;
    if (p.raw) {
      rr = tr, gg = tg, bb = tb;
    } else {
      rr = (tr * r) >> 7, gg = (tg * g) >> 7, bb = (tb * b) >> 7;
    }
  } else {
    rr = r, gg = g, bb = b;
  }
  if (m_nativeDraw && !surface->world_mask.empty()) {
    const usize index = static_cast<usize>(y) * surface->width + x;
    if (m_maskCheck && (surface->pixels[index] & 0x8000)) return;
    surface->world_mask[index] = m_litPrimitive && !p.semi ? 1 : 0;
  }
  if (dither) {
    const int scale = m_presentation.resolution_scale;
    const int dx = !m_nativeDraw ? x : !surface->ditherX.empty() ? surface->ditherX[x] :
                       surface->area.x + Unscale(x - surface->margin, scale);
    const int dy = !m_nativeDraw ? y : !surface->ditherY.empty() ? surface->ditherY[y] :
                       surface->area.y + Unscale(y, scale);
    const i32 dv = kDither[dy & 3][dx & 3];
    rr += dv, gg += dv, bb += dv;
  }
  rr = Clamp(rr, 0, 255) >> 3, gg = Clamp(gg, 0, 255) >> 3,
  bb = Clamp(bb, 0, 255) >> 3;
  if (!blend && !m_maskCheck && alpha == 255) {
    // Opaque pixels have one result regardless of their destination. In
    // particular, replicating a HUD pixel does not need scale^2 blend calls.
    const auto color = static_cast<u16>(rr | (gg << 5) | (bb << 10) | top |
                                        (m_maskSet ? 0x8000 : 0));
    if (m_nativeDraw) {
      surface->pixels[static_cast<usize>(y) * surface->width + x] = color;
    } else {
      m_px[(y & (Height - 1)) * Width + (x & (Width - 1))] = color;
      if (surface && m_mirrorUi && x >= surface->area.x &&
          x < surface->area.x + surface->area.w && y >= surface->area.y &&
          y < surface->area.y + surface->area.h)
        MirrorPixel(*surface, x, y, color);
    }
    return;
  }
  const auto paint = [&](u16& d) {
    if (m_maskCheck && (d & 0x8000)) return;
    int red = rr, green = gg, blue = bb;
    if (blend) {
      const i32 dr = d & 31, dg = (d >> 5) & 31, db = (d >> 10) & 31;
      switch (m_semiMode) {
        case 0:
          red = (dr + rr) >> 1, green = (dg + gg) >> 1, blue = (db + bb) >> 1;
          break;
        case 1:
          red = std::min(31, dr + rr), green = std::min(31, dg + gg),
          blue = std::min(31, db + bb);
          break;
        case 2:
          red = std::max(0, dr - rr), green = std::max(0, dg - gg),
          blue = std::max(0, db - bb);
          break;
        default:
          red = std::min(31, dr + rr / 4), green = std::min(31, dg + gg / 4),
          blue = std::min(31, db + bb / 4);
          break;
      }
    }
#ifdef ROOD_ANDROID
    if (alpha != 255) {
      red = (red * alpha + (d & 31) * (255 - alpha) + 127) / 255;
      green = (green * alpha + ((d >> 5) & 31) * (255 - alpha) + 127) / 255;
      blue = (blue * alpha + ((d >> 10) & 31) * (255 - alpha) + 127) / 255;
    }
#endif
    d = static_cast<u16>(red | (green << 5) | (blue << 10) | top |
                         (m_maskSet ? 0x8000 : 0));
  };
  if (m_nativeDraw) {
    paint(surface->pixels[static_cast<usize>(y) * surface->width + x]);
  } else {
    paint(m_px[(y & (Height - 1)) * Width + (x & (Width - 1))]);
    if (surface && m_mirrorUi && x >= surface->area.x &&
        x < surface->area.x + surface->area.w && y >= surface->area.y &&
        y < surface->area.y + surface->area.h) {
      if (GpuRaster()) {
        RecordPaint(*surface, x, y,
                    static_cast<u16>(rr | (gg << 5) | (bb << 10) | top), blend);
        return;
      }
      const int local_x = x - surface->area.x, local_y = y - surface->area.y;
      const int dx = surface->scaleX.Map(local_x) + surface->margin;
      const int dy = surface->scaleY.Map(local_y);
      const int w = surface->scaleX.Map(local_x + 1) + surface->margin - dx;
      const int h = surface->scaleY.Map(local_y + 1) - dy;
      for (int row = 0; row < h; ++row)
        for (int col = 0; col < w; ++col)
          paint(surface->pixels[static_cast<usize>(dy + row) * surface->width +
                                dx + col]);
      if (!surface->world_mask.empty()) {
        for (int row = 0; row < h; ++row)
          std::fill_n(surface->world_mask.begin() +
                          static_cast<usize>(dy + row) * surface->width + dx,
                      w, 0);
      }
    }
  }
}

void PageSpace::Triangle(const Vertex& a, const Vertex& b, const Vertex& c,
                         const Prim& p) {
  // the GPU rejects polygons wider than 1023 or taller than 511
  const i32 minX = std::min({a.x, b.x, c.x}), maxX = std::max({a.x, b.x, c.x});
  const i32 minY = std::min({a.y, b.y, c.y}), maxY = std::max({a.y, b.y, c.y});
  const auto* active = m_nativeDraw ? ActiveSurface() : nullptr;
  const int raster_scale = active ? std::max(active->scaleX.Ceil(), active->scaleY.Ceil()) : 1;
  if (maxX - minX >= 1024 * raster_scale || maxY - minY >= 512 * raster_scale) {
    return;
  }
  const i64 area = static_cast<i64>(b.x - a.x) * (c.y - a.y) -
                   static_cast<i64>(b.y - a.y) * (c.x - a.x);
  if (area == 0 &&
      !(m_nativeDraw && GpuRaster() && a.precise && b.precise && c.precise)) {
    return;
  }
  if (m_nativeDraw && GpuRaster()) {
    RecordTriangle(a, b, c, p);
    return;
  }
  if (!m_nativeDraw)
    InvalidateRasterTextures({minX, minY, maxX - minX + 1, maxY - minY + 1});
  const Vertex* v0 = &a;
  const Vertex* v1 = &b;
  const Vertex* v2 = &c;
  i64 sarea = area;
  if (area < 0) {
    std::swap(v1, v2);
    sarea = -area;
  }
  auto edge = [](const Vertex* p0, const Vertex* p1, i32 x, i32 y) {
    return static_cast<i64>(p1->x - p0->x) * (y - p0->y) -
           static_cast<i64>(p1->y - p0->y) * (x - p0->x);
  };
  // top-left rule: pixels on a right or bottom edge are not drawn
  auto bias = [](const Vertex* p0, const Vertex* p1) {
    const bool topLeft = (p0->y == p1->y && p1->x > p0->x) || (p1->y < p0->y);
    return topLeft ? 0 : -1;
  };
  const i64 b0 = bias(v1, v2), b1 = bias(v2, v0), b2 = bias(v0, v1);
  const bool shade = p.gouraud;
  const bool dither = m_dither && (shade || (p.textured && !p.raw));
  const i32 x0 = std::max(minX, m_areaX1), x1 = std::min(maxX, m_areaX2);
  const i32 y0 = std::max(minY, m_areaY1), y1 = std::min(maxY, m_areaY2);
  if (x0 > x1 || y0 > y1) return;
  const std::array<i64, 3> step_x{v1->y - v2->y, v2->y - v0->y, v0->y - v1->y};
  const std::array<i64, 3> step_y{v2->x - v1->x, v0->x - v2->x, v1->x - v0->x};
  const std::array<i64, 3> biases{b0, b1, b2};
  std::array<i64, 3> weights{edge(v1, v2, x0, y0), edge(v2, v0, x0, y0),
                             edge(v0, v1, x0, y0)};
  // Exact quotient/remainder stepping preserves the original rounded integer
  // interpolation. Divisions happen once per span, instead of five times for
  // every shaded/textured pixel. Negative gradients use a floor quotient so
  // the remainder always advances forward and needs at most one carry.
  struct Plane {
    i64 origin = 0, dx = 0, dy = 0, whole = 0, fraction = 0;
    i64 value = 0, remainder = 0;
    void Begin(i64 offset, i64 area) {
      const i64 numerator = origin + offset * dx;
      value = numerator / area;
      remainder = numerator % area;
      if (remainder < 0) {
        --value;
        remainder += area;
      }
    }
    void Step(i64 area) {
      remainder += fraction;
      const i64 carry = remainder >= area;
      value += whole + carry;
      remainder -= carry * area;
    }
  };
  const auto plane = [&](i32 a0, i32 a1, i32 a2) {
    Plane result;
    result.origin =
        a0 * weights[0] + a1 * weights[1] + a2 * weights[2] + sarea / 2;
    result.dx = a0 * step_x[0] + a1 * step_x[1] + a2 * step_x[2];
    result.dy = a0 * step_y[0] + a1 * step_y[1] + a2 * step_y[2];
    result.whole = result.dx / sarea;
    result.fraction = result.dx % sarea;
    if (result.fraction < 0) {
      --result.whole;
      result.fraction += sarea;
    }
    return result;
  };
  Plane red, green, blue, texture_u, texture_v;
  if (shade) {
    red = plane(v0->r, v1->r, v2->r);
    green = plane(v0->g, v1->g, v2->g);
    blue = plane(v0->b, v1->b, v2->b);
  }
  if (p.textured) {
    int samples = 1, center = 0;
#ifdef ROOD_ANDROID
    if (p.replacement) {
      samples = Android::HdUi::Scale;
      center = samples / 2;
    }
#endif
    texture_u = plane(v0->u * samples + center, v1->u * samples + center, v2->u * samples + center);
    texture_v = plane(v0->v * samples + center, v1->v * samples + center, v2->v * samples + center);
  }
  auto* surface = ActiveSurface();
  // Native page writes stay sequential: a texture can read earlier pixels of
  // the same page. Presentation targets never alias that texture storage.
  const bool vector_opaque = m_nativeDraw && !p.semi && !m_maskCheck
#ifdef ROOD_ANDROID
                             && !p.replacement
#endif
      ;
  // SSE2 is part of the x64 baseline. Work on four adjacent pixels together;
  // texture/CLUT reads still use the original page and point sampling.
  const auto opaque_span = [&]<bool textured, bool smooth>(int first, int last,
                                                           int y) {
    struct VectorPlane {
      __m128d low, high, step;
      VectorPlane(const Plane& p, i64 offset) {
        const double n = static_cast<double>(p.origin + offset * p.dx);
        const double dx = static_cast<double>(p.dx);
        low = _mm_set_pd(n + dx, n);
        high = _mm_add_pd(low, _mm_set1_pd(dx * 2));
        step = _mm_set1_pd(dx * 4);
      }
      __m128i Next(__m128d inverse) {
        // Numerators are exact integers in doubles. Accepted triangle areas
        // are below 2^23; a noninteger quotient is at least 2^-23 from an
        // integer. This bias only corrects double reciprocal roundoff at an
        // exact integer, preserving the scalar integer quotient.
        const auto bias = _mm_set1_pd(1e-10);
        const auto a =
            _mm_cvttpd_epi32(_mm_add_pd(_mm_mul_pd(low, inverse), bias));
        const auto b =
            _mm_cvttpd_epi32(_mm_add_pd(_mm_mul_pd(high, inverse), bias));
        low = _mm_add_pd(low, step);
        high = _mm_add_pd(high, step);
        return _mm_unpacklo_epi64(a, b);
      }
    };
    const i64 offset = first - x0;
    VectorPlane vr(red, offset), vg(green, offset), vb(blue, offset),
        vu(texture_u, offset), vv(texture_v, offset);
    const auto inverse = _mm_set1_pd(1.0 / static_cast<double>(sarea));
    const auto zero = _mm_setzero_si128();
    const auto mask31 = _mm_set1_epi32(31), mask255 = _mm_set1_epi32(255);
    const int scale = m_presentation.resolution_scale;
    const int dither_y = surface->ditherY.empty() ?
        (surface->area.y + Unscale(y, scale)) & 3 : surface->ditherY[y];
    auto* destination =
        surface->pixels.data() + static_cast<usize>(y) * surface->width;
    int x = first;
    for (; x + 3 <= last; x += 4) {
      auto r = smooth ? vr.Next(inverse) : _mm_set1_epi32(v0->r);
      auto g = smooth ? vg.Next(inverse) : _mm_set1_epi32(v0->g);
      auto b = smooth ? vb.Next(inverse) : _mm_set1_epi32(v0->b);
      __m128i texels = zero, transparent = zero, top = zero;
      if constexpr (textured) {
        const auto u = vu.Next(inverse), v = vv.Next(inverse);
        alignas(16) i32 us[4], vs[4];
        _mm_store_si128(reinterpret_cast<__m128i*>(us), u);
        _mm_store_si128(reinterpret_cast<__m128i*>(vs), v);
        texels = _mm_set_epi32(Texel(us[3], vs[3], p.clut), Texel(us[2], vs[2], p.clut),
                              Texel(us[1], vs[1], p.clut), Texel(us[0], vs[0], p.clut));
        transparent = _mm_cmpeq_epi32(texels, zero);
        top = _mm_and_si128(texels, _mm_set1_epi32(0x8000));
        const auto tr = _mm_and_si128(texels, mask31);
        const auto tg = _mm_and_si128(_mm_srli_epi32(texels, 5), mask31);
        const auto tb = _mm_and_si128(_mm_srli_epi32(texels, 10), mask31);
        if (p.raw) {
          r = _mm_slli_epi32(tr, 3);
          g = _mm_slli_epi32(tg, 3);
          b = _mm_slli_epi32(tb, 3);
        } else {
          r = _mm_srli_epi32(_mm_mullo_epi16(tr, r), 4);
          g = _mm_srli_epi32(_mm_mullo_epi16(tg, g), 4);
          b = _mm_srli_epi32(_mm_mullo_epi16(tb, b), 4);
        }
      }
      if (dither) {
        const auto dv = [&](int px) {
          const int dither_x = surface->ditherX.empty() ?
              (surface->area.x + Unscale(px - surface->margin, scale)) & 3 : surface->ditherX[px];
          return kDither[dither_y][dither_x];
        };
        const auto values =
            _mm_set_epi32(dv(x + 3), dv(x + 2), dv(x + 1), dv(x));
        r = _mm_add_epi32(r, values);
        g = _mm_add_epi32(g, values);
        b = _mm_add_epi32(b, values);
      }
      // Channel intermediates fit signed 16 bits, allowing SSE2 clamping.
      const auto channel = [&](const __m128i c) {
        return _mm_srli_epi32(_mm_min_epi16(mask255, _mm_max_epi16(zero, c)),
                              3);
      };
      auto color = _mm_or_si128(channel(r),
                                _mm_or_si128(_mm_slli_epi32(channel(g), 5),
                                             _mm_slli_epi32(channel(b), 10)));
      color = _mm_or_si128(
          color, _mm_or_si128(top, _mm_set1_epi32(m_maskSet ? 0x8000 : 0)));
      auto packed = _mm_xor_si128(
          _mm_packs_epi32(_mm_sub_epi32(color, _mm_set1_epi32(0x8000)), zero),
          _mm_set1_epi16(static_cast<i16>(0x8000)));
      if constexpr (textured) {
        const auto keep = _mm_packs_epi32(transparent, zero);
        const auto old =
            _mm_loadl_epi64(reinterpret_cast<const __m128i*>(destination + x));
        packed = _mm_or_si128(_mm_and_si128(keep, old),
                              _mm_andnot_si128(keep, packed));
      }
      _mm_storel_epi64(reinterpret_cast<__m128i*>(destination + x), packed);
      if (!surface->world_mask.empty()) {
        auto* mask = surface->world_mask.data() +
                     static_cast<usize>(y) * surface->width + x;
        const int holes = _mm_movemask_ps(_mm_castsi128_ps(transparent));
        for (int lane = 0; lane < 4; ++lane)
          if ((holes & (1 << lane)) == 0) mask[lane] = m_litPrimitive ? 1 : 0;
      }
    }
    return x;
  };  // NOLINT(readability/braces): generic raster-span lambda
  for (i32 y = y0; y <= y1; ++y) {
    i64 first = x0, last = x1;
    for (usize side = 0; side < 3; ++side) {
      const i64 at_left = weights[side] + biases[side];
      if (step_x[side] > 0) {
        if (at_left < 0)
          first = std::max(first,
                           x0 + (-at_left + step_x[side] - 1) / step_x[side]);
      } else if (at_left < 0) {
        last = x0 - 1;
      } else if (step_x[side] < 0) {
        last = std::min(last, x0 + at_left / -step_x[side]);
      }
      weights[side] += step_y[side];
    }
    if (first <= last) {
      if (vector_opaque && first + 3 <= last) {
        if (p.textured)
          first = shade
                      ? opaque_span.template operator()<true, true>(
                            static_cast<int>(first), static_cast<int>(last), y)
                      : opaque_span.template operator()<true, false>(
                            static_cast<int>(first), static_cast<int>(last), y);
        else
          first = shade
                      ? opaque_span.template operator()<false, true>(
                            static_cast<int>(first), static_cast<int>(last), y)
                      : opaque_span.template operator()<false, false>(
                            static_cast<int>(first), static_cast<int>(last), y);
      }
      if (shade) {
        red.Begin(first - x0, sarea);
        green.Begin(first - x0, sarea);
        blue.Begin(first - x0, sarea);
      }
      if (p.textured) {
        texture_u.Begin(first - x0, sarea);
        texture_v.Begin(first - x0, sarea);
      }
      for (i32 x = static_cast<i32>(first); x <= last; ++x) {
        Plot(x, y, shade ? static_cast<i32>(red.value) : v0->r,
             shade ? static_cast<i32>(green.value) : v0->g,
             shade ? static_cast<i32>(blue.value) : v0->b,
             p.textured ? static_cast<i32>(texture_u.value) : 0,
             p.textured ? static_cast<i32>(texture_v.value) : 0, p, dither);
        if (shade) {
          red.Step(sarea);
          green.Step(sarea);
          blue.Step(sarea);
        }
        if (p.textured) {
          texture_u.Step(sarea);
          texture_v.Step(sarea);
        }
      }
    }
    if (shade) {
      red.origin += red.dy;
      green.origin += green.dy;
      blue.origin += blue.dy;
    }
    if (p.textured) {
      texture_u.origin += texture_u.dy;
      texture_v.origin += texture_v.dy;
    }
  }
}

void PageSpace::Rectangle(i32 x, i32 y, i32 w, i32 h, i32 u, i32 v, u32 color,
                          const Prim& p) {
  if (!m_nativeDraw) InvalidateRasterTextures({x, y, w, h});
  const i32 r = static_cast<i32>(color & 0xFF);
  const i32 g = static_cast<i32>((color >> 8) & 0xFF);
  const i32 b = static_cast<i32>((color >> 16) & 0xFF);
  const i32 xs = std::max(x, m_areaX1), xe = std::min(x + w - 1, m_areaX2);
  const i32 ys = std::max(y, m_areaY1), ye = std::min(y + h - 1, m_areaY2);
  if (!p.textured && (!ActiveSurface() || !m_mirrorUi)) {
    if (xs > xe) return;
    const auto color15 =
        static_cast<u16>((r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10));
    for (i32 py = ys; py <= ye; ++py)
      PaintSolidSpan(m_px.data() + py * Width + xs,
                     static_cast<usize>(xe - xs + 1), color15, p.semi,
                     m_semiMode, m_maskSet, m_maskCheck);
    return;
  }
  for (i32 py = ys; py <= ye; ++py) {
    for (i32 px = xs; px <= xe; ++px) {
      Plot(px, py, r, g, b, u + (px - x), v + (py - y), p, false);
    }
  }
}

void PageSpace::Line(Vertex a, Vertex b, const Prim& p) {
  const i32 dx = b.x - a.x, dy = b.y - a.y;
  const auto* active = m_nativeDraw ? ActiveSurface() : nullptr;
  const int raster_scale = active ? std::max(active->scaleX.Ceil(), active->scaleY.Ceil()) : 1;
  if (std::abs(dx) >= 1024 * raster_scale ||
      std::abs(dy) >= 512 * raster_scale) {
    return;
  }
  if (m_nativeDraw && GpuRaster()) {
    auto& surface = *ActiveSurface();
    if (surface.dirty) return;
    auto command = RasterState(p, kRasterLine);
    command.state[0] &= ~kRasterTextured;
    command.vertices[0] = {a.x, a.y, a.r | (a.g << 8) | (a.b << 16), 0};
    command.vertices[1] = {b.x, b.y, b.r | (b.g << 8) | (b.b << 16), 0};
    AppendRasterCommand(surface, command);
    return;
  }
  if (!m_nativeDraw)
    InvalidateRasterTextures({std::min(a.x, b.x), std::min(a.y, b.y),
                              std::abs(dx) + 1, std::abs(dy) + 1});
  const i32 steps = std::max(std::abs(dx), std::abs(dy));
  const bool dither = m_dither && p.gouraud;
  for (i32 s = 0; s <= steps; ++s) {
    const i32 x =
        steps ? a.x + (dx * s + (dx >= 0 ? steps / 2 : -steps / 2)) / steps
              : a.x;
    const i32 y =
        steps ? a.y + (dy * s + (dy >= 0 ? steps / 2 : -steps / 2)) / steps
              : a.y;
    auto mix = [&](i32 c0, i32 c1) {
      return steps ? c0 + (c1 - c0) * s / steps : c0;
    };
    if (p.gouraud) {
      Plot(x, y, mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b), 0, 0, p, dither);
    } else {
      Plot(x, y, a.r, a.g, a.b, 0, 0, p, false);
    }
  }
}

// ------------------------------------------------------------------------------------------------
// display

bool PageSpace::Present(std::vector<u32>& rgba, i32& width, i32& height) const {
  const Display& d = m_display;
  width = std::max(1, d.area.w);
  height = d.interlaced ? 480 : 240;
  if (!d.enabled) {
    rgba.assign(static_cast<usize>(width) * height, 0xFF000000u);
    return false;
  }
  if (GpuRaster()) return PresentGpu(&rgba, width, height);
  if (Enhanced()) {
    ScalePresentation(rgba, width, height);
    return true;
  }
  rgba.assign(static_cast<usize>(width) * height, 0xFF000000u);
  const i32 scale = d.interlaced ? 2 : 1;
  const i32 lines = std::min(d.screenH * scale, std::max(0, d.area.h));
  for (i32 row = 0; row < lines; ++row) {
    const i32 outY = d.screenY * scale + row;
    if (outY < 0 || outY >= height) {
      continue;
    }
    const i32 srcY = d.area.y + row;
    u32* out = &rgba[static_cast<usize>(outY) * width];
    if (d.rgb24) {
      for (i32 x = 0; x < width; ++x) {
        const i32 byte = x * 3;
        auto byteAt = [&](i32 k) {
          const u16 word = At(d.area.x + k / 2, srcY);
          return static_cast<u32>((k & 1) ? word >> 8 : word & 0xFF);
        };
        out[x] = 0xFF000000u | (byteAt(byte + 2) << 16) |
                 (byteAt(byte + 1) << 8) | byteAt(byte);
      }
    } else {
      for (i32 x = 0; x < width; ++x) {
        out[x] = Expand(At(d.area.x + x, srcY));
      }
    }
  }
  return true;
}

}  // namespace VS::Render
