#include "Actors/PlayerAnimation.h"

#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <utility>
#include <vector>

#include "Actors/PoseEdits.h"
#include "Content/DataStore.hpp"
#include "Content/PlayerAnimations.hpp"
#include "Core/Diagnostics.h"

extern "C" {
#include "Actors/ActorRecord.h"
#include "Actors/Animation.h"
#include "Actors/Ashley.h"
#include "Battle/ActionAnimation.h"
#include "Battle/ActionFlow.h"
#include "Field/GameMode.h"
#include "Field/Interactions.h"
}

namespace {
using VS::Content::PlayerAnimations;
const VS::Content::DataStore* store = nullptr;
std::unique_ptr<PlayerAnimations> library;
struct GeneratedClip {
  unsigned model;
  const VS::Content::PlayerAnimation* clip;
};
std::map<intptr_t, GeneratedClip> generated;
struct BuffPose {
  unsigned model;
  Actors_AnimationPose pose;
};
std::map<const Actors_ActorRecord*, BuffPose> buffPoses;
bool Female(unsigned model) {
  return model == 3 || model == 5 || model == 10 || model == 11;
}
bool BeneficialAction(const Actors_ActorRecord& actor) {
  if (Field_controlMode != 2 || Battle_actionFlowMode < 4 ||
      Battle_actionFlowMode > 10 || !Battle_actionState)
    return false;
  const auto& action =
      Battle_actionState->queue[Battle_actionState->queueIndex & 3];
  for (unsigned index = 0;
       index < std::size(action.targets) && index < action.targetCount;
       ++index) {
    const auto& hit = action.targets[index];
    if (!hit.targetsPosition && hit.target.targetActor == actor.instance.slot &&
        hit.target.impactKind == 5)
      return true;
  }
  return false;
}
struct SpecialBank {
  std::vector<std::uint8_t> bytes;
  unsigned category = 0, variant = 0;
  std::map<std::pair<unsigned, unsigned>, const VS::Content::PlayerAnimation*>
      clips;
};
std::map<const void*, SpecialBank> special;
struct SharedContainer {
  std::vector<std::uint8_t> bytes;
  std::map<std::pair<unsigned, unsigned>, const VS::Content::PlayerAnimation*>
      clips;
};
std::array<SharedContainer, 3> containers;
std::set<std::pair<unsigned, int>> reported;
const Actors_ActorRecord* playerPreview = nullptr;
const Actors_ActorRecord* initialMeleeActor = nullptr;
PlayerAnimations& Library() {
  if (store != VS::Content::DataStore::Get()) {
    // DataStore is replaced at boot or by an isolated test, never while a
    // live game is ticking. Clip addresses remain stable for the whole game.
    library = std::make_unique<PlayerAnimations>();
    generated.clear();
    buffPoses.clear();
    special.clear();
    containers = {};
    reported.clear();
    store = VS::Content::DataStore::Get();
  }
  return *library;
}
intptr_t Bind(const VS::Content::PlayerAnimation* clip, unsigned model,
              u_short** header) {
  if (!clip) return 0;
  const auto* bank = clip->sequence.bytes.data() + 8;
  const auto address = reinterpret_cast<intptr_t>(bank);
  if (!generated.contains(address))
    Actors_RecordPoseEditBank(bank, clip->sequence.bytes.data(),
                              unsigned(clip->sequence.bytes.size()));
  generated[address] = {model, clip};
  *header = reinterpret_cast<u_short*>(const_cast<std::uint8_t*>(bank + 8));
  Actors_lastResolvedSequenceIndex = 0;
  return address;
}
}  // namespace

