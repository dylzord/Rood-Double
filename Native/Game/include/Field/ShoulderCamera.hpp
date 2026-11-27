#pragma once

#include <array>
#include <span>

#include "Render/Scene.hpp"

namespace VS::Game {
// Sweep a buffered camera boom against opaque room triangles, in world units.
float CameraBoomFraction(const std::array<float, 3>& start,
                         const std::array<float, 3>& end, float radius,
                         std::span<const Render::SceneTriangle> triangles);

struct ShoulderCameraPose {
  std::array<float, 3> look_at, position;
  float fraction;
};
// Sweep the full desired pose from the player, then shorten both the lateral
// offset and boom together. Previous collision results never move the sweep.
ShoulderCameraPose ResolveShoulderCamera(
    const std::array<float, 3>& pivot, const std::array<float, 3>& look_at,
    const std::array<float, 3>& eye, float previous_fraction, int ticks,
    std::span<const Render::SceneTriangle> triangles);
}  // namespace VS::Game
