#pragma once

#include <compare>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "Content/ActorModels.hpp"
#include "Content/PlayerAnimations.hpp"

namespace VS::Content::AnimationEdits {

// Corrections are in model-local Euler degrees, scale multipliers and model
// units. They never alter sequence events, durations or gameplay root motion.
struct Adjustment {
  Models::Vec3 rotation, scale{1, 1, 1}, translation;
};
struct Track {
  Adjustment constant;
  std::map<unsigned, Adjustment> keys;
};
struct State {
  std::map<unsigned, Track> bones;
  Track root;
};
struct Target {
  unsigned model = 0, bones = 0, frames = 1, clip = 0;
  std::uint64_t bank = 0;  // zero denotes a correction for every model pose
  auto operator<=>(const Target&) const = default;
  std::string Filename() const;
};

Target ModelTarget(const Models::Model& model);
Target ClipTarget(unsigned model, const Models::Sequence& sequence,
                  unsigned clip);
Adjustment Sample(const Track& track, unsigned frame,
                  bool constantOnly = false);
void SetKey(Track* track, unsigned frame, unsigned frames,
            const Adjustment& adjustment);
void Apply(const State& state, unsigned frame, Models::Pose* pose);
void Validate(const Target& target, const State& state);

struct CategorySnapshot {
  unsigned model = 0, bones = 0, source = 0, destination = 0;
  std::uint64_t revision = 0;
  bool enabled = true;
  // Equipped action IDs; 1000..1011 denote the four special banks' pitches.
  std::map<std::pair<unsigned, bool>, PlayerAnimation> clips;
};
std::string CategoryName(unsigned category);
void ValidateCategory(const CategorySnapshot& snapshot);

// One session keeps unsaved edits and undo history when changing clips/models.
// Runtime uses the same format, loaded once; there is no per-frame file I/O.
class Library {
 public:
  explicit Library(std::filesystem::path directory);
  const State* Find(const Target& target) const;
  void Apply(const Target& target, unsigned frame, Models::Pose* pose) const;
  const std::filesystem::path& Directory() const { return directory_; }
  const std::vector<std::string>& Warnings() const { return warnings_; }
  bool Empty() const { return entries_.empty() && categories_.empty(); }
  bool HasPoseEdits() const { return !entries_.empty(); }
  const CategorySnapshot* Category(unsigned model, unsigned category) const;

 protected:
  struct Entry {
    State state;
    std::string saved;
    std::vector<State> undo, redo;
  };
  std::filesystem::path directory_;
  std::map<Target, Entry> entries_;
  std::vector<std::string> warnings_;
  struct CategoryEntry {
    std::shared_ptr<const CategorySnapshot> state, saved;
    std::vector<std::shared_ptr<const CategorySnapshot>> undo, redo;
  };
  std::map<std::pair<unsigned, unsigned>, CategoryEntry> categories_;
};

class Workspace : public Library {
 public:
  using Library::Library;
  State Get(const Target& target) const;
  void Change(const Target& target, State state);
  bool Undo(const Target& target);
  bool Redo(const Target& target);
  bool Dirty() const;
  bool Dirty(const Target& target) const;
  unsigned Save();
  void ChangeCategory(CategorySnapshot snapshot);
  bool ResetCategory(unsigned model, unsigned category);
  bool UndoCategory(unsigned model, unsigned category);
  bool RedoCategory(unsigned model, unsigned category);
};

std::filesystem::path DefaultDirectory();
// Used by the viewer's isolated smoke tests / custom edit directory.
void SetDirectory(const std::filesystem::path& directory);
const Library& Saved();
void ReloadSaved();
void SavePose(const std::filesystem::path& path, unsigned model,
              const Models::Pose& pose);
Models::Pose LoadPose(const std::filesystem::path& path, unsigned model,
                      unsigned bones);

}  // namespace VS::Content::AnimationEdits
