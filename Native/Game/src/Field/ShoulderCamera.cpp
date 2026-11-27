#include "Field/ShoulderCamera.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "Field/ThirdPersonCamera.h"
#include "Legacy/Psx.h"
#include "Render/Geometry.h"
#include "Render/RoomDraw.h"

extern "C" {
#include "Actors/ActorRecord.h"
#include "Field/Camera.h"
#include "Field/GameMode.h"
#include "Field/Interactions.h"
#include "Field/Mpd.h"
#include "Field/Room.h"
#include "Field/RoomRendering.h"
#include "Field/Transitions.h"
#include "Render/Camera.h"
#include "Render/UiPrimitives.h"
#include "State/Timers.h"
}

namespace {
using Point = std::array<float, 3>;
Point Sub(Point a, Point b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
float Dot(Point a, Point b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Point Cross(Point a, Point b) {
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2],
          a[0] * b[1] - a[1] * b[0]};
}
Point Position(const VS::Render::SceneVertex& v) {
  return {v.position[0], v.position[1], v.position[2]};
}
float Hit(Point start, Point direction, Point a, Point e1, Point e2) {
  const auto p = Cross(direction, e2);
  const float det = Dot(e1, p);
  if (std::abs(det) < 0.00001f) return 1;
  const auto t = Sub(start, a);
  const float u = Dot(t, p) / det;
  if (u < 0 || u > 1) return 1;
  const auto q = Cross(t, e1);
  const float v = Dot(direction, q) / det;
  if (v < 0 || u + v > 1) return 1;
  const float distance = Dot(e2, q) / det;
  return distance > 0.00001f && distance < 1 ? distance : 1;
}

bool enabled = false, applied = false, initialized = false;
bool align_after_room = false;
Field_SphericalCamera normal_camera{}, shoulder_camera{};
int normal_projection = 512;
float boom_fraction = 1;
const void* collision_room = nullptr;
std::vector<VS::Render::SceneTriangle> occluders;

bool Transitioning() {
  return Field_cameraTransition || Field_isFirstPersonViewEnabled ||
         Field_screenTransitionStep == 1 || Field_screenTransitionStep == 2 ||
         Field_screenTransitionStep == 4;
}
void Settle(Field_SphericalCamera& camera) {
  camera.delta.yaw = camera.delta.distance = camera.zoomVelocity = 0;
  camera.delta.pitch = camera.values.yaw;
  camera.initialDistance = camera.values.distance;
  camera.delta.mode = camera.values.distance < 1920 ? 1 : 3;
}
void CenterNormalCamera(Field_SphericalCamera& spherical,
                        Render_Camera& camera) {
  if (const auto* actor = Actors_actorRecords[0]) {
    const auto& position = actor->instance.position;
    camera.lookAt = {position.vx * ONE, (position.vy - 90) * ONE,
                     position.vz * ONE, 0};
    Field_ComputeSphericalCameraPosition(&camera.position, &camera.lookAt,
                                         &spherical.values);
    camera.angles = {spherical.values.pitch, spherical.values.yaw, 0, 0};
  }
}
void RememberNormalCamera() {
  normal_camera = Field_sphericalCamera;
  normal_camera.values.distance = normal_camera.initialDistance;
  Settle(normal_camera);
  normal_projection = Render_projectionDistance;
}
void Apply() {
  RememberNormalCamera();
  if (!initialized) {
    shoulder_camera = {};
    shoulder_camera.values = {Actors_actorRecords[0]->instance.facing & 4095,
                              -64, 320, 0};
    Settle(shoulder_camera);
    initialized = true;
  }
  if (align_after_room) {
    shoulder_camera.values.yaw = Actors_actorRecords[0]->instance.facing & 4095;
    Settle(shoulder_camera);
    align_after_room = false;
  }
  Field_sphericalCamera = shoulder_camera;
  Render_SetCameraProjectionDistance(Field_ShoulderProjection);
  Field_ResetThirdPersonOrbitInput();
  boom_fraction = 1;
  applied = true;
}
void Suspend() {
  shoulder_camera = Field_sphericalCamera;
  Field_sphericalCamera = normal_camera;
  CenterNormalCamera(Field_sphericalCamera, Render_frameScratch.camera);
  Render_SetCameraProjectionDistance(normal_projection);
  Field_ResetThirdPersonOrbitInput();
  applied = false;
}
Point World(const VECTOR& point) {
  return {point.vx / 4096.0f, point.vy / 4096.0f, point.vz / 4096.0f};
}
VECTOR Fixed(const Point& point) {
  return {static_cast<int>(point[0] * ONE), static_cast<int>(point[1] * ONE),
          static_cast<int>(point[2] * ONE), 0};
}
void CacheRoom() {
  if (collision_room == Field_roomData.geometry) return;
  occluders.clear();
  collision_room = Field_roomData.geometry;
  if (!collision_room ||
      !Render_ValidateRoomGeometry(collision_room,
                                   Field_roomData.header.geometryLength))
    return;
  // Build once per room even with Vulkan disabled. Camera collision must not
  // depend on lighting settings or on the previous room's visibility cache.
  Render_UpdateRoomGroupTransforms(Field_roomData.geometry);
  Render_CaptureRoomGeometry(collision_room);
  const auto room = VS::Render::RoomOccluders();
  occluders.assign(room.begin(), room.end());
}
}  // namespace

