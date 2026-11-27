#pragma once

#include <stdint.h>

#include "Core/Gte.h"

#ifdef __cplusplus
extern "C" {
#endif
typedef struct Render_PrimitiveGeometry {
  float position[4][3];
  float depth[4];
  float previous[4][3];
  float screen[4][2];
  int precise;
  int count;
  int room;
} Render_PrimitiveGeometry;

// Sidecar geometry: never changes a PS1 packet's ABI or ordering-table key.
void Render_AnnotatePrimitive(const void* packet, const Core_GteWord* screen,
                              const float* depths, int count);
const Render_PrimitiveGeometry* Render_PrimitiveGeometryFor(const void* packet);
void Render_ForgetGeometry(const void* packet);
int Render_GeometryEnabled(void);
void Render_EnableGeometry(int enabled);
void Render_ViewToWorld(const float view[3], float output[3]);
void Render_AnnotateRoomPositions(const void* packet, const float view[4][3],
                                  int count);
void Render_AnnotateModelPositions(const void* packet, const float view[4][3],
                                   int count);
// -1 requests legacy clipping; otherwise returns precise front-facing status.
int Render_ViewPolygonFacing(const float view[4][3], int count);
void Render_CaptureRoomGeometry(const void* data);
void Render_BeginGeometryTick(uint64_t tick);
void Render_TrackPrimitiveMotion(const void* packet, const void* mesh,
                                 const void* owner);
#ifdef __cplusplus
}
#endif
