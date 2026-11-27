#pragma once

#include <array>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "Content/ActorModels.hpp"

namespace VS::Content {
namespace AnimationEdits {
class Library;
struct CategorySnapshot;
}  // namespace AnimationEdits

// Anatomical channel IDs use Ashley's 24-bone rig. -1 preserves a model's
// own hair, cape or dress channel instead of assigning an unrelated limb.
std::span<const int> PlayerBoneChannels(unsigned model);
bool HasPlayerAnimationProfile(unsigned model);
int PlayerBoneForChannel(unsigned model, int channel);

struct AnimationEvent {
  unsigned frame = 0;
  std::vector<std::uint8_t> command;
  bool operator==(const AnimationEvent&) const = default;
};
std::vector<AnimationEvent> ReadAnimationEvents(
    const Models::Sequence& sequence, unsigned clip);

struct PlayerAnimation {
  Models::Sequence sequence;  // one physical clip; compact native bank at +8
  unsigned donor = 0;
  std::string donorPath;
  bool filled = false;
  unsigned donorSlot = ~0u;
  bool mirrored = false;  // motion reflected to retain the target's weapon hand
};

// Builds derived data from the user's extracted assets; never modifies the
// disc cache. Stable allocations keep old clips alive across bank switches.
class PlayerAnimations {
 public:
  explicit PlayerAnimations(const AnimationEdits::Library* edits = nullptr);
  ~PlayerAnimations();
  PlayerAnimations(const PlayerAnimations&) = delete;
  PlayerAnimations& operator=(const PlayerAnimations&) = delete;
  const PlayerAnimation* Find(unsigned model, unsigned category,
                              unsigned animation, bool initialAttack = false);
  const PlayerAnimation* FromAshleyBank(unsigned model,
                                        std::span<const std::uint8_t> envelope,
                                        unsigned slot);
  // alignImpact keeps the reference timeline while placing the borrowed
  // motion's contact pose on its hit event.
  const PlayerAnimation* FromBank(unsigned model, unsigned donor,
                                  const Models::Sequence& source,
                                  const Models::Sequence& reference,
                                  unsigned slot, unsigned sourceSlot = ~0u,
                                  bool alignImpact = false);
  const PlayerAnimation* FromSpecialBank(
      unsigned model, unsigned category, unsigned variant,
      std::span<const std::uint8_t> reference, unsigned pitch);
  const PlayerAnimation* FromSharedContainer(
      unsigned model, std::span<const std::uint8_t> container, unsigned slot);
  Models::Sequence ViewerBank(unsigned model, unsigned category,
                              bool initialAttack = true);
  Models::Sequence ViewerShared(unsigned model,
                                std::span<const std::uint8_t> container);
  Models::Sequence ViewerSpecial(unsigned model, unsigned category,
                                 unsigned variant);
  Models::Sequence ViewerFollowups(unsigned model, unsigned category);
  AnimationEdits::CategorySnapshot CopyCategory(unsigned model, unsigned source,
                                                unsigned destination);
  // Model-space orientation blending for transitions between native and
  // opposite-handed poses; preserves local scale and root translation tracks.
  Models::Pose Blend(unsigned model, const Models::Pose& from,
                     const Models::Pose& to, float weight);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace VS::Content