namespace VS::Game {
float CameraBoomFraction(const Point& start, const Point& end, float radius,
                         std::span<const Render::SceneTriangle> triangles) {
  const auto direction = Sub(end, start);
  const float length = std::sqrt(Dot(direction, direction));
  if (length < 0.001f) return 1;
  auto right = Cross(direction, {0, 1, 0});
  const float side = std::sqrt(Dot(right, right));
  if (side < 0.001f)
    right = {1, 0, 0};
  else
    for (auto& value : right) value /= side;
  auto up = Cross(right, direction);
  for (auto& value : up) value /= length;
  const Point offsets[]{
      {0, 0, 0},
      {right[0] * radius, right[1] * radius, right[2] * radius},
      {-right[0] * radius, -right[1] * radius, -right[2] * radius},
      {up[0] * radius, up[1] * radius, up[2] * radius},
      {-up[0] * radius, -up[1] * radius, -up[2] * radius}};
  float fraction = 1;
  for (const auto& triangle : triangles) {
    const auto a = Position(triangle.vertices[0]);
    const auto b = Position(triangle.vertices[1]);
    const auto c = Position(triangle.vertices[2]);
    bool outside = false;
    for (int axis = 0; axis < 3; ++axis) {
      if (std::max({a[axis], b[axis], c[axis]}) <
              std::min(start[axis], end[axis]) - radius ||
          std::min({a[axis], b[axis], c[axis]}) >
              std::max(start[axis], end[axis]) + radius)
        outside = true;
    }
    if (outside) continue;
    const auto e1 = Sub(b, a), e2 = Sub(c, a);
    for (const auto& offset : offsets) {
      const Point origin{start[0] + offset[0], start[1] + offset[1],
                         start[2] + offset[2]};
      fraction = std::min(fraction, Hit(origin, direction, a, e1, e2));
    }
  }
  return fraction < 1 ? std::max(0.0f, fraction - radius / length) : 1;
}

ShoulderCameraPose ResolveShoulderCamera(
    const Point& pivot, const Point& look_at, const Point& eye,
    float previous_fraction, int ticks,
    std::span<const Render::SceneTriangle> triangles) {
  const float limit = CameraBoomFraction(pivot, eye, 24, triangles);
  const float previous = std::clamp(previous_fraction, 0.0f, 1.0f);
  const float fraction =
      limit < previous
          ? limit
          : previous +
                (limit - previous) * (1 - std::pow(.85f, std::max(1, ticks)));
  ShoulderCameraPose pose{{}, {}, fraction};
  const auto view = Sub(look_at, eye);
  const float view_length = std::sqrt(Dot(view, view));
  // The legacy view matrix rounds its direction to whole world units. Keep a
  // virtual aim point ahead of a fully compressed camera so it never loses its
  // yaw/pitch and snaps to the world axis when touching a door frame.
  const float view_scale =
      view_length > .001f ? std::max(fraction, 16 / view_length) : fraction;
  for (int axis = 0; axis < 3; ++axis) {
    pose.position[axis] = pivot[axis] + (eye[axis] - pivot[axis]) * fraction;
    pose.look_at[axis] = pose.position[axis] + view[axis] * view_scale;
  }
  return pose;
}
}  // namespace VS::Game

