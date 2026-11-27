#pragma once

#include <array>
#include <span>
#include <vector>

#include "Core/Types.hpp"

namespace VS::Render {
// vec4 records also form the std430 GPU storage-buffer layout.
struct SceneVertex {
  std::array<float, 4> position{};   // world xyz, view depth
  std::array<float, 4> screen_uv{};  // native screen xy, UV
  std::array<float, 4> color{};
  std::array<float, 4> previous{};
};
struct SceneTriangle {
  std::array<SceneVertex, 3> vertices;
  std::array<u32, 4> material{};  // tpage, clut, textured/raw flags, reserved
};
struct SceneLight {
  std::array<float, 4> position_radius{};
  std::array<float, 4> color_size{};
};
struct SceneCamera {
  std::array<float, 16> world_to_view{};
  std::array<float, 16> view_to_clip{};
};
std::vector<SceneLight> RoomFixtureLights(int zone, int room, float time);
SceneCamera CurrentSceneCamera(int width, int height);
std::span<const SceneTriangle> RoomOccluders();
}  // namespace VS::Render
