#pragma once

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "Render/Graphics.hpp"
#include "Render/Raster.hpp"
#include "Render/Scene.hpp"

struct SDL_Window;

namespace VS::Render {
struct LightingFrame {
  int width, height;
  int scale, margin;
  std::span<const SceneTriangle> triangles;
  std::span<const u16> vram;
  std::span<const u8> world_mask;
  std::span<const SceneLight> lights;
  SceneCamera camera;
  u64 scene_id;
  const RasterFrame* raster = nullptr;
};
class VulkanRenderer {
 public:
  VulkanRenderer();
  ~VulkanRenderer();
  VulkanRenderer(const VulkanRenderer&) = delete;
  VulkanRenderer& operator=(const VulkanRenderer&) = delete;
  bool Render(const LightingFrame& frame, const GraphicsSettings& settings,
              std::vector<u32>& rgba);
  bool InitWindow(SDL_Window* window);
  bool RenderToTexture(const LightingFrame& frame,
                       const GraphicsSettings& settings);
  bool UploadImage(std::span<const u32> rgba, int width, int height);
  bool LayoutImage(int width, int height, int offset_x, int offset_y,
                   std::array<int, 4> source_bounds);
  bool Readback(std::vector<u32>& rgba);
  std::shared_ptr<const RasterSource> SnapshotRaster();
#ifdef ROOD_ANDROID
  void ReleaseWindowSurface();
  void WriteVram(int x, int y, int w, int h, std::span<const u16> pixels,
                 std::optional<u16> fill, bool set_mask, bool check_mask);
  void WriteVram(int x, int y, const RasterSource& source,
                 bool set_mask, bool check_mask);
  std::shared_ptr<const RasterSource> CaptureVram(int x, int y, int w, int h);
  void ReadVram(int x, int y, int w, int h, std::span<u16> pixels);
  void ResolveVram(std::array<int, 4> region, int margin,
                   std::array<int, 4> mapping, std::array<int, 2> offset,
                   const RasterSource* snapshot = nullptr);
  bool PresentVram(int width, int height, std::array<int, 4> source,
                   std::array<int, 4> viewport, bool rgb24, bool enabled);
#endif
  bool PresentWindow(float aspect);
  bool Failed() const;
  void Shutdown();
  // A skipped rendered pose cannot reuse the preceding pose's motion vectors.
  void InvalidateHistory();
  const std::string& Status() const;
  u64 FrameCount() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
VulkanRenderer& LightingRenderer();
}  // namespace VS::Render
