#include "Render/Presentation.h"

#include <unordered_set>

#include "Render/Geometry.h"
#include "Render/PageSpace.hpp"

namespace {
bool world_primitives = false;
bool preview_primitives = false;
std::unordered_set<const void*>& WorldPackets() {
  static std::unordered_set<const void*> packets;
  return packets;
}
std::unordered_set<const void*>& PreviewPackets() {
  static std::unordered_set<const void*> packets;
  return packets;
}
}  // namespace

extern "C" {
int Render_SetWorldPrimitives(int world) {
  const bool previous = world_primitives;
  world_primitives = world != 0;
  return previous ? 1 : 0;
}
int Render_SetPreviewPrimitives(int preview) {
  const bool previous = preview_primitives;
  preview_primitives = preview != 0;
  return previous ? 1 : 0;
}
int Render_WorldHorizontalMargin(void) {
  const auto& pages = VS::Render::GamePages();
  if (!world_primitives || preview_primitives ||
      !pages.Presentation().widescreen_3d)
    return 0;
  const auto area = pages.DisplayState().area;
  return (VS::Render::PresentationWidth(area.w, area.h, {1, true}) - area.w +
          1) /
         2;
}
void Render_ClassifyPrimitive(const void* packet) {
  Render_ForgetGeometry(packet);
  const auto& options = VS::Render::GamePages().Presentation();
  if (world_primitives && !preview_primitives &&
      (options.resolution_scale > 1 || options.widescreen_3d ||
       Render_GeometryEnabled()))
    WorldPackets().insert(packet);
  else
    WorldPackets().erase(packet);
  if (preview_primitives)
    PreviewPackets().insert(packet);
  else
    PreviewPackets().erase(packet);
}
void Render_ForgetPrimitive(const void* packet) {
  Render_ForgetGeometry(packet);
  WorldPackets().erase(packet);
  PreviewPackets().erase(packet);
}
int Render_IsWorldPrimitive(const void* packet) {
  return WorldPackets().contains(packet) ? 1 : 0;
}
int Render_IsPreviewPrimitive(const void* packet) {
  return PreviewPackets().contains(packet) ? 1 : 0;
}
}
