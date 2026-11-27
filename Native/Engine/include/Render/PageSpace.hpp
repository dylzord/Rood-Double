#pragma once

#include <array>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Core/Types.hpp"
#include "Render/Geometry.h"
#include "Render/Graphics.hpp"
#include "Render/Presentation.hpp"
#include "Render/Raster.hpp"
#include "Render/Scene.hpp"

#ifdef ROOD_ANDROID
namespace VS::Android::HdUi {
struct Image;
}
#endif

namespace VS::Render {

enum class PrimitiveSpace { kUi, kWorld, kPreview };

struct EffectPathTraceRange {
  u64 first;
  u64 last;
  static std::expected<EffectPathTraceRange, std::string> Parse(
      std::string_view text);
};

// The PS1 game addresses every image, palette and frame by coordinates in one
// 1024x512 space of 16-bit pixels. The Android Vulkan renderer translates
// those addresses to its surfaces and texture storage. The software path
// implements the same operations in CPU memory.
class PageSpace {
 public:
  static constexpr i32 Width = 1024;
  static constexpr i32 Height = 512;

  struct Rect {
    i32 x = 0, y = 0, w = 0, h = 0;
  };

  struct Display {
    Rect area{0, 0, 320,
              240};     // source rectangle in the page space (w in pixels)
    i32 screenY = 0;    // first TV line shown
    i32 screenH = 240;  // TV lines shown
    bool rgb24 = false;
    bool interlaced = false;
    bool enabled = false;
  };

  PageSpace();

  void ConfigurePresentation(PresentationSettings settings);
  void ConfigureGraphics(GraphicsSettings settings);
  const GraphicsSettings& Graphics() const { return m_graphics; }
  const PresentationSettings& Presentation() const { return m_presentation; }
  float DisplayAspect() const {
    return m_presentation.widescreen_3d ? 16.0f / 9.0f : 4.0f / 3.0f;
  }
  // A native render target corresponding to a full draw environment. Sub-area
  // commands only change clipping, so minimaps and UI retain their layout.
  void SetFrameArea(Rect area);

  // ---- transfers
  void Fill(Rect r, u8 red, u8 green,
            u8 blue);  // ignores draw area and mask, like the GPU fill command
  void Upload(Rect r, const u16* pixels);
  void Download(Rect r, u16* pixels) const;
  void Copy(Rect src, i32 dstX, i32 dstY);

  // ---- drawing state (DRAWENV and the E1-E6 commands)
  void SetDrawArea(i32 x1, i32 y1, i32 x2, i32 y2);  // inclusive
  void SetDrawOffset(i32 x, i32 y);
  void SetTexturePage(u16 tpage);  // E1 low bits / polygon tpage field
  void SetDither(bool on) { m_dither = on; }
  void SetTextureWindow(u32 word);  // E2 payload
  void SetMask(bool set, bool check) {
    m_maskSet = set;
    m_maskCheck = check;
  }

  // Executes one packet's command words (the words after the ordering-table
  // tag). Returns words consumed.
  usize Execute(std::span<const u32> words, bool world = false,
                const Render_PrimitiveGeometry* geometry = nullptr);
  usize Execute(std::span<const u32> words, PrimitiveSpace space,
                const Render_PrimitiveGeometry* geometry = nullptr);

  void ConfigureEffectPathTrace(std::optional<EffectPathTraceRange> range);
  void SetEffectPathTraceTick(u64 tick);
  bool IsEffectPathTraceEnabled() const { return m_effectTrace; }

  // ---- display
  Display& DisplayState() {
    ++m_revision;
    return m_display;
  }
  const Display& DisplayState() const { return m_display; }
  u64 Revision() const { return m_revision; }
  // Converts what the TV shows to RGBA8 (0xAABBGGRR). Returns false when the
  // display is blanked.
  bool Present(std::vector<u32>& rgba, i32& width, i32& height) const;
  // Leaves the composited image on Vulkan; CPU pixels are requested only for
  // explicit captures. PresentWindow displays it through the same device.
  bool PresentGpu(std::vector<u32>* capture, i32& width, i32& height) const;

  u16 At(i32 x, i32 y) const {
    return m_px[(y & (Height - 1)) * Width + (x & (Width - 1))];
  }
  std::span<const u16> Pixels() const;

 private:
  struct Vertex {
    i32 x, y;
    i32 r, g, b;
    i32 u, v;
    float precise_x = 0, precise_y = 0;
    bool precise = false;
  };
  struct Prim {
    bool textured = false, gouraud = false, semi = false, raw = false;
    u16 clut = 0;
#ifdef ROOD_ANDROID
    const Android::HdUi::Image* replacement = nullptr;
#endif
  };

  struct PixelScale {
    int numerator = 1, denominator = 1;
    int Map(int value) const { return value * numerator / denominator; }
    float Map(float value) const { return value * numerator / denominator; }
    int Unmap(int value) const { return value * denominator / numerator; }
    int Ceil() const { return (numerator + denominator - 1) / denominator; }
  };