extern "C" {
int Field_IsShoulderCameraActive(void) { return enabled && applied; }
int Field_IsShoulderCameraEnabled(void) { return enabled; }
void Field_ToggleShoulderCamera(void) {
  if (Field_controlMode != 1 || Field_isInteractionPaused || Transitioning() ||
      !Actors_actorRecords[0])
    return;
  if (enabled) {
    if (applied) Suspend();
    enabled = false;
  } else {
    enabled = true;
    Apply();
  }
}
void Field_UpdateShoulderCameraContext(void) {
  if (!enabled) return;
  const bool authored = Field_controlMode == 0 || Field_controlMode == 3 ||
                        Field_controlMode == 7;
  if (applied && (authored || Field_cameraTransition))
    Suspend();
  else if (!applied &&
           ((Field_controlMode == 1 && !Field_isInteractionPaused) ||
            Field_controlMode == 2) &&
           !Transitioning() && Actors_actorRecords[0])
    Apply();
}
void Field_SuspendShoulderCamera(void) {
  if (applied) Suspend();
}
int Field_UpdateShoulderFollowCamera(void) {
  if (!Field_IsShoulderCameraActive() || Transitioning() ||
      !Actors_actorRecords[0])
    return 0;
  const auto& actor = *Actors_actorRecords[0];
  const auto& position = actor.instance.position;
  const int height = std::clamp(actor.collisionHeight * 3 / 4, 96, 192);
  VECTOR pivot{position.vx * ONE, (position.vy - height) * ONE,
               position.vz * ONE, 0};
  auto& camera = Render_frameScratch.camera;
  const int yaw = Field_sphericalCamera.values.yaw;
  // Collision always tests the same desired pose. Feeding the shortened
  // shoulder offset back into this sweep made door frames alternate hit/miss.
  const int shoulder_offset = 64;
  VECTOR offset{pivot.vx - Core_Gte_Cos(yaw) * shoulder_offset, pivot.vy,
                pivot.vz + Core_Gte_Sin(yaw) * shoulder_offset, 0};
  if (Field_roomData.geometry) Field_ClearGeometryOcclusion();
  CacheRoom();
  VECTOR desired{};
  Field_ComputeSphericalCameraPosition(&desired, &offset,
                                       &Field_sphericalCamera.values);
  const auto pose = VS::Game::ResolveShoulderCamera(
      World(pivot), World(offset), World(desired), boom_fraction,
      State_tickSpeed, occluders);
  boom_fraction = pose.fraction;
  camera.lookAt = Fixed(pose.look_at);
  camera.position = Fixed(pose.position);
  shoulder_camera = Field_sphericalCamera;
  return 1;
}
void Field_ResetShoulderCameraForRoom(void) {
  // Room initialization reads the preferred normal zoom. Do not let the
  // shoulder distance become that room's normal camera preset, and do not
  // access actors that the room/zone loader may already have released.
  if (applied) {
    shoulder_camera = Field_sphericalCamera;
    Field_sphericalCamera = normal_camera;
    Render_SetCameraProjectionDistance(normal_projection);
  }
  applied = false;
  align_after_room = true;
  collision_room = nullptr;
  occluders.clear();
}
void Field_ResetShoulderCamera(void) {
  if (applied) Suspend();
  enabled = applied = initialized = false;
  align_after_room = false;
  collision_room = nullptr;
  occluders.clear();
}
void Field_CaptureNormalCamera(Field_SphericalCamera* spherical,
                               Render_Camera* camera) {
  *spherical = Field_sphericalCamera;
  *camera = Render_frameScratch.camera;
  if (Field_IsShoulderCameraActive()) {
    *spherical = normal_camera;
    CenterNormalCamera(*spherical, *camera);
  }
}
}
