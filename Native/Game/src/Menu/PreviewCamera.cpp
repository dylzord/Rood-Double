#include "Menu/PreviewCamera.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "Core/Gte.h"
#include "Legacy/Psx.h"

extern "C" {
#include "Input/Controller.h"
#include "Render/Render.h"
#include "State/Timers.h"
}

namespace {
constexpr int kTurn = 4096;
constexpr int kInitialYaw = 0xB00;
constexpr int kPitchLimit = 768;
constexpr double kDeadZone = 0.18;
constexpr double kYawSpeed = 32;
constexpr double kPitchSpeed = 16;
int yaw = 0, pitch = 0;
double yaw_fraction = 0, pitch_fraction = 0;

double Axis(char value) {
  const int offset = static_cast<unsigned char>(value) - 128;
  return offset / (offset < 0 ? 128.0 : 127.0);
}

int Integrate(double delta, double& fraction) {
  fraction += delta;
  const int whole = static_cast<int>(fraction);
  fraction -= whole;
  return whole;
}

void UpdateInput() {
  const auto& pad = Input_controllerPorts[0];
  if (!pad.connected || pad.controllerType != 7 || State_tickSpeed <= 0) {
    yaw_fraction = pitch_fraction = 0;
    return;
  }
  // Copied port names are reversed: leftStick contains physical RIGHT axes.
  double x = Axis(pad.leftStickX), y = Axis(pad.leftStickY);
  const double magnitude = std::hypot(x, y);
  if (magnitude <= kDeadZone) {
    yaw_fraction = pitch_fraction = 0;
    return;
  }
  const double response =
      std::min(1.0, (magnitude - kDeadZone) / (1 - kDeadZone));
  x *= response / magnitude;
  y *= response / magnitude;
  const int ticks = std::clamp(State_tickSpeed, 1, 4);
  yaw = (yaw + Integrate(x * kYawSpeed * ticks, yaw_fraction)) % kTurn;
  if (yaw < 0) yaw += kTurn;
  pitch = std::clamp(pitch + Integrate(y * kPitchSpeed * ticks, pitch_fraction),
                     -kPitchLimit, kPitchLimit);
  if (pitch == -kPitchLimit || pitch == kPitchLimit) pitch_fraction = 0;
}
}  // namespace

void Menu_ResetActorPreviewCamera(void) {
  yaw = pitch = 0;
  yaw_fraction = pitch_fraction = 0;
}

void Menu_UpdateActorPreviewCamera(Render_Camera* camera, int distance,
                                   int height, int slide) {
  if (!camera) return;
  UpdateInput();
  const int sine = Core_Gte_Sin(kInitialYaw + yaw);
  const int cosine = Core_Gte_Cos(kInitialYaw + yaw);
  // Pan along the view's right axis so orbiting retains the model's menu
  // placement, including its existing slide-in and slide-out animations.
  camera->lookAt.vx = ((-sine * slide) >> 8) * distance;
  camera->lookAt.vy = -height * 2048;
  camera->lookAt.vz = ((cosine * slide) >> 8) * distance;
  const int radius = distance * 4;
  const int tilt = Core_Gte_Cos(pitch);
  camera->position.vx =
      camera->lookAt.vx + static_cast<int>(static_cast<std::int64_t>(cosine) *
                                           radius * tilt / kTurn);
  camera->position.vy = camera->lookAt.vy + Core_Gte_Sin(pitch) * radius;
  camera->position.vz =
      camera->lookAt.vz +
      static_cast<int>(static_cast<std::int64_t>(sine) * radius * tilt / kTurn);
  camera->angles.vx = camera->angles.vy = camera->angles.vz = 0;
  camera->farClip = kTurn;
}
