#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>
#include <vector>

#include "PixelSpan.hpp"  // NOLINT(build/include_subdir): local renderer helper
#include "Render/PageSpace.hpp"
#include "Render/VulkanRenderer.hpp"
#ifdef ROOD_ANDROID
#include "HdUi.hpp"
#endif
extern "C" void Render_GetLightingRoom(int* zone, int* room);

namespace VS::Render {
namespace {
bool Same(PageSpace::Rect a, PageSpace::Rect b) {
  return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}
bool Overlaps(PageSpace::Rect a, PageSpace::Rect b) {
  return a.w > 0 && a.h > 0 && b.w > 0 && b.h > 0 &&
         a.x < b.x + b.w && b.x < a.x + a.w &&
         a.y < b.y + b.h && b.y < a.y + a.h;
}
#ifdef ROOD_ANDROID
bool OverlapsVram(PageSpace::Rect region, PageSpace::Rect target) {
  const auto axis = [](int start, int size, int first, int count, int period) {
    if (size <= 0 || count <= 0) return false;
    if (size >= period) return true;
    start &= period - 1;
    const int end = start + size;
    return (start < first + count && first < end) || first < end - period;
  };
  return axis(region.x, region.w, target.x, target.w, PageSpace::Width) &&
         axis(region.y, region.h, target.y, target.h, PageSpace::Height);
}
#endif
u32 ExpandNative(u16 c) {
  const u32 r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
  return 0xFF000000u | ((b << 3 | b >> 2) << 16) | ((g << 3 | g >> 2) << 8) |
         (r << 3 | r >> 2);
}
}  // namespace

void PageSpace::ConfigurePresentation(PresentationSettings settings) {
  ++m_revision;
  if (std::ranges::find(kResolutionScales, settings.resolution_scale) ==
      kResolutionScales.end())
    throw std::invalid_argument("Render resolution scale must be 1, 2, 3 or 4");
#ifdef ROOD_ANDROID
  if (GpuRaster()) FlushGpuSurfaces({0, 0, Width, Height});
#endif
  m_presentation = settings;
  m_surfaces.clear();
  m_rasterTextures.clear();
#ifdef ROOD_ANDROID
  m_rasterHdTextures.clear();
#endif
  m_surface = -1;
  m_nativeDraw = false;
  m_mirrorUi = true;
}

void PageSpace::ConfigureGraphics(GraphicsSettings settings) {
  ++m_revision;
  m_graphics = settings;
#ifdef ROOD_ANDROID
  Render_EnableGeometry(0);
  m_rasterHdTextures.clear();
#else
  Render_EnableGeometry(settings.vulkan);
#endif
  m_surfaces.clear();
  m_rasterTextures.clear();
  m_surface = -1;
}

std::array<int, 2> PageSpace::OutputExtent() const {
  const int aspect_width = m_presentation.widescreen_3d ? 16 : 4;
  const int aspect_height = m_presentation.widescreen_3d ? 9 : 3;
  const int width = m_presentation.output_width;
  const int height = m_presentation.output_height;
  return {std::max(1, std::min(width, height * aspect_width / aspect_height)),
          std::max(1, std::min(height, width * aspect_height / aspect_width))};
}

void PageSpace::SetFrameArea(Rect area) {
  ++m_revision;
  m_surface = -1;
  if (Enhanced()) {
    for (auto& surface : m_surfaces) {
      const auto frame = surface.area;
      if (!Same(frame, area) && Overlaps(frame, area)) {
#ifdef ROOD_ANDROID
        if (GpuRaster() && !FlushGpuSurface(surface, false))
          throw std::runtime_error("Vulkan could not resolve an overlapping draw target");
#endif
        surface.dirty = true;
        if (GpuRaster()) ClearRasterCommands(surface);
      }
    }
  }
  bool allow_scratch = false;
#ifdef ROOD_ANDROID
  allow_scratch = GpuRaster();
#endif
  if (!Enhanced() || area.x < 0 || area.y < 0 || area.w <= 0 || area.h <= 0 ||
      (!allow_scratch && (area.w < 64 || area.h < 64 || area.w > 640 || area.h > 480)) ||
      area.x + area.w > Width ||
      area.y + area.h > Height)
    return;
  for (usize i = 0; i < m_surfaces.size(); ++i) {
    if (Same(m_surfaces[i].area, area)) {
      m_surface = static_cast<int>(i);
      break;
    }
  }
  if (m_surface < 0) {
    // Bounded cache for double buffering, menu snapshots and temporary targets.
    if (m_surfaces.size() == 8) {
#ifdef ROOD_ANDROID
      const auto& oldest = m_surfaces.front();
      if (GpuRaster() && !FlushGpuSurface(oldest, false))
        throw std::runtime_error("Vulkan could not resolve a temporary draw target");
#endif
      m_surfaces.erase(m_surfaces.begin());
    }
    Surface surface;
    surface.area = area;
    const int scale = m_presentation.resolution_scale;
    surface.scaleX = surface.scaleY = {scale, 1};
    surface.width = PresentationWidth(area.w, area.h, m_presentation);
    const bool full_frame = area.w >= 256 && area.w <= 640 &&
                            area.h >= 200 && area.h <= 480;
    const bool scratch = allow_scratch && (!full_frame ||
        !((area.x == 0 || area.x == area.w || area.y != 0) && area.w <= 384));
    if (scratch) {
      surface.scaleX = surface.scaleY = {1, 1};
      surface.width = area.w;
    } else if (m_presentation.NativeOutput()) {
      const auto [width, height] = OutputExtent();
      const int tv_height = area.h > 240 ? 480 : 240;
      const int active_height =
          full_frame && m_presentation.widescreen_3d ? area.h : tv_height;
      const int wide_width = PresentationWidth(area.w, area.h,
                                                {1, m_presentation.widescreen_3d});
      surface.scaleY = {height, active_height};
      if (full_frame) {
        surface.width = width;
        surface.scaleX = {std::max(1, width * area.w / wide_width), area.w};
      } else {
        surface.scaleX = surface.scaleY;
        surface.width = std::max(1, surface.scaleX.Map(wide_width));
      }
    }
    surface.height = surface.scaleY.Map(area.h);
    surface.margin = (surface.width - surface.scaleX.Map(area.w)) / 2;
    if (m_presentation.NativeOutput() && !scratch) {
      surface.ditherX.resize(surface.width);
      surface.ditherY.resize(surface.height);
      for (int x = 0; x < surface.width; ++x)
        surface.ditherX[x] = (area.x + surface.scaleX.Unmap(x - surface.margin)) & 3;
      for (int y = 0; y < surface.height; ++y)
        surface.ditherY[y] = (area.y + surface.scaleY.Unmap(y)) & 3;
    }
    if (!GpuRaster()) {
      surface.pixels.assign(static_cast<usize>(surface.width) * surface.height,
                            0);
      if (m_graphics.vulkan) surface.world_mask.resize(surface.pixels.size());
    }
    m_surfaces.push_back(std::move(surface));
    m_surface = static_cast<int>(m_surfaces.size() - 1);
    auto& added = m_surfaces.back();
    if (!GpuRaster()) {
      for (i32 y = area.y; y < area.y + area.h; ++y)
        for (i32 x = area.x; x < area.x + area.w; ++x)
          MirrorPixel(added, x, y, At(x, y));
    }
  }
  auto& active = *ActiveSurface();
  if (GpuRaster()) {
    if (active.dirty || active.commands.empty()) {
      ClearRasterCommands(active);
      active.dirty = false;
      active.world = false;
      RecordUpload(active, area);
    } else {
#ifdef ROOD_ANDROID
      ReserveGpuRaster(active, 0);
#endif
      RasterCommand reset{};
      reset.state[0] = kRasterClearMask;
      reset.clip = {0, 0, active.width - 1, active.height - 1};
      reset.vertices[1] = {active.width, active.height, 0, 0};
      AppendRasterCommand(active, reset);
    }
  } else if (active.dirty) {
    std::fill(active.pixels.begin(), active.pixels.end(), 0);
    for (int y = area.y; y < area.y + area.h; ++y)
      for (int x = area.x; x < area.x + area.w; ++x)
        MirrorPixel(active, x, y, At(x, y));
    active.dirty = false;
  }
#ifdef ROOD_ANDROID
  if (!GpuRaster())
#endif
    active.world = false;
  active.triangles.clear();
  std::fill(active.world_mask.begin(), active.world_mask.end(), 0);
}

void PageSpace::MirrorPixel(Surface& surface, i32 x, i32 y, u16 color) {
  if (GpuRaster()) {
    RecordPaint(surface, x, y, color, false);
    return;
  }
  const int local_x = x - surface.area.x, local_y = y - surface.area.y;
  if (local_x < 0 || local_y < 0 || local_x >= surface.area.w || local_y >= surface.area.h)
    return;
  const int dx = surface.scaleX.Map(local_x) + surface.margin;
  const int dy = surface.scaleY.Map(local_y);
  const int w = surface.scaleX.Map(local_x + 1) + surface.margin - dx;
  const int h = surface.scaleY.Map(local_y + 1) - dy;
  for (int row = 0; row < h; ++row)
    std::fill_n(surface.pixels.begin() +
                    static_cast<usize>(dy + row) * surface.width + dx,
                w, color);
  if (!surface.world_mask.empty()) {
    for (int row = 0; row < h; ++row)
      std::fill_n(surface.world_mask.begin() +
                      static_cast<usize>(dy + row) * surface.width + dx,
                  w, 0);
  }
}

void PageSpace::SyncSurfaces(Rect area, bool fill_sides,
                             std::optional<u16> uniform) {
  if (area.x < 0 || area.y < 0 || area.x + area.w > Width ||
      area.y + area.h > Height) {
    area = {0, 0, Width, Height};
    uniform.reset();
  }
  for (auto& surface : m_surfaces) {
    const auto frame = surface.area;
    const int x0 = std::max(frame.x, area.x),
              x1 = std::min(frame.x + frame.w, area.x + area.w);
    const int y0 = std::max(frame.y, area.y),
              y1 = std::min(frame.y + frame.h, area.y + area.h);
    if (x0 >= x1 || y0 >= y1) continue;
    if (GpuRaster()) {
      RecordUpload(surface, area, uniform, fill_sides);
      if (area.x <= frame.x && area.y <= frame.y &&
          area.x + area.w >= frame.x + frame.w &&
          area.y + area.h >= frame.y + frame.h) {
        surface.world = false;
        surface.triangles.clear();
      }
      continue;
    }
    const bool sides =
        fill_sides && area.x <= frame.x && area.x + area.w >= frame.x + frame.w;
    const int left = sides ? 0 : surface.scaleX.Map(x0 - frame.x) + surface.margin;
    const int right =
        sides ? surface.width : surface.scaleX.Map(x1 - frame.x) + surface.margin;
    for (int y = y0; y < y1; ++y) {
      const int first_row = surface.scaleY.Map(y - frame.y);
      const int rows = surface.scaleY.Map(y - frame.y + 1) - first_row;
      if (rows == 0) continue;
      auto* row = surface.pixels.data() +
                  static_cast<usize>(first_row) * surface.width;
      if (uniform) {
        std::fill(row + left, row + right, *uniform);
      } else {
        int pixel = surface.scaleX.Map(x0 - frame.x) + surface.margin;
        for (int x = x0; x < x1; ++x) {
          const int next = surface.scaleX.Map(x - frame.x + 1) + surface.margin;
          std::fill(row + pixel, row + next, At(x, y));
          pixel = next;
        }
        if (sides) {
          std::fill_n(row, surface.margin, At(frame.x, y));
          std::fill(row + surface.margin + surface.scaleX.Map(frame.w), row + surface.width,
                    At(frame.x, y));
        }
      }
      for (int repeat = 1; repeat < rows; ++repeat)
        std::copy(row + left, row + right,
                  row + static_cast<usize>(repeat) * surface.width + left);
      if (!surface.world_mask.empty()) {
        for (int repeat = 0; repeat < rows; ++repeat)
          std::fill(surface.world_mask.begin() +
                        static_cast<usize>(first_row + repeat) *
                            surface.width +
                        left,
                    surface.world_mask.begin() +
                        static_cast<usize>(first_row + repeat) *
                            surface.width +
                        right,
                    0);
      }
    }
    if (area.x <= frame.x && area.y <= frame.y &&
        area.x + area.w >= frame.x + frame.w &&
        area.y + area.h >= frame.y + frame.h) {
      surface.dirty = false;
      surface.world = false;
      surface.triangles.clear();
    }
  }
}

void PageSpace::BeginEnhanced(bool world_view, bool full_background) {
  auto& surface = *ActiveSurface();
  const auto frame = surface.area;
  m_savedArea = {m_areaX1, m_areaY1, m_areaX2, m_areaY2};
  // Only the edges of the complete viewport gain overscan. Authored scissors
  // (minimap, clipped UI and menu previews) retain their original boundaries.
  const bool full_width = (world_view || full_background) && !m_previewPrimitive && m_areaX1 == frame.x &&
                          m_areaX2 == frame.x + frame.w - 1;
  m_areaX1 = full_width ? 0 : surface.scaleX.Map(m_areaX1 - frame.x) + surface.margin;
  m_areaX2 = full_width ? surface.width - 1
                        : surface.scaleX.Map(m_areaX2 - frame.x + 1) + surface.margin - 1;
  m_areaY1 = std::max(0, surface.scaleY.Map(m_areaY1 - frame.y));
  m_areaY2 = std::min(surface.height - 1, surface.scaleY.Map(m_areaY2 - frame.y + 1) - 1);
  m_areaX1 = std::max(0, m_areaX1);
  m_areaX2 = std::min(surface.width - 1, m_areaX2);
  m_nativeDraw = true;
  if (world_view && !m_previewPrimitive) surface.world = true;
}

void PageSpace::EndEnhanced() {
  m_nativeDraw = false;
  m_areaX1 = m_savedArea[0];
  m_areaY1 = m_savedArea[1];
  m_areaX2 = m_savedArea[2];
  m_areaY2 = m_savedArea[3];
}

void PageSpace::EnhancedPolygon(std::span<const Vertex> vertices,
                                const Prim& primitive, bool full_background) {
  auto* surface = ActiveSurface();
  if (!surface) return;
  std::array<Vertex, 4> v{};
  for (usize i = 0; i < vertices.size(); ++i) {
    v[i] = vertices[i];
    v[i].x = surface->scaleX.Map(v[i].x - surface->area.x) + surface->margin;
    if (full_background) {
      if (vertices[i].x <= surface->area.x) v[i].x = 0;
      if (vertices[i].x >= surface->area.x + surface->area.w)
        v[i].x = surface->width;
    }
    v[i].y = surface->scaleY.Map(v[i].y - surface->area.y);
    if (v[i].precise) {
      v[i].precise_x =
          surface->scaleX.Map(vertices[i].precise_x - surface->area.x) + surface->margin;
      v[i].precise_y = surface->scaleY.Map(vertices[i].precise_y - surface->area.y);
      v[i].x = static_cast<i32>(std::lround(v[i].precise_x));
      v[i].y = static_cast<i32>(std::lround(v[i].precise_y));
    }
  }
#ifdef ROOD_ANDROID
  BeginEnhanced(primitive.replacement == nullptr && (!GpuRaster() || !m_mirrorUi),
                full_background);
#else
#ifdef ROOD_ANDROID
  BeginEnhanced(!GpuRaster() || !m_mirrorUi);
#else
  BeginEnhanced();
#endif
#endif
  if (GpuRaster() && full_background && vertices.size() == 4 &&
      !primitive.textured && !primitive.semi && !m_maskCheck &&
      v[0].x == v[2].x && v[1].x == v[3].x && v[0].y == v[1].y &&
      v[2].y == v[3].y && m_areaX1 == 0 && m_areaY1 == 0 &&
      m_areaX2 == surface->width - 1 && m_areaY2 == surface->height - 1) {
    ClearRasterCommands(*surface);
    surface->dirty = false;
  }
  Triangle(v[0], v[1], v[2], primitive);
  if (vertices.size() == 4) Triangle(v[1], v[2], v[3], primitive);
  EndEnhanced();
}

void PageSpace::EnhancedLine(Vertex a, Vertex b, const Prim& primitive) {
  const auto* surface = ActiveSurface();
  if (!surface) return;
  a.x = surface->scaleX.Map(a.x - surface->area.x) + surface->margin;
  b.x = surface->scaleX.Map(b.x - surface->area.x) + surface->margin;
  a.y = surface->scaleY.Map(a.y - surface->area.y);
  b.y = surface->scaleY.Map(b.y - surface->area.y);
  BeginEnhanced();
  Line(a, b, primitive);
  EndEnhanced();
}

void PageSpace::EnhancedRectangle(i32 x, i32 y, i32 w, i32 h, i32 u, i32 v,
                                  u32 color, const Prim& primitive) {
  auto* surface = ActiveSurface();
  if (!surface || w <= 0 || h <= 0) return;
  const int x0 = x - surface->area.x, y0 = y - surface->area.y;
  const int left = surface->scaleX.Map(x0) + surface->margin;
  const int top = surface->scaleY.Map(y0);
  const int bottom = surface->scaleY.Map(y0 + h);
  int right = surface->scaleX.Map(x0 + w) + surface->margin, start = left;
  if (!primitive.textured && x <= surface->area.x &&
      x + w >= surface->area.x + surface->area.w) {
    start = 0;
    right = surface->width;
  }
#ifdef ROOD_ANDROID
  const bool hd = primitive.replacement != nullptr;
  BeginEnhanced(!hd && (!GpuRaster() || !m_mirrorUi), !primitive.textured &&
                start == 0 && right == surface->width);
#else
  BeginEnhanced();
#endif
  if (GpuRaster()) {
    if (!primitive.textured && !primitive.semi && !m_maskCheck && start <= 0 &&
        top <= 0 && right >= surface->width &&
        bottom >= surface->height && m_areaX1 <= 0 && m_areaY1 <= 0 &&
        m_areaX2 >= surface->width - 1 && m_areaY2 >= surface->height - 1) {
      ClearRasterCommands(*surface);
      surface->dirty = false;
    }
    if (surface->dirty) {
      EndEnhanced();
      return;
    }
    auto command = RasterState(primitive, kRasterRectangle, {u, v, w, h});
    command.state[0] &= ~kRasterDither;
    command.vertices[0] = {start, top, static_cast<i32>(color),
                           (u & 65535) | (v << 16)};
    command.vertices[1] = {right, bottom, 0, 0};
    command.vertices[2] = {w, h, 0, 0};
    AppendRasterCommand(*surface, command);
    EndEnhanced();
    return;
  }
  if (!primitive.textured) {
    const u16 color15 = static_cast<u16>(((color & 255) >> 3) |
                                         ((((color >> 8) & 255) >> 3) << 5) |
                                         ((((color >> 16) & 255) >> 3) << 10));
    const int x0 = std::max(start, m_areaX1),
              x1 = std::min(right, m_areaX2 + 1);
    if (x0 < x1) {
      for (int py = std::max(top, m_areaY1);
           py < std::min(bottom, m_areaY2 + 1); ++py) {
        PaintSolidSpan(surface->pixels.data() +
                           static_cast<usize>(py) * surface->width + x0,
                       static_cast<usize>(x1 - x0), color15, primitive.semi,
                       m_semiMode, m_maskSet, m_maskCheck);
        if (!surface->world_mask.empty())
          std::fill_n(surface->world_mask.begin() +
                          static_cast<usize>(py) * surface->width + x0,
                      x1 - x0, 0);
      }
    }
    EndEnhanced();
    return;
  }
  for (int py = std::max(top, m_areaY1);
       py < std::min(bottom, m_areaY2 + 1); ++py) {
    for (int px = std::max(start, m_areaX1); px < std::min(right, m_areaX2 + 1);
         ++px) {
#ifdef ROOD_ANDROID
      if (hd) {
        constexpr int samples = Android::HdUi::Scale;
        const int su = u * samples + (2 * (px - left) + 1) * w * samples / (2 * (right - left));
        const int sv = v * samples + (2 * (py - top) + 1) * h * samples / (2 * (bottom - top));
        Plot(px, py, color & 255, (color >> 8) & 255, (color >> 16) & 255,
             su, sv, primitive, false);
        continue;
      }
#endif
      Plot(px, py, color & 255, (color >> 8) & 255, (color >> 16) & 255,
           u + surface->scaleX.Unmap(px - left), v + surface->scaleY.Unmap(py - top),
           primitive, false);
    }
  }
  EndEnhanced();
}

void PageSpace::ScalePresentation(std::vector<u32>& rgba, i32& width,
                                  i32& height) const {
  if (GpuRaster()) {
    PresentGpu(&rgba, width, height);
    return;
  }
  if (!Enhanced()) return;
  const int scale = m_presentation.resolution_scale;
  // Field display modes contain 224 active lines in a 240-line TV frame.
  // Widen the active scene to 16:9, excluding the original TV borders.
  const bool crop_borders = m_presentation.widescreen_3d && !m_display.rgb24;
  const int active_height =
      crop_borders
          ? std::min(m_display.screenH * (m_display.interlaced ? 2 : 1),
                     m_display.area.h)
          : height;
  if (m_presentation.NativeOutput() && !m_display.rgb24) {
    const auto [out_width, out_height] = OutputExtent();
    const auto found = std::ranges::find_if(m_surfaces, [&](const auto& surface) {
      return Same(surface.area, m_display.area);
    });
    const int line_scale = m_display.interlaced ? 2 : 1;
    const int lines = std::min(m_display.screenH * line_scale, m_display.area.h);
    const int top = crop_borders ? 0 : m_display.screenY * line_scale * out_height / height;
    rgba.assign(static_cast<usize>(out_width) * out_height, 0xFF000000u);
    if (found != m_surfaces.end() && !found->dirty) {
      const auto& surface = *found;
      const int x_offset = (out_width - surface.width) / 2;
      const int x0 = std::max(-x_offset, surface.world ? 0 : surface.margin);
      const int x1 = std::min(out_width - x_offset, surface.world ? surface.width :
                                        surface.margin + surface.scaleX.Map(width));
      const int draw_lines = std::min(surface.height, surface.scaleY.Map(lines));
      for (int y = std::max(0, -top); y < std::min(draw_lines, out_height - top); ++y) {
        const auto* row = surface.pixels.data() + static_cast<usize>(y) * surface.width;
        auto* out = rgba.data() + static_cast<usize>(y + top) * out_width;
        if (x1 > x0) std::transform(row + x0, row + x1, out + x0 + x_offset, ExpandNative);
      }
    } else if (lines > 0) {
      // Uploads and display transitions may temporarily lack a draw surface.
      const int content_width = out_width * width /
                                PresentationWidth(width, active_height, {1, crop_borders});
      const int margin = (out_width - content_width) / 2;
      const int draw_lines = lines * out_height / std::max(1, active_height);
      std::vector<int> columns(content_width);
      for (int x = 0; x < content_width; ++x) columns[x] = x * width / content_width;
      for (int y = std::max(0, -top); y < std::min(draw_lines, out_height - top); ++y) {
        auto* out = rgba.data() + static_cast<usize>(y + top) * out_width + margin;
        const int row = m_display.area.y + y * lines / draw_lines;
        for (int x = 0; x < content_width; ++x)
          out[x] = ExpandNative(At(m_display.area.x + columns[x], row));
      }
    }
    width = out_width;
    height = out_height;
    return;
  }
  const int out_width = PresentationWidth(width, active_height, m_presentation),
            out_height = active_height * scale;
  const int screen_y = crop_borders ? 0 : m_display.screenY;
  const int margin = (out_width - width * scale) / 2;
  // Reuse the host's output allocation. The native surface can be converted
  // directly; building a low-resolution RGBA frame first is redundant.
  rgba.resize(static_cast<usize>(out_width) * out_height);
  std::fill(rgba.begin(), rgba.end(), 0xFF000000u);
  const auto found = std::ranges::find_if(m_surfaces, [&](const auto& surface) {
    return Same(surface.area, m_display.area);
  });
  if (!m_display.rgb24 && found != m_surfaces.end() && !found->dirty) {
    const auto& surface = *found;
    std::vector<u32> lit;
    if (m_graphics.vulkan && !surface.triangles.empty()) {
      lit.resize(surface.pixels.size());
      std::transform(surface.pixels.begin(), surface.pixels.end(), lit.begin(),
                     ExpandNative);
      int zone = 0, room = 0;
      Render_GetLightingRoom(&zone, &room);
      const auto lights = RoomFixtureLights(
          zone, room, static_cast<float>(SDL_GetTicks()) / 1000.0f);
      const LightingFrame frame{
          surface.width,
          surface.height,
          scale,
          surface.margin,
          surface.triangles,
          m_px,
          surface.world_mask,
          lights,
          CurrentSceneCamera(surface.area.w, surface.area.h),
          (static_cast<u64>(zone) << 32) | static_cast<u32>(room)};
      if (!LightingRenderer().Render(frame, m_graphics, lit)) lit.clear();
    }
    const int line_scale = m_display.interlaced ? 2 : 1;
    const int lines =
        std::min(m_display.screenH * line_scale, m_display.area.h) * scale;
    for (int row = 0; row < lines; ++row) {
      const int y = screen_y * line_scale * scale + row;
      if (y < 0 || y >= out_height || row >= surface.height) continue;
      // A display transition may expose fewer lines than the draw target.
      // Center and clip its cached image to the new active-width canvas.
      const int offset = margin - surface.margin;
      const int x0 = std::max(surface.world ? 0 : surface.margin, -offset);
      const int x1 = std::min(
          surface.world ? surface.width : surface.margin + width * scale,
          out_width - offset);
      const auto* source =
          surface.pixels.data() + static_cast<usize>(row) * surface.width;
      auto* target = rgba.data() + static_cast<usize>(y) * out_width;
      if (x0 < x1) {
        for (int x = x0; x < x1; ++x)
          target[x + offset] =
              lit.empty() ? ExpandNative(source[x])
                          : lit[static_cast<usize>(row) * surface.width + x];
      }
    }
  } else {
    // FMVs, uploaded artwork and targets that have not been drawn retain the
    // original 4:3 composition inside the wider canvas.
    const int line_scale = m_display.interlaced ? 2 : 1;
    const int lines =
        std::min(m_display.screenH * line_scale, std::max(0, m_display.area.h));
    for (int row = 0; row < lines; ++row) {
      const int y = screen_y * line_scale + row;
      if (y < 0 || y >= height) continue;
      auto* target =
          rgba.data() + static_cast<usize>(y * scale) * out_width + margin;
      for (int x = 0; x < width; ++x) {
        u32 color;
        if (m_display.rgb24) {
          const auto byte_at = [&](int byte) {
            const auto word =
                At(m_display.area.x + byte / 2, m_display.area.y + row);
            return u32((byte & 1) ? word >> 8 : word & 255);
          };
          color = 0xFF000000u | (byte_at(x * 3 + 2) << 16) |
                  (byte_at(x * 3 + 1) << 8) | byte_at(x * 3);
        } else {
          color =
              ExpandNative(At(m_display.area.x + x, m_display.area.y + row));
        }
        std::fill_n(target + x * scale, scale, color);
      }
      for (int repeat = 1; repeat < scale; ++repeat)
        std::copy_n(target, width * scale,
                    target + static_cast<usize>(repeat) * out_width);
    }
  }
  width = out_width;
  height = out_height;
}

#ifdef ROOD_ANDROID
void PageSpace::EnsureGpuDrawSurface() {
  const Rect clip{m_areaX1, m_areaY1, m_areaX2 - m_areaX1 + 1,
                  m_areaY2 - m_areaY1 + 1};
  if (clip.w <= 0 || clip.h <= 0) return;
  if (const auto* surface = ActiveSurface()) {
    const auto area = surface->area;
    if (clip.x >= area.x && clip.y >= area.y && clip.x + clip.w <= area.x + area.w &&
        clip.y + clip.h <= area.y + area.h)
      return;
  }
  SetFrameArea(clip);
}

bool PageSpace::CanReplaceGpuTexture(u16 clut, Rect uv) const {
  if (m_surface < 0) return false;
  const auto& surface = m_surfaces[m_surface];
  if (surface.scaleX.numerator == surface.scaleX.denominator &&
      surface.scaleY.numerator == surface.scaleY.denominator)
    return false;
  if (uv.x < 0 || uv.y < 0 || uv.x + uv.w > 256 || uv.y + uv.h > 256)
    return false;
  const int first = uv.x / 4, last = (uv.x + uv.w - 1) / 4;
  const Rect page{m_pageX + first, m_pageY + uv.y, last - first + 1, uv.h};
  const Rect palette{(clut & 63) * 16, (clut >> 6) & 511, 16, 1};
  return std::ranges::none_of(m_surfaces, [&](const auto& target) {
    const auto writes = target.asset_writes;
    return Overlaps(writes, page) || Overlaps(writes, palette);
  });
}

void PageSpace::FlushGpuSurfaces(Rect area) const {
  for (const auto& surface : m_surfaces) {
    if (OverlapsVram(area, surface.asset_writes) &&
        !FlushGpuSurface(surface, false))
      throw std::runtime_error("Vulkan could not resolve the requested pixel region");
  }
}

void PageSpace::FlushGpuSurfaces(Rect area, bool overwrite) {
  if (overwrite) {
    for (auto& surface : m_surfaces) {
      const auto target = surface.area;
      if (area.x <= target.x && area.y <= target.y &&
          area.x + area.w >= target.x + target.w &&
          area.y + area.h >= target.y + target.h) {
        ClearRasterCommands(surface);
        surface.dirty = true;
      }
    }
  }
  static_cast<const PageSpace&>(*this).FlushGpuSurfaces(area);
}

bool PageSpace::FlushGpuSurface(const Surface& surface, bool present) const {
  auto writes = surface.asset_writes;
  const bool resolve = !present && writes.w > 0 && writes.h > 0;
  if (!resolve && !present) return true;
  auto& renderer = LightingRenderer();
  const bool seeded = !surface.commands.empty() &&
                      surface.commands.front().state[0] == kRasterSnapshot;
  const bool resolve_from_snapshot = resolve && seeded && !surface.raster_changed;
  if (!resolve_from_snapshot) {
    const RasterFrame raster{surface.commands, surface.sources};
    LightingFrame frame{};
    frame.width = surface.width;
    frame.height = surface.height;
    frame.raster = &raster;
    if (!renderer.RenderToTexture(frame, m_graphics)) return false;
  }

  // Derive logical pixels on demand from the finished image.
  if (resolve) {
    const auto area = surface.area;
    renderer.ResolveVram({writes.w, writes.h, writes.x, writes.y}, surface.margin,
                         {surface.scaleX.numerator, surface.scaleX.denominator,
                          surface.scaleY.numerator, surface.scaleY.denominator},
                         {writes.x - area.x, writes.y - area.y},
                         resolve_from_snapshot ? surface.sources.front().get() : nullptr);
    for (int y = writes.y; y < writes.y + writes.h; ++y) {
      const auto first = static_cast<usize>(y) * Width + writes.x;
      std::fill_n(m_uploadKnown.begin() + first, writes.w, 0);
    }
    InvalidateRasterTextures(writes);
    writes = {};
  }
  if (resolve_from_snapshot || (seeded && surface.commands.size() == 1)) {
    surface.asset_writes = writes;
    return true;
  }
  auto snapshot = renderer.SnapshotRaster();
  if (!snapshot) return false;
  RasterCommand seed{};
  seed.state = {kRasterSnapshot, 0, static_cast<u32>(surface.width), 0};
  seed.clip = {0, 0, surface.width - 1, surface.height - 1};
  seed.vertices[1] = {surface.width, surface.height, 0, 0};
  ClearRasterCommands(surface);
  surface.asset_writes = writes;
  surface.raster_source_bytes =
      static_cast<usize>(snapshot->width) * snapshot->height * sizeof(u32);
  surface.commands.push_back(seed);
  surface.sources.push_back(std::move(snapshot));
  return true;
}

bool PageSpace::PresentGpuVram(i32& width, i32& height) const {
  const int native_width = std::max(1, m_display.area.w);
  const int line_scale = m_display.interlaced ? 2 : 1;
  const int native_height = 240 * line_scale;
  const int lines = std::max(0, std::min(m_display.screenH * line_scale,
                                         m_display.area.h));
  const bool crop = m_presentation.widescreen_3d && !m_display.rgb24;
  const int active_height = crop ? std::max(1, lines) : native_height;
  const int wide = PresentationWidth(native_width, active_height, {1, m_presentation.widescreen_3d});
  if (m_presentation.NativeOutput()) {
    const auto extent = OutputExtent();
    width = extent[0];
    height = extent[1];
  } else {
    width = wide * m_presentation.resolution_scale;
    height = active_height * m_presentation.resolution_scale;
  }
  const int content = width * native_width / wide;
  const int top = crop ? 0 : m_display.screenY * line_scale * height / native_height;
  FlushGpuSurfaces(m_display.area);
  return LightingRenderer().PresentVram(
      width, height, {m_display.area.x, m_display.area.y, native_width, lines},
      {(width - content) / 2, top, content, lines * height / active_height},
      m_display.rgb24, m_display.enabled);
}
#endif

bool PageSpace::PresentGpu(std::vector<u32>* capture, i32& width,
                           i32& height) const {
  auto& renderer = LightingRenderer();
  const int scale = m_presentation.resolution_scale;
  const bool crop = m_presentation.widescreen_3d && !m_display.rgb24;
  const int line_scale = m_display.interlaced ? 2 : 1;
  const int native_height = m_display.interlaced ? 480 : 240;
  const int active_height =
      crop ? std::min(m_display.screenH * line_scale, m_display.area.h)
           : native_height;
  width = PresentationWidth(std::max(1, m_display.area.w), active_height,
                            m_presentation);
  height = std::max(1, active_height) * scale;
  const auto found = std::ranges::find_if(m_surfaces, [&](const auto& surface) {
    return Same(surface.area, m_display.area);
  });
  if (m_display.enabled && !m_display.rgb24 && found != m_surfaces.end() &&
      !found->dirty) {
    const auto& surface = *found;
#ifdef ROOD_ANDROID
    if (!FlushGpuSurface(surface, true)) return false;
#else
    const RasterFrame raster{surface.commands, surface.sources};
    int zone = 0, room = 0;
    Render_GetLightingRoom(&zone, &room);
    const auto lights = RoomFixtureLights(
        zone, room, static_cast<float>(SDL_GetTicks()) / 1000.0f);
    const LightingFrame frame{
        surface.width,
        surface.height,
        scale,
        surface.margin,
        surface.triangles,
        m_px,
        {},
        lights,
        CurrentSceneCamera(surface.area.w, surface.area.h),
        (static_cast<u64>(zone) << 32) | static_cast<u32>(room),
        &raster};
    if (!renderer.RenderToTexture(frame, m_graphics)) return false;
    // Retain the integer presentation buffer on the GPU. Future partial draws
    // and framebuffer copies start from this exact image, without accumulating
    // old command streams or reading a high-resolution image back to the CPU.
    if (auto snapshot = renderer.SnapshotRaster()) {
      RasterCommand seed{};
      seed.state = {kRasterSnapshot, 0, static_cast<u32>(surface.width), 0};
      seed.clip = {0, 0, surface.width - 1, surface.height - 1};
      seed.vertices[1] = {surface.width, surface.height, 0, 0};
      ClearRasterCommands(surface);
      surface.commands.push_back(seed);
      surface.raster_source_bytes =
          static_cast<usize>(snapshot->width) * snapshot->height * sizeof(u32);
      surface.sources.push_back(std::move(snapshot));
    } else {
      return false;
    }
#endif
    const int viewport_width = surface.scaleX.Map(m_display.area.w);
    if (m_presentation.NativeOutput()) {
      const auto extent = OutputExtent();
      width = extent[0];
      height = extent[1];
    }
    const int offset = (width - surface.width) / 2;
    const int y = crop ? 0 : m_display.screenY * line_scale * height / native_height;
    const int lines = std::min(surface.height, surface.scaleY.Map(
        std::min(m_display.screenH * line_scale, m_display.area.h)));
    const int x0 = std::max(surface.world ? 0 : surface.margin, -offset);
    const int x1 =
        std::min(surface.world ? surface.width
                               : surface.margin + viewport_width,
                 width - offset);
    if (!renderer.LayoutImage(width, height, offset, y,
                              {x0, 0, std::max(x0, x1), std::max(0, lines)}))
      return false;
  } else {
#ifdef ROOD_ANDROID
    if (!PresentGpuVram(width, height)) return false;
#else
    // Movie uploads and display blanking need no high-resolution CPU raster.
    // Retain the established TV composition for these low-resolution images.
    PageSpace native;
    native.m_px = m_px;
    native.m_display = m_display;
    native.m_presentation = m_presentation;
    native.m_graphics = m_graphics;
    native.m_graphics.gpu_raster = false;
    native.m_graphics.vulkan = false;
    std::vector<u32> image;
    native.Present(image, width, height);
    if (!renderer.UploadImage(image, width, height)) return false;
#endif
  }
  if (capture && !renderer.Readback(*capture)) return false;
  return m_display.enabled;
}
}  // namespace VS::Render
