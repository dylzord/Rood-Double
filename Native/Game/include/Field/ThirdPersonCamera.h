#pragma once

#ifdef __cplusplus
extern "C" {
#endif

enum {
  Field_ThirdPersonMinDistance = 128,
  Field_ThirdPersonMaxDistance = 4096,
  Field_ShoulderMinDistance = 192,
  Field_ShoulderMaxDistance = 960,
  Field_ShoulderProjection = 256
};

// Returns nonzero when the physical right stick owns the camera this update.
// L1 + vertical stick zooms; otherwise the stick orbits. Select keeps its
// presets.
int Field_UpdateThirdPersonOrbitInput(void);
void Field_ResetThirdPersonOrbitInput(void);
// Shared by zoom input and gameplay movement; do not reapply the PS1 presets.
void Field_ClampThirdPersonCameraDistance(void);

struct Field_SphericalCamera;
struct Render_Camera;
int Field_IsShoulderCameraActive(void);
int Field_IsShoulderCameraEnabled(void);
void Field_ToggleShoulderCamera(void);
void Field_SuspendShoulderCamera(void);
void Field_UpdateShoulderCameraContext(void);
int Field_UpdateShoulderFollowCamera(void);
void Field_ResetShoulderCameraForRoom(void);
void Field_ResetShoulderCamera(void);
// Saves retain the normal camera independently of the temporary shoulder view.
void Field_CaptureNormalCamera(struct Field_SphericalCamera* spherical,
                               struct Render_Camera* camera);

#ifdef __cplusplus
}
#endif
