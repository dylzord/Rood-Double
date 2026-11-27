#include "Field/ThirdPersonCamera.h"

#include <algorithm>
#include <cmath>

#include "Legacy/Psx.h"

extern "C" {
#include "Battle/ActionFlow.h"
#include "Field/Camera.h"
#include "Field/GameMode.h"
#include "Field/Interactions.h"
#include "Field/Transitions.h"
#include "Input/Controller.h"
#include "State/Timers.h"
}

namespace {
constexpr int kTurn = 4096;
constexpr double kDeadZone = 0.18;
constexpr double kYawSpeed = 32;  // angle units per 1/59.94-second game tick
constexpr double kPitchSpeed = 20;
constexpr double kZoomSpeed = 16;  // distance units per game tick
constexpr int kMinDistance = Field_ThirdPersonMinDistance;
constexpr int kMaxDistance = Field_ThirdPersonMaxDistance;
constexpr int kMinPitch = -896;  // avoid the vertical look-at singularity
constexpr int kMaxPitch = 0;     // level with the follow target
double yaw_fraction = 0, pitch_fraction = 0, zoom_fraction = 0;

bool CanOrbit() {
  if (Field_isFirstPersonViewEnabled || Field_cameraTransition ||
      Field_screenTransitionStep == 1 || Field_screenTransitionStep == 2 ||
      Field_screenTransitionStep == 4)
    return false;
  if (Field_controlMode == 1) return !Field_isInteractionPaused;
  // Shoulder mode keeps free look throughout battle, including action playback.
  // Normal mode retains its authored action camera.
  // Target selection pauses actors without locking its camera.
  return Field_controlMode == 2 &&
         (Field_IsShoulderCameraActive() || Battle_actionFlowMode == 1 ||
          Battle_actionFlowMode == 2 || Battle_actionFlowMode == 3);
}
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
}  // namespace

extern "C" {
void Field_ClampThirdPersonCameraDistance(void) {
  auto& distance = Field_sphericalCamera.values.distance;
  distance = Field_IsShoulderCameraActive()
                 ? std::clamp<int>(distance, Field_ShoulderMinDistance,
                                   Field_ShoulderMaxDistance)
                 : std::clamp(distance, kMinDistance, kMaxDistance);
}
void Field_ResetThirdPersonOrbitInput(void) {
  yaw_fraction = pitch_fraction = zoom_fraction = 0;
}
int Field_UpdateThirdPersonOrbitInput(void) {
  const auto& pad = Input_controllerPorts[0];
  if (!CanOrbit() || pad.controllerType != 7 || !pad.connected ||
      State_tickSpeed <= 0) {
    Field_ResetThirdPersonOrbitInput();
    return 0;
  }
  // The copied port's names are reversed: its leftStick fields receive PS1
  // response bytes 4/5, the physical RIGHT stick. Movement uses bytes 6/7.
  double x = Axis(pad.leftStickX), y = Axis(pad.leftStickY);
  const int ticks = std::clamp(State_tickSpeed, 1, 4);
  const bool shoulder = Field_IsShoulderCameraActive();
  auto& camera = Field_sphericalCamera;
  if (Input_previousButtons & PADL1) {
    // L1 owns the camera even with a centered stick, preventing a shoulder
    // snap before the player starts zooming. Horizontal motion is ignored.
    yaw_fraction = pitch_fraction = 0;
    const double magnitude = std::abs(y);
    if (magnitude > kDeadZone) {
      const double response = (magnitude - kDeadZone) / (1 - kDeadZone);
      const int step =
          Integrate(std::copysign(response, y) *
                        (shoulder ? kZoomSpeed / 2 : kZoomSpeed) * ticks,
                    zoom_fraction);
      camera.values.distance += step;
      Field_ClampThirdPersonCameraDistance();
      if (camera.values.distance ==
              (shoulder ? Field_ShoulderMinDistance : kMinDistance) ||
          camera.values.distance ==
              (shoulder ? Field_ShoulderMaxDistance : kMaxDistance))
        zoom_fraction = 0;
    } else {
      zoom_fraction = 0;
    }
    camera.initialDistance = camera.values.distance;
    camera.zoomVelocity = 0;
    // Settle the legacy zoom state so it retains this distance on release.
    // Select can still toggle to the other original preset afterward.
    camera.delta.mode = camera.values.distance < (1536 + 2304) / 2 ? 1 : 3;
    camera.delta.yaw = 0;
    camera.delta.distance = 0;
    camera.delta.pitch = camera.values.yaw;
    return 1;
  }
  zoom_fraction = 0;
  const double magnitude = std::hypot(x, y);
  if (magnitude <= kDeadZone) {
    Field_ResetThirdPersonOrbitInput();
    return shoulder ? 1 : 0;
  }
  const double response =
      std::min(1.0, (magnitude - kDeadZone) / (1 - kDeadZone));
  x *= response / magnitude;
  y *= response / magnitude;
  const int yaw = Integrate(x * kYawSpeed * ticks, yaw_fraction);
  // Non-inverted view control: push up to look up (lower the orbiting eye).
  const int pitch = Integrate(-y * kPitchSpeed * ticks, pitch_fraction);
  camera.values.yaw = ((camera.values.yaw + yaw) % kTurn + kTurn) % kTurn;
  camera.values.pitch =
      std::clamp(camera.values.pitch + pitch, shoulder ? -768 : kMinPitch,
                 shoulder ? 512 : kMaxPitch);
  if (camera.values.pitch == (shoulder ? -768 : kMinPitch) ||
      camera.values.pitch == (shoulder ? 512 : kMaxPitch))
    pitch_fraction = 0;
  // Analog motion takes over immediately from an unfinished 45-degree step.
  camera.delta.yaw = 0;
  camera.delta.distance = 0;
  camera.delta.pitch = camera.values.yaw;
  return 1;
}
}
