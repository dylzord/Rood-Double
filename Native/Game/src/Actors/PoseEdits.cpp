#include "Actors/PoseEdits.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

#include "Content/AnimationEdits.hpp"
#include "Content/DataStore.hpp"
#include "Core/Diagnostics.h"
#include "Legacy/Psx.h"

extern "C" {
#include "Actors/ActorRecord.h"
#include "Actors/Animation.h"
}

namespace {
namespace Edits = VS::Content::AnimationEdits;
const VS::Content::DataStore* store = nullptr;
const Edits::Library* library = nullptr;
std::map<const void*, std::vector<Edits::Target>> banks;
const Edits::Library* Library() {
  if (!VS::Content::DataStore::Get()) return nullptr;
  if (store != VS::Content::DataStore::Get() || !library) {
    banks.clear();
    library = &Edits::Saved();
    store = VS::Content::DataStore::Get();
    for (const auto& warning : library->Warnings())
      Core_Errorf("animation-edits", "%s", warning.c_str());
  }
  return library;
}
std::int16_t Axis(float value) {
  return static_cast<std::int16_t>(
      std::lround(std::clamp(value, -32768.0f, 32767.0f)));
}
std::int16_t Angle(float value) {
  // Native pose angles are doubled PS1 turns, with valid signed wrapping.
  return static_cast<std::int16_t>(std::lround(std::remainder(value, 8192.0f)));
}
}  // namespace

void Actors_ResetPoseEdits() {
  banks.clear();
  store = nullptr;
  library = nullptr;
}
void Actors_RecordPoseEditBank(const void* bank, const void* envelope,
                               unsigned size) {
  try {
    const auto* edits = Library();
    if (!edits || !edits->HasPoseEdits() || !bank || !envelope || size < 16 ||
        size > 2 * 1024 * 1024)
      return;
    banks.erase(bank);
    const auto sequence = VS::Content::Models::ParseSequence(
        {static_cast<const std::uint8_t*>(envelope), size});
    std::vector<Edits::Target> targets;
    for (unsigned clip = 0; clip < sequence.clips.size(); ++clip)
      targets.push_back(Edits::ClipTarget(0, sequence, clip));
    banks.emplace(bank, std::move(targets));
  } catch (const std::exception& e) {
    Core_Errorf("animation-edits", "Bank ignored: %s", e.what());
  }
}
void Actors_CopyPoseEditBank(const void* destination, const void* source) {
  if (const auto it = banks.find(source); it != banks.end())
    banks.insert_or_assign(destination, it->second);
  else
    banks.erase(destination);
}
const Actors_AnimationPose* Actors_EditedPose(const Actors_ActorRecord* actor) {
  if (!actor) return nullptr;
  try {
    const auto* edits = Library();
    if (!edits || !edits->HasPoseEdits() || !actor->instance.boneCount ||
        actor->instance.boneCount > 41)
      return &actor->blendPose;
    const Edits::Target model{actor->modelId, actor->instance.boneCount, 1, 0,
                              0};
    const auto* modelState = edits->Find(model);
    const Edits::State* clipState = nullptr;
    const auto bank =
        banks.find(reinterpret_cast<const void*>(actor->animationHeader));
    if (bank != banks.end() && actor->animationSet < bank->second.size()) {
      auto target = bank->second[actor->animationSet];
      target.model = actor->modelId;
      if (target.bones == model.bones) clipState = edits->Find(target);
    }
    if (!modelState && !clipState) return &actor->blendPose;
    VS::Content::Models::Pose pose;
    for (unsigned bone = 0; bone < model.bones; ++bone) {
      const auto& r = actor->blendPose.boneKeys[bone];
      const auto& s = actor->blendPose.scaleKeys[bone];
      pose.rotations.push_back({static_cast<float>(r.vx),
                                static_cast<float>(r.vy),
                                static_cast<float>(r.vz)});
      pose.scales.push_back({s.vx / 4096.0f, s.vy / 4096.0f, s.vz / 4096.0f});
    }
    const auto& root = actor->blendPose.boneKeys[41];
    pose.translation = {root.vx * 0.5f, root.vy * 0.5f, root.vz * 0.5f};
    if (modelState) Edits::Apply(*modelState, 0, &pose);
    if (clipState)
      Edits::Apply(*clipState,
                   unsigned(std::max(0, static_cast<int>(actor->pose.frame))),
                   &pose);
    // A render-only copy prevents corrections accumulating on held frames or
    // entering the animation blender, event interpreter and save snapshots.
    static thread_local Actors_AnimationPose visual;
    visual = actor->blendPose;
    for (unsigned bone = 0; bone < model.bones; ++bone) {
      const auto r = pose.rotations[bone], s = pose.scales[bone];
      visual.boneKeys[bone].vx = Angle(r.x);
      visual.boneKeys[bone].vy = Angle(r.y);
      visual.boneKeys[bone].vz = Angle(r.z);
      visual.scaleKeys[bone].vx = Axis(s.x * 4096);
      visual.scaleKeys[bone].vy = Axis(s.y * 4096);
      visual.scaleKeys[bone].vz = Axis(s.z * 4096);
    }
    visual.boneKeys[41].vx = Axis(pose.translation.x * 2);
    visual.boneKeys[41].vy = Axis(pose.translation.y * 2);
    visual.boneKeys[41].vz = Axis(pose.translation.z * 2);
    return &visual;
  } catch (const std::exception& e) {
    Core_Errorf("animation-edits", "Pose ignored: %s", e.what());
    return &actor->blendPose;
  }
}
