#pragma once

typedef struct Field_CollisionSampleScratch Field_CollisionSampleScratch;

#ifdef __cplusplus
extern "C" {
#endif

// Pointer-bearing collision state does not fit the original scratchpad tail.
Field_CollisionSampleScratch* Field_CollisionWorkspace(void);

#ifdef __cplusplus
}
#endif
