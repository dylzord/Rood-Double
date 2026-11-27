#include "Field/CollisionWorkspace.h"

#include "Field/Collision.h"

// The native movingActor pointer expands the 0x1F8003BC collision workspace
// past the PS1 scratchpad's 0x400 boundary. Keep every consumer on one aligned,
// correctly sized record rather than overwriting adjacent engine state.
static Field_CollisionSampleScratch collision_workspace;

Field_CollisionSampleScratch* Field_CollisionWorkspace(void) {
  return &collision_workspace;
}
