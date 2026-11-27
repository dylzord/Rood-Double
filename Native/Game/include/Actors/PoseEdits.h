#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct Actors_ActorRecord;
struct Actors_AnimationPose;

// Register immutable source identity when a bank is loaded, before native
// header/pointer adaptation. Copies keep that identity when buffers move.
void Actors_RecordPoseEditBank(const void* bank, const void* envelope,
                               unsigned size);
void Actors_CopyPoseEditBank(const void* destination, const void* source);
const struct Actors_AnimationPose* Actors_EditedPose(
    const struct Actors_ActorRecord* actor);
void Actors_ResetPoseEdits(void);

#ifdef __cplusplus
}
#endif
