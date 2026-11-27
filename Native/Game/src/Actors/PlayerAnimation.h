#pragma once
#include "Legacy/Psx.h"
typedef struct Actors_ActorRecord Actors_ActorRecord;
#ifdef __cplusplus
extern "C" {
#endif
intptr_t Actors_FindPlayableAnimationHeader(Actors_ActorRecord* actor, int id,
                                            u_short** header);
intptr_t Actors_FindBoundPlayableAnimation(Actors_ActorRecord* actor,
                                           u_short** header);
void Actors_RecordPlayableSpecialBank(Actors_ActorRecord* actor,
                                      const void* payload, unsigned size,
                                      unsigned slots, unsigned category,
                                      unsigned variant);
void Actors_RecordPlayableSharedContainer(unsigned bank, const void* data,
                                          unsigned size);
int Actors_PlayerProfileBone(int model, int tag, int kind);
int Actors_UsesPlayableAnimations(const Actors_ActorRecord* actor);
int Actors_BlendPlayableActorPose(Actors_ActorRecord* actor, int frame,
                                  int frames);
void Actors_RegisterPlayablePreview(Actors_ActorRecord* actor, int sourceSlot);
void Actors_PreservePlayableBuffPose(Actors_ActorRecord* actor);
void Actors_PlayMeleeAttackMotion(int actorSlot, int animation,
                                  int blendFrames);
#ifdef __cplusplus
}
#endif
