#include "Render/Scene.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "Render/Geometry.h"
#include "Render/RoomDraw.h"

namespace VS::Render {
namespace {
struct Fixture {
  int zone, room;
  float x, y, z, radius, r, g, b, size, flicker;
  int seed;
};
constexpr Fixture fixtures[]{
#include "Vulkan/FixtureLights.inc"
};
std::vector<SceneTriangle> room_occluders;
}  // namespace
std::span<const SceneTriangle> RoomOccluders() { return room_occluders; }
std::vector<SceneLight> RoomFixtureLights(int zone, int room, float time) {
  std::vector<SceneLight> result;
  for (const auto& f : fixtures) {
    if (f.zone != zone || f.room != room) continue;
    const float phase = static_cast<float>(f.seed % 4096);
    const float wave = std::sin(time * 9 + phase) * .55f +
                       std::sin(time * 17 + phase * 1.3f) * .3f;
    const float gain = std::max(.2f, 1 + f.flicker * wave);
    result.push_back({{f.x, f.y, f.z, f.radius},
                      {f.r * gain, f.g * gain, f.b * gain, f.size}});
    if (result.size() == 128) break;
  }
  return result;
}
}  // namespace VS::Render

extern "C" void Render_CaptureRoomGeometry(const void* data) {
  using VS::Render::room_occluders;
  using VS::Render::SceneTriangle;
  using VS::Render::SceneVertex;
  room_occluders.clear();
  unsigned groups_count;
  std::memcpy(&groups_count, data, sizeof(groups_count));
  if (groups_count > 4096) return;
  const auto* bytes = static_cast<const unsigned char*>(data);
  const auto* groups =
      reinterpret_cast<const Render_RoomGeometryGroup*>(bytes + 4);
  for (unsigned group = 0; group < groups_count; ++group) {
    const auto& g = groups[group];
    if ((g.flags & 0x1100) != 0) continue;
    const unsigned shift = (g.flags & 0x800) != 0 ? 0 : 3;
    const auto* polygon = bytes + g.polygonOffset;
    unsigned counts[2];
    std::memcpy(counts, polygon, sizeof(counts));
    polygon += 8;
    if (counts[0] > 65536 || counts[1] > 65536) continue;
    for (int kind = 0; kind < 2; ++kind)
      for (unsigned face = 0; face < counts[kind];
           ++face, polygon += kind == 0 ? 32 : 40) {
        const int corners = kind == 0 ? 3 : 4;
        if ((polygon[15] & 2) != 0) continue;
        Render_RoomVertex vertices[4]{};
        Render_DecodeRoomPolygonVertices(polygon, kind == 0 ? 32 : 40, shift,
                                         vertices);
        if (corners == 4) {
          const auto* delta =
              reinterpret_cast<const signed char*>(polygon + 32);
          vertices[3].position.vx = static_cast<int16_t>(
              vertices[0].position.vx + delta[0] * (1 << shift));
          vertices[3].position.vy = static_cast<int16_t>(
              vertices[0].position.vy + delta[1] * (1 << shift));
          vertices[3].position.vz = static_cast<int16_t>(
              vertices[0].position.vz + delta[2] * (1 << shift));
        }
        constexpr int colors[4]{12, 16, 20, 36}, us[4]{24, 28, 19, 35},
            vs[4]{25, 29, 23, 39};
        std::array<SceneVertex, 4> converted{};
        for (int k = 0; k < corners; ++k) {
          const float local[3]{static_cast<float>(vertices[k].position.vx),
                               static_cast<float>(vertices[k].position.vy),
                               static_cast<float>(vertices[k].position.vz)};
          float view[3]{};
          for (int r = 0; r < 3; ++r) {
            view[r] = static_cast<float>(g.view.t[r]);
            for (int c = 0; c < 3; ++c)
              view[r] +=
                  static_cast<float>(g.view.m[r][c]) * local[c] / 4096.0f;
          }
          Render_ViewToWorld(view, converted[k].position.data());
          converted[k].position[3] = view[2];
          converted[k].screen_uv = {0, 0, static_cast<float>(polygon[us[k]]),
                                    static_cast<float>(polygon[vs[k]])};
          converted[k].color = {polygon[colors[k]] / 128.0f,
                                polygon[colors[k] + 1] / 128.0f,
                                polygon[colors[k] + 2] / 128.0f, 1};
        }
        uint16_t clut, page;
        std::memcpy(&clut, polygon + 26, 2);
        std::memcpy(&page, polygon + 30, 2);
        SceneTriangle t{{converted[0], converted[1], converted[2]},
                        {page, clut, 1, 1}};
        room_occluders.push_back(t);
        if (corners == 4) {
          t.vertices = {converted[1], converted[2], converted[3]};
          room_occluders.push_back(t);
        }
      }
  }
}
