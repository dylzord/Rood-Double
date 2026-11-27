#pragma once

struct Render_Camera;

#ifdef __cplusplus
extern "C" {
#endif

// Reset on menu entry; equipment changes retain the current viewing angle.
void Menu_ResetActorPreviewCamera(void);
// The physical right stick orbits a visible preview, preserving its UI anchor.
void Menu_UpdateActorPreviewCamera(struct Render_Camera* camera, int distance,
                                   int height, int slide);

#ifdef __cplusplus
}
#endif