int Actors_UsesPlayableAnimations(const Actors_ActorRecord* actor) {
  if (!actor || !actor->instance.model || !VS::Content::DataStore::Get() ||
      !VS::Content::HasPlayerAnimationProfile(actor->modelId) ||
      actor->modelId == 0)
    return 0;
  if (actor->instance.slot == 0) return 1;
  const auto* player = Actors_actorRecords[0];
  return actor->instance.slot == 1 && actor == playerPreview && player &&
         player->modelId == actor->modelId &&
         Actors_GetAshleyModelOverride() == actor->modelId;
}
void Actors_RegisterPlayablePreview(Actors_ActorRecord* actor, int sourceSlot) {
  playerPreview = sourceSlot == 0 ? actor : nullptr;
}
void Actors_PreservePlayableBuffPose(Actors_ActorRecord* actor) {
  if (!actor || !Actors_UsesPlayableAnimations(actor) ||
      !Female(actor->modelId) || !BeneficialAction(*actor)) {
    buffPoses.erase(actor);
    return;
  }
  try {
    auto& animations = Library();
    const auto count = actor->instance.boneCount;
    if (count != VS::Content::PlayerBoneChannels(actor->modelId).size()) return;
    const unsigned slot = actor->animationId < 100 ? actor->animationId
                                                   : actor->animationId - 100;
    const auto bound = generated.find(actor->animationHeader);
    const bool femaleMotion = bound != generated.end() &&
                              bound->second.model == actor->modelId &&
                              Female(bound->second.clip->donor);
    // Retain the actual female casting/reaction pose across release, common
    // idle and Ashley-only shared follow-ups. Animation clocks, events and
    // effect completion still advance on the underlying actor.pose.
    if (femaleMotion &&
        ((slot >= 85 && slot <= 89) || slot == 91 ||
         (actor->animationId >= 220 && actor->animationId < 254))) {
      buffPoses[actor] = {actor->modelId, actor->blendPose};
      return;
    }
    auto held = buffPoses.find(actor);
    if (held == buffPoses.end() || held->second.model != actor->modelId) {
      // A shared effect can have no female bank at all. Use the model's native
      // casting hold rather than introducing Ashley's crouched recovery pose.
      const auto* clip =
          animations.Find(actor->modelId, actor->sequenceModelId, 87);
      if (!clip) return;
      const auto pose = VS::Content::Models::Sample(clip->sequence, 0, 0);
      BuffPose fallback{actor->modelId, actor->blendPose};
      const auto key = [](VS::Content::Models::Vec3 v, float scale) {
        return SVECTOR{static_cast<std::int16_t>(std::lround(v.x * scale)),
                       static_cast<std::int16_t>(std::lround(v.y * scale)),
                       static_cast<std::int16_t>(std::lround(v.z * scale)), 0};
      };
      for (unsigned bone = 0; bone < count; ++bone) {
        fallback.pose.boneKeys[bone] = key(pose.rotations[bone], 1);
        fallback.pose.scaleKeys[bone] = key(pose.scales[bone], 64);
      }
      fallback.pose.boneKeys[41] = key(pose.translation, 2);
      held = buffPoses.insert_or_assign(actor, std::move(fallback)).first;
    }
    const auto copyAxes = [](SVECTOR& to, const SVECTOR& from) {
      to.vx = from.vx;
      to.vy = from.vy;
      to.vz = from.vz;
    };
    for (unsigned bone = 0; bone < count; ++bone) {
      copyAxes(actor->blendPose.boneKeys[bone],
               held->second.pose.boneKeys[bone]);
      copyAxes(actor->blendPose.scaleKeys[bone],
               held->second.pose.scaleKeys[bone]);
    }
    copyAxes(actor->blendPose.boneKeys[41], held->second.pose.boneKeys[41]);
  } catch (const std::exception& error) {
    buffPoses.erase(actor);
    Core_Errorf("player-model", "Beneficial pose failed: %s", error.what());
  }
}
int Actors_BlendPlayableActorPose(Actors_ActorRecord* actor, int frame,
                                  int frames) {
  if (!Actors_UsesPlayableAnimations(actor) || frames <= 0 || frame < 0 ||
      frame >= frames ||
      (actor->modelId != 3 && actor->modelId != 5 && actor->modelId != 10 &&
       actor->modelId != 11))
    return 0;
  const auto count = actor->instance.boneCount;
  if (count != VS::Content::PlayerBoneChannels(actor->modelId).size()) return 0;
  const auto unpack = [count](const Actors_AnimationPose& native) {
    VS::Content::Models::Pose pose;
    for (unsigned bone = 0; bone < count; ++bone) {
      const auto r = native.boneKeys[bone];
      pose.rotations.push_back({static_cast<float>(r.vx),
                                static_cast<float>(r.vy),
                                static_cast<float>(r.vz)});
      const auto s = native.scaleKeys[bone];
      pose.scales.push_back({s.vx / 4096.0f, s.vy / 4096.0f, s.vz / 4096.0f});
    }
    const auto t = native.boneKeys[41];
    pose.translation = {t.vx / 2.0f, t.vy / 2.0f, t.vz / 2.0f};
    return pose;
  };
  try {
    const auto pose = Library().Blend(actor->modelId, unpack(actor->blendPose),
                                      unpack(actor->pose),
                                      static_cast<float>(frame) / frames);
    const auto pack = [](VS::Content::Models::Vec3 v, float scale) {
      return SVECTOR{static_cast<std::int16_t>(std::lround(v.x * scale)),
                     static_cast<std::int16_t>(std::lround(v.y * scale)),
                     static_cast<std::int16_t>(std::lround(v.z * scale)), 0};
    };
    for (unsigned bone = 0; bone < count; ++bone) {
      const auto rotation = pack(pose.rotations[bone], 1);
      actor->blendPose.boneKeys[bone].vx = rotation.vx;
      actor->blendPose.boneKeys[bone].vy = rotation.vy;
      actor->blendPose.boneKeys[bone].vz = rotation.vz;
      const auto scale = pack(pose.scales[bone], 4096);
      actor->blendPose.scaleKeys[bone].vx = scale.vx;
      actor->blendPose.scaleKeys[bone].vy = scale.vy;
      actor->blendPose.scaleKeys[bone].vz = scale.vz;
    }
    const auto translation = pack(pose.translation, 2);
    actor->blendPose.boneKeys[41].vx = translation.vx;
    actor->blendPose.boneKeys[41].vy = translation.vy;
    actor->blendPose.boneKeys[41].vz = translation.vz;
    return 1;
  } catch (const std::exception& error) {
    Core_Errorf("player-model", "Pose blend failed: %s", error.what());
    return 0;
  }
}
void Actors_PlayMeleeAttackMotion(int actorSlot, int animation,
                                  int blendFrames) {
  const auto* previous = initialMeleeActor;
  initialMeleeActor = Actors_actorRecords[actorSlot];
  Actors_PlayActorAnimation(actorSlot, animation, 0, blendFrames);
  initialMeleeActor = previous;
}
intptr_t Actors_FindPlayableAnimationHeader(Actors_ActorRecord* actor, int id,
                                            u_short** header) {
  if (!Actors_UsesPlayableAnimations(actor) || id <= 0 || id > 255) return 0;
  try {
    auto& animations = Library();
    if (id < 220) {
      const unsigned category =
          actor->sequenceModelId ? actor->sequenceModelId : 10;
      const auto* clip = animations.Find(actor->modelId, category, id,
                                         actor == initialMeleeActor);
      return Bind(clip, actor->modelId, header);
    }
    if (id < 254) {
      const unsigned bank = Actors_sharedSequenceBankIndex;
      if (bank >= 3 || containers[bank].bytes.empty()) return 0;
      // Each loaded spell/effect container has model-specific banks. Read
      // Ashley's reference bank from that container, never reinterpret a
      // 24-bone header with the replacement model's stride.
      auto& container = containers[bank];
      const auto key = std::pair{unsigned(actor->modelId), unsigned(id - 220)};
      auto it = container.clips.find(key);
      if (it == container.clips.end())
        it = container.clips
                 .emplace(key, animations.FromSharedContainer(
                                   actor->modelId, container.bytes, id - 220))
                 .first;
      return Bind(it->second, actor->modelId, header);
    }
    auto it = special.find(actor->sharedSequences[3]);
    if (it == special.end()) return 0;
    const unsigned slot =
        id == 255
            ? static_cast<unsigned char>(Battle_specialActionPitch)
            : (actor->sequenceModelId ? (actor->sequenceModelId - 1) * 3 + 31
                                      : 0);
    auto& bank = it->second;
    const auto key = std::pair{unsigned(actor->modelId), slot};
    auto found = bank.clips.find(key);
    if (found == bank.clips.end())
      found = bank.clips
                  .emplace(key, animations.FromSpecialBank(
                                    actor->modelId, bank.category, bank.variant,
                                    bank.bytes, slot))
                  .first;
    return Bind(found->second, actor->modelId, header);
  } catch (const std::exception& e) {
    if (reported.emplace(actor->modelId, id).second)
      Core_Errorf("player-animation", "model=%u animation=%d: %s",
                  unsigned(actor->modelId), id, e.what());
    return 0;
  }
}
void Actors_RecordPlayableSharedContainer(unsigned bank, const void* data,
                                          unsigned size) {
  if (!VS::Content::DataStore::Get() || bank >= 3 || !data ||
      size > 1024 * 1024)
    return;
  Library();
  const auto* bytes = static_cast<const std::uint8_t*>(data);
  containers[bank] = {{bytes, bytes + size}, {}};
}
intptr_t Actors_FindBoundPlayableAnimation(Actors_ActorRecord* actor,
                                           u_short** header) {
  if (!actor) return 0;
  const auto it = generated.find(actor->animationHeader);
  if (it == generated.end() || it->second.model != actor->modelId) return 0;
  auto* bank = reinterpret_cast<std::uint8_t*>(actor->animationHeader);
  *header = reinterpret_cast<u_short*>(bank + 8);
  Actors_lastResolvedSequenceIndex = 0;
  return actor->animationHeader;
}
void Actors_RecordPlayableSpecialBank(Actors_ActorRecord* actor,
                                      const void* payload, unsigned size,
                                      unsigned slots, unsigned category,
                                      unsigned variant) {
  if (!Actors_UsesPlayableAnimations(actor) || size > 1024 * 1024 || size < 8)
    return;
  Library();
  auto& bank = special[actor->sharedSequences[3]];
  bank = {{}, category, variant, {}};
  auto& envelope = bank.bytes;
  envelope.assign(std::size_t(size) + 8, 0);
  envelope[0] = std::uint8_t(slots);
  envelope[1] = std::uint8_t(slots >> 8);
  envelope[2] = 24;
  std::memcpy(envelope.data() + 4, &size, 4);
  std::memcpy(envelope.data() + 8, payload, size);
}
int Actors_PlayerProfileBone(int model, int tag, int kind) {
  if (!VS::Content::HasPlayerAnimationProfile(model)) return -4;
  int channel = -1;
  if (kind == 0) {
    if (tag == 0xF0)
      channel = 22;
    else if (tag == 0xF1)
      channel = 23;
    else if (tag == 1)
      channel = 10;
    else if (tag == 2)
      channel = 13;
    else if (tag == 3)
      channel = 14;
    else if (tag == 4)
      channel = 6;
    else if (tag == 6)
      channel = 1;
  } else if ((kind == 1 || kind == 2) && tag >= 0 && tag < 6) {
    constexpr int limbs[] = {13, 14, 10, 1, 6, 0};
    channel = limbs[tag];
  } else if (kind == 3) {
    if (tag == 1) channel = 1;
    if (tag == 2) channel = 5;
  }
  return channel < 0 ? -4 : VS::Content::PlayerBoneForChannel(model, channel);
}
