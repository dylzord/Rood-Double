#include "Render/Geometry.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

#include "Render/Frame.h"
#include "Render/Presentation.h"
#include "Render/Render.h"
#include "Render/Scene.hpp"
#include "Render/UiPrimitives.h"

namespace {
bool enabled = false;
std::unordered_map<const void*, Render_PrimitiveGeometry> geometry;
struct MotionKey {
  const void* mesh;
  const void* owner;
  bool operator==(const MotionKey&) const = default;
};
struct MotionHash {
  std::size_t operator()(const MotionKey& key) const {
    return std::hash<const void*>{}(key.mesh) ^
           (std::hash<const void*>{}(key.owner) << 1);
  }
};
struct MotionRecord {
  Render_PrimitiveGeometry now{}, previous{};
  uint64_t tick = 0;
};
std::unordered_map<MotionKey, MotionRecord, MotionHash> motion;
uint64_t geometry_tick = 0;
std::array<float, 9> InverseView() {
  // All vertices in a view share this inverse. Translation is applied below,
  // independently, so moving the camera without rotating also reuses it.
  static std::array<int16_t, 9> previous_rotation{};
  static std::array<float, 9> cached{};
  static bool valid = false;
  const auto& matrix = Render_frameScratch.viewMatrix;
  if (valid &&
      std::memcmp(previous_rotation.data(), matrix.m, sizeof(matrix.m)) == 0)
    return cached;
  std::memcpy(previous_rotation.data(), matrix.m, sizeof(matrix.m));
  valid = true;
  float a[3][3]{};
  for (int r = 0; r < 3; ++r)
    for (int c = 0; c < 3; ++c)
      a[r][c] = Render_frameScratch.viewMatrix.m[r][c] / 4096.0f;
  const float det = a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) -
                    a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) +
                    a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
  if (std::abs(det) < 1e-8f) return cached = {1, 0, 0, 0, 1, 0, 0, 0, 1};
  std::array<float, 9> inverse{};
  for (int r = 0; r < 3; ++r)
    for (int c = 0; c < 3; ++c)
      inverse[r * 3 + c] =
          (a[(c + 1) % 3][(r + 1) % 3] * a[(c + 2) % 3][(r + 2) % 3] -
           a[(c + 1) % 3][(r + 2) % 3] * a[(c + 2) % 3][(r + 1) % 3]) /
          det;
  cached = inverse;
  return inverse;
}
void AnnotateViewPositions(const void* packet, const float view[4][3],
                           int count, bool room) {
  if (!enabled || !packet || count < 3 || count > 4) return;
  Render_PrimitiveGeometry entry{};
  entry.count = count;
  entry.room = room;
  float h, ofx, ofy;
  Core_Gte_GetProjection(&h, &ofx, &ofy);
  entry.precise = h > 0;
  for (int i = 0; i < count; ++i) {
    if (!room && (!std::isfinite(view[i][2]) || view[i][2] < 1)) {
      geometry.erase(packet);
      return;
    }
    entry.depth[i] = view[i][2];
    Render_ViewToWorld(view[i], entry.position[i]);
    std::copy_n(entry.position[i], 3, entry.previous[i]);
    if (std::isfinite(view[i][0]) && std::isfinite(view[i][1]) &&
        std::isfinite(view[i][2]) && view[i][2] > 0) {
      entry.screen[i][0] = ofx + h * view[i][0] / view[i][2];
      entry.screen[i][1] = ofy + h * view[i][1] / view[i][2];
      // Keep the legacy clipping path for vertices outside the GTE's range.
      for (float coordinate : entry.screen[i])
        if (!std::isfinite(coordinate) || coordinate < -1024 ||
            coordinate > 1023)
          entry.precise = 0;
    } else {
      entry.precise = 0;
    }
  }
  geometry.insert_or_assign(packet, entry);
}
}  // namespace

