#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Native draw-space annotations, captured when a producer submits a primitive.
// The ordering key and the original packet/texture coordinates are unchanged.
int Render_SetWorldPrimitives(int world);
// Menu models use scaled geometry with menu lighting and native UI clipping.
int Render_SetPreviewPrimitives(int preview);
int Render_WorldHorizontalMargin(void);
void Render_ClassifyPrimitive(const void* packet);
void Render_ForgetPrimitive(const void* packet);
int Render_IsWorldPrimitive(const void* packet);
int Render_IsPreviewPrimitive(const void* packet);

#ifdef __cplusplus
}
#endif