  struct Surface {
    Rect area;
    i32 width = 0, height = 0, margin = 0;
    PixelScale scaleX, scaleY;
    bool world = false, dirty = false;
    std::vector<u16> pixels;
    std::vector<u8> ditherX, ditherY;
    std::vector<u8> world_mask;
    std::vector<SceneTriangle> triangles;
    mutable std::vector<RasterCommand> commands;
    mutable std::vector<std::shared_ptr<const RasterSource>> sources;
    mutable usize raster_source_bytes = 0;
#ifdef ROOD_ANDROID
    mutable bool raster_changed = false;
    mutable Rect asset_writes{};
#endif
  };
  bool Enhanced() const {
    return m_presentation.NativeOutput() || m_presentation.resolution_scale > 1 ||
           m_presentation.widescreen_3d || m_graphics.vulkan;
  }
  Surface* ActiveSurface() {
    return m_surface >= 0 && static_cast<usize>(m_surface) < m_surfaces.size()
               ? &m_surfaces[m_surface]
               : nullptr;
  }
  void MirrorPixel(Surface& surface, i32 x, i32 y, u16 color);
  std::array<int, 2> OutputExtent() const;
  void SyncSurfaces(Rect area, bool fill_sides = false,
                    std::optional<u16> uniform = {});
  void EnhancedPolygon(std::span<const Vertex> vertices, const Prim& primitive,
                       bool full_background = false);
  void EnhancedLine(Vertex a, Vertex b, const Prim& primitive);
  void EnhancedRectangle(i32 x, i32 y, i32 w, i32 h, i32 u, i32 v, u32 color,
                         const Prim& primitive);
  void ScalePresentation(std::vector<u32>& rgba, i32& width, i32& height) const;
  void BeginEnhanced(bool world_view = true, bool full_background = false);
  void EndEnhanced();
  bool GpuRaster() const { return m_graphics.vulkan && m_graphics.gpu_raster; }
  RasterCommand RasterState(const Prim& primitive, u32 kind = 0,
                            Rect texture_uv = {0, 0, 256, 256});
  void RecordTriangle(const Vertex& a, const Vertex& b, const Vertex& c,
                      const Prim& primitive);
  void RecordPaint(Surface& surface, i32 x, i32 y, u16 color, bool blend);
  void RecordUpload(Surface& surface, Rect area,
                    std::optional<u16> uniform = {}, bool sides = false);
  void ClearRasterCommands(const Surface& surface) const;
  void AppendRasterCommand(Surface& surface, RasterCommand command);
  void SetRasterMapping(RasterCommand& command, const Surface& surface);
  u32 RasterSourceIndex(Surface& surface,
                        std::shared_ptr<const RasterSource> source);
  void InvalidateRasterTextures(Rect area) const;
  std::shared_ptr<const RasterSource> RasterTexture(Rect area, Rect sampled);
#ifdef ROOD_ANDROID
  void EnsureGpuDrawSurface();
  void FlushGpuSurfaces(Rect area, bool overwrite);
  void FlushGpuSurfaces(Rect area) const;
  bool FlushGpuSurface(const Surface& surface, bool present) const;
  void ReserveGpuRaster(Surface& surface, usize bytes);
  bool PresentGpuVram(i32& width, i32& height) const;
  bool CanReplaceGpuTexture(u16 clut, Rect uv) const;
#endif
  struct TextureCache {
    Rect area;
    std::shared_ptr<const RasterSource> source;
  };
  mutable std::vector<TextureCache> m_rasterTextures;
#ifdef ROOD_ANDROID
  std::vector<std::pair<const Android::HdUi::Image*,
                        std::shared_ptr<const RasterSource>>> m_rasterHdTextures;
#endif

  void Triangle(const Vertex& a, const Vertex& b, const Vertex& c,
                const Prim& p);
  void Rectangle(i32 x, i32 y, i32 w, i32 h, i32 u, i32 v, u32 color,
                 const Prim& p);
  void Line(Vertex a, Vertex b, const Prim& p);
  void TracePrimitive(const u32* command, std::span<const Vertex> vertices,
                      const Prim& primitive) const;
  void Plot(i32 x, i32 y, i32 r, i32 g, i32 b, i32 u, i32 v, const Prim& p,
            bool dither);
  u16 Texel(i32 u, i32 v, u16 clut) const;

  // Android keeps CPU-uploaded texels here for HD asset matching. Drawn
  // pixels and game readbacks belong to Vulkan when GPU drawing is enabled.
  std::vector<u16> m_px;
#ifdef ROOD_ANDROID
  mutable std::vector<u16> m_vramReadback;
  mutable std::vector<u8> m_uploadKnown;
#endif
  u64 m_revision = 1;
  i32 m_areaX1 = 0, m_areaY1 = 0, m_areaX2 = 1023, m_areaY2 = 511;
  i32 m_offX = 0, m_offY = 0;
  i32 m_pageX = 0, m_pageY = 0, m_semiMode = 0, m_depth = 0;
  bool m_dither = false;
  bool m_maskSet = false, m_maskCheck = false;
  u32 m_winMaskX = 0, m_winMaskY = 0, m_winOffX = 0, m_winOffY = 0;
  Display m_display;
  std::optional<EffectPathTraceRange> m_effectTraceRange;
  bool m_effectTrace = false;
  PresentationSettings m_presentation;
  GraphicsSettings m_graphics;
  std::vector<Surface> m_surfaces;
  int m_surface = -1;
  bool m_nativeDraw = false, m_mirrorUi = true;
  bool m_litPrimitive = false;
  bool m_previewPrimitive = false;
  std::array<i32, 4> m_savedArea{};
};

// The page space the copied game draws into (libgpu shims) and the host
// presents.
PageSpace& GamePages();

}  // namespace VS::Render