extern "C" {
int Render_ViewPolygonFacing(const float view[4][3], int count) {
  if (!enabled || count < 3 || count > 4) return -1;
  float x[4]{}, y[4]{};
  for (int i = 0; i < count; ++i) {
    if (!std::isfinite(view[i][0]) || !std::isfinite(view[i][1]) ||
        !std::isfinite(view[i][2]) || view[i][2] <= 0)
      return -1;
    x[i] = view[i][0] / view[i][2];
    y[i] = view[i][1] / view[i][2];
  }
  const auto front = [&](int a, int b, int c) {
    return (x[b] - x[a]) * (y[c] - y[a]) - (y[b] - y[a]) * (x[c] - x[a]) > 0;
  };
  return front(0, 1, 2) || (count == 4 && front(1, 3, 2));
}
void Render_BeginGeometryTick(uint64_t tick) {
  geometry_tick = tick;
  if ((tick % 120) == 0) {
    std::erase_if(motion, [tick](const auto& item) {
      return tick > item.second.tick + 120;
    });
  }
}
void Render_TrackPrimitiveMotion(const void* packet, const void* mesh,
                                 const void* owner) {
  if (!enabled) return;
  const auto found = geometry.find(packet);
  if (found == geometry.end()) return;
  auto& entry = found->second;
  auto& record = motion[{mesh, owner}];
  if (record.tick != geometry_tick) {
    record.previous =
        geometry_tick > record.tick && geometry_tick - record.tick <= 2
            ? record.now
            : entry;
    record.tick = geometry_tick;
  }
  for (int i = 0; i < entry.count; ++i)
    std::copy_n(record.previous.count == entry.count
                    ? record.previous.position[i]
                    : entry.position[i],
                3, entry.previous[i]);
  record.now = entry;
}
void Render_ViewToWorld(const float view[3], float output[3]) {
  const auto inverse = InverseView();
  for (int r = 0; r < 3; ++r) {
    output[r] = 0;
    for (int c = 0; c < 3; ++c)
      output[r] +=
          inverse[r * 3 + c] *
          (view[c] - static_cast<float>(Render_frameScratch.viewMatrix.t[c]));
  }
}
void Render_AnnotateRoomPositions(const void* packet, const float view[4][3],
                                  int count) {
  AnnotateViewPositions(packet, view, count, true);
}
void Render_AnnotateModelPositions(const void* packet, const float view[4][3],
                                   int count) {
  AnnotateViewPositions(packet, view, count, false);
}
int Render_GeometryEnabled(void) { return enabled; }
void Render_EnableGeometry(int value) {
  enabled = value != 0;
  geometry.clear();
  motion.clear();
}
void Render_ForgetGeometry(const void* packet) { geometry.erase(packet); }
const Render_PrimitiveGeometry* Render_PrimitiveGeometryFor(
    const void* packet) {
  const auto found = geometry.find(packet);
  return found == geometry.end() ? nullptr : &found->second;
}
void Render_AnnotatePrimitive(const void* packet, const Core_GteWord* screen,
                              const float* depths, int count) {
  if (!enabled || !packet || Render_IsPreviewPrimitive(packet) || !screen ||
      !depths || count < 3 || count > 4)
    return;
  float h, ofx, ofy;
  Core_Gte_GetProjection(&h, &ofx, &ofy);
  if (h <= 0) return;
  Render_PrimitiveGeometry entry{};
  entry.count = count;
  const auto inverse = InverseView();
  for (int i = 0; i < count; ++i) {
    if (!std::isfinite(depths[i]) || depths[i] <= 0) return;
    entry.depth[i] = depths[i];
    const float view[3] = {
        (static_cast<int16_t>(screen[i]) - ofx) * depths[i] / h,
        (static_cast<int16_t>(static_cast<unsigned>(screen[i]) >> 16) - ofy) *
            depths[i] / h,
        depths[i]};
    for (int r = 0; r < 3; ++r)
      for (int c = 0; c < 3; ++c)
        entry.position[i][r] +=
            inverse[r * 3 + c] *
            (view[c] - static_cast<float>(Render_frameScratch.viewMatrix.t[c]));
    std::copy_n(entry.position[i], 3, entry.previous[i]);
  }
  geometry.insert_or_assign(packet, entry);
}
}

namespace VS::Render {
SceneCamera CurrentSceneCamera(int width, int height) {
  SceneCamera camera{};
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 3; ++c)
      camera.world_to_view[c * 4 + r] =
          Render_frameScratch.viewMatrix.m[r][c] / 4096.0f;
    camera.world_to_view[12 + r] =
        static_cast<float>(Render_frameScratch.viewMatrix.t[r]);
  }
  camera.world_to_view[15] = 1;
  float h, ofx, ofy;
  Core_Gte_GetProjection(&h, &ofx, &ofy);
  camera.view_to_clip[0] = 2 * h / static_cast<float>(std::max(width, 1));
  camera.view_to_clip[5] = 2 * h / static_cast<float>(std::max(height, 1));
  camera.view_to_clip[10] = 1.00001f;
  camera.view_to_clip[11] = 1;
  camera.view_to_clip[14] = -1.00001f;
  return camera;
}
}  // namespace VS::Render
