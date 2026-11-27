#include "Content/AnimationEdits.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <format>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

#include "Content/DataStore.hpp"
#include "nlohmann/json.hpp"

namespace VS::Content::AnimationEdits {
namespace {
using Json = nlohmann::json;
using Models::Vec3;
std::filesystem::path customDirectory;
std::unique_ptr<Library> savedLibrary;

Json Vector(Vec3 v) { return Json::array({v.x, v.y, v.z}); }
Vec3 ReadVector(const Json& value) {
  if (!value.is_array() || value.size() != 3)
    throw std::runtime_error("Expected three numeric axes");
  Vec3 result{value.at(0).get<float>(), value.at(1).get<float>(),
              value.at(2).get<float>()};
  return result;
}
Json Encode(const Adjustment& a) {
  return {{"rotation", Vector(a.rotation)},
          {"scale", Vector(a.scale)},
          {"translation", Vector(a.translation)}};
}
Adjustment Decode(const Json& j) {
  return {ReadVector(j.at("rotation")), ReadVector(j.at("scale")),
          ReadVector(j.at("translation"))};
}
Json Encode(const Track& track) {
  Json keys = Json::array();
  for (const auto& [frame, value] : track.keys)
    keys.push_back({{"frame", frame}, {"value", Encode(value)}});
  return {{"constant", Encode(track.constant)}, {"keys", keys}};
}
Track DecodeTrack(const Json& j) {
  Track result;
  result.constant = Decode(j.at("constant"));
  const auto& keys = j.at("keys");
  if (!keys.is_array() || keys.size() > 32768)
    throw std::runtime_error("Invalid animation key count");
  for (const auto& k : keys) {
    if (!k.at("frame").is_number_unsigned())
      throw std::runtime_error("Invalid key frame");
    if (!result.keys
             .emplace(k.at("frame").get<unsigned>(), Decode(k.at("value")))
             .second)
      throw std::runtime_error("Duplicate animation key frame");
  }
  return result;
}
Json Encode(const Target& target, const State& state) {
  Json bones = Json::array();
  for (const auto& [bone, track] : state.bones)
    bones.push_back({{"bone", bone}, {"track", Encode(track)}});
  return {
      {"version", 1},          {"model", target.model},
      {"bones", target.bones}, {"frames", target.frames},
      {"clip", target.clip},   {"bank", std::format("{:016X}", target.bank)},
      {"boneTracks", bones},   {"root", Encode(state.root)}};
}
std::pair<Target, State> DecodeFile(const Json& j) {
  if (j.at("version") != 1)
    throw std::runtime_error("Unsupported animation edit version");
  Target target;
  const auto number = [&](const char* name) {
    if (!j.at(name).is_number_unsigned())
      throw std::runtime_error("Invalid animation target number");
    return j.at(name).get<unsigned>();
  };
  target.model = number("model");
  target.bones = number("bones");
  target.frames = number("frames");
  target.clip = number("clip");
  const auto hash = j.at("bank").get<std::string>();
  if (hash.size() != 16 ||
      hash.find_first_not_of("0123456789ABCDEF") != std::string::npos)
    throw std::runtime_error("Invalid animation bank fingerprint");
  target.bank = std::stoull(hash, nullptr, 16);
  State state;
  const auto& bones = j.at("boneTracks");
  if (!bones.is_array() || bones.size() > 41)
    throw std::runtime_error("Invalid bone track count");
  for (const auto& bone : bones) {
    if (!bone.at("bone").is_number_unsigned())
      throw std::runtime_error("Invalid bone index");
    if (!state.bones
             .emplace(bone.at("bone").get<unsigned>(),
                      DecodeTrack(bone.at("track")))
             .second)
      throw std::runtime_error("Duplicate bone track");
  }
  state.root = DecodeTrack(j.at("root"));
  Validate(target, state);
  return {target, std::move(state)};
}
bool FiniteRange(Vec3 v, float low, float high) {
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) &&
         v.x >= low && v.y >= low && v.z >= low && v.x <= high && v.y <= high &&
         v.z <= high;
}
void ValidateTrack(const Track& track, unsigned frames, bool root) {
  const auto check = [root](const Adjustment& a) {
    if (!FiniteRange(a.rotation, -3600, 3600) ||
        !FiniteRange(a.scale, 0.01f, 4) ||
        !FiniteRange(a.translation, -4000, 4000) ||
        (root && (a.rotation.x || a.rotation.y || a.rotation.z ||
                  a.scale.x != 1 || a.scale.y != 1 || a.scale.z != 1)) ||
        (!root && (a.translation.x || a.translation.y || a.translation.z)))
      throw std::runtime_error("Invalid pose correction: check axis ranges");
  };
  check(track.constant);
  if (track.keys.size() > frames)
    throw std::runtime_error("Too many animation keys");
  for (const auto& [frame, a] : track.keys) {
    if (frame >= frames) throw std::runtime_error("Key exceeds clip duration");
    check(a);
  }
}
Adjustment Combine(const Adjustment& a, const Adjustment& b) {
  return {a.rotation + b.rotation,
          {a.scale.x * b.scale.x, a.scale.y * b.scale.y, a.scale.z * b.scale.z},
          a.translation + b.translation};
}
Vec3 Lerp(Vec3 a, Vec3 b, float t) { return a * (1 - t) + b * t; }
Vec3 AngleLerp(Vec3 a, Vec3 b, float t) {
  return {a.x + std::remainder(b.x - a.x, 360.0f) * t,
          a.y + std::remainder(b.y - a.y, 360.0f) * t,
          a.z + std::remainder(b.z - a.z, 360.0f) * t};
}
void WriteAtomic(const std::filesystem::path& path, const std::string& data) {
#ifdef _WIN32
  static std::atomic_uint serial = 0;
  auto temporary = path;
  temporary += std::format(".{}.{}.tmp", GetCurrentProcessId(), ++serial);
  const auto file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr,
                                CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE)
    throw std::runtime_error("Cannot create animation edit file");
  DWORD written = 0;
  const bool ok =
      WriteFile(file, data.data(), DWORD(data.size()), &written, nullptr) &&
      written == data.size() && FlushFileBuffers(file);
  const bool closed = CloseHandle(file) != 0;
  if (!ok || !closed ||
      !MoveFileExW(temporary.c_str(), path.c_str(),
                   MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    DeleteFileW(temporary.c_str());
    throw std::runtime_error("Cannot save animation edits; previous file kept");
  }
#else
  (void)path;
  (void)data;
  throw std::runtime_error("The animation editor requires the desktop build");
#endif
}
std::string CategoryFilename(unsigned model, unsigned category) {
  return std::format("category-{:02X}-{}.vsanim", model, category);
}
Json EncodeCategory(const CategorySnapshot& snapshot) {
  Json clips = Json::array();
  for (const auto& [key, clip] : snapshot.clips)
    clips.push_back({{"action", key.first},
                     {"opening", key.second},
                     {"data", Json::binary(clip.sequence.bytes)},
                     {"donor", clip.donor},
                     {"path", clip.donorPath},
                     {"slot", clip.donorSlot},
                     {"mirrored", clip.mirrored}});
  return {{"format", "vagrant-story-category"},
          {"version", 1},
          {"model", snapshot.model},
          {"bones", snapshot.bones},
          {"source", snapshot.source},
          {"destination", snapshot.destination},
          {"revision", snapshot.revision},
          {"enabled", snapshot.enabled},
          {"clips", clips}};
}
CategorySnapshot DecodeCategory(const Json& j) {
  if (j.at("format") != "vagrant-story-category" || j.at("version") != 1)
    throw std::runtime_error("Unsupported category copy format");
  const auto number = [&](const char* name) {
    if (!j.at(name).is_number_unsigned())
      throw std::runtime_error("Invalid category number");
    return j.at(name).get<unsigned>();
  };
  CategorySnapshot snapshot;
  snapshot.model = number("model");
  snapshot.bones = number("bones");
  snapshot.source = number("source");
  snapshot.destination = number("destination");
  if (!j.at("revision").is_number_unsigned() || !j.at("enabled").is_boolean())
    throw std::runtime_error("Invalid category revision or enabled flag");
  snapshot.revision = j.at("revision").get<std::uint64_t>();
  snapshot.enabled = j.at("enabled").get<bool>();
  const auto& clips = j.at("clips");
  if (!clips.is_array() || clips.size() > 260)
    throw std::runtime_error("Invalid category clip count");
  for (const auto& c : clips) {
    if (!c.at("action").is_number_unsigned() || !c.at("opening").is_boolean() ||
        !c.at("data").is_binary() ||
        c.at("data").get_binary().size() > 128 * 1024)
      throw std::runtime_error("Invalid copied animation");
    auto sequence = Models::ParseSequence(c.at("data").get_binary());
    sequence.modelSpace = true;
    const auto key =
        std::pair{c.at("action").get<unsigned>(), c.at("opening").get<bool>()};
    PlayerAnimation clip{std::move(sequence),
                         c.at("donor").get<unsigned>(),
                         c.at("path").get<std::string>(),
                         false,
                         c.at("slot").get<unsigned>(),
                         c.at("mirrored").get<bool>()};
    if (!snapshot.clips.emplace(key, std::move(clip)).second)
      throw std::runtime_error("Duplicate copied animation action");
  }
  ValidateCategory(snapshot);
  return snapshot;
}
}  // namespace

std::string CategoryName(unsigned category) {
  constexpr std::array names{"Common",      "Dagger",     "Sword",
                             "Great sword", "Axe / mace", "Great axe",
                             "Staff",       "Heavy mace", "Polearm / spear",
                             "Crossbow",    "Unarmed"};
  if (category >= names.size())
    throw std::runtime_error("Invalid animation category");
  return names[category];
}
void ValidateCategory(const CategorySnapshot& snapshot) {
  if (!snapshot.model || !HasPlayerAnimationProfile(snapshot.model) ||
      snapshot.bones != PlayerBoneChannels(snapshot.model).size() ||
      snapshot.source < 1 || snapshot.source > 10 || snapshot.destination < 1 ||
      snapshot.destination > 10 || snapshot.clips.size() > 260 ||
      (snapshot.enabled &&
       (!snapshot.revision || snapshot.source == snapshot.destination ||
        snapshot.clips.empty())) ||
      (!snapshot.enabled && !snapshot.clips.empty()))
    throw std::runtime_error("Invalid copied animation category");
  std::size_t size = 0;
  for (const auto& [key, clip] : snapshot.clips) {
    const auto action = key.first;
    const auto& seq = clip.sequence;
    if (!((action == 19 || action == 20 || (action >= 85 && action <= 94)) ||
          (action >= 101 && action <= 219) ||
          (action >= 1000 && action <= 1011)) ||
        (key.second &&
         (action < 172 || action > 174 || snapshot.destination > 8)) ||
        seq.boneCount != snapshot.bones || seq.clips.size() != 1 ||
        !seq.modelSpace || seq.bytes.size() < 40 ||
        seq.bytes.size() > 128 * 1024 || clip.donor > 255 ||
        clip.donorPath.size() > 1024)
      throw std::runtime_error("Invalid copied animation clip");
    // Validate the complete variable-length tracks and the event script
    // before any snapshot can supply native actor pointers.
    static_cast<void>(Models::Sample(seq, 0, seq.clips[0].frames - 1));
    static_cast<void>(ReadAnimationEvents(seq, 0));
    const auto tail = seq.bytes.size() - 24;
    const auto& b = seq.bytes;
    std::uint64_t revision = 0;
    for (unsigned i = 0; i < 8; ++i)
      revision |= std::uint64_t(b[tail + 12 + i]) << (8 * i);
    if (b[tail] != 'V' || b[tail + 1] != 'S' || b[tail + 2] != 'C' ||
        b[tail + 3] != '1' || b[tail + 4] != snapshot.model ||
        b[tail + 5] != snapshot.destination ||
        (b[tail + 6] | (unsigned(b[tail + 7]) << 8)) != action ||
        b[tail + 8] != unsigned(key.second) || revision != snapshot.revision)
      throw std::runtime_error(
          "Copied animation identity differs from category metadata");
    if ((size += seq.bytes.size()) > 16 * 1024 * 1024)
      throw std::runtime_error("Copied category exceeds size limit");
  }
}

std::string Target::Filename() const {
  if (!bank) return std::format("model-{:02X}-{}-all.json", model, bones);
  return std::format("model-{:02X}-{}-{:016X}-{}.json", model, bones, bank,
                     clip);
}
Target ModelTarget(const Models::Model& model) {
  return {model.id, unsigned(model.bones.size()), 1, 0, 0};
}
Target ClipTarget(unsigned model, const Models::Sequence& seq, unsigned clip) {
  if (!seq.generatedClips.empty())
    return ClipTarget(model, seq.generatedClips.at(clip), 0);
  // Exclude the last allocation word: disc SEQs can omit up to three alignment
  // bytes which are present in the game's word-rounded copy. The envelope,
  // headers and remaining immutable tracks identify both copies identically.
  std::uint64_t hash = 14695981039346656037ull;
  if (seq.bytes.size() < 16)
    throw std::runtime_error("Missing sequence identity");
  const std::size_t declared =
      8 + std::size_t(seq.bytes[4]) + (std::size_t(seq.bytes[5]) << 8) +
      (std::size_t(seq.bytes[6]) << 16) + (std::size_t(seq.bytes[7]) << 24);
  const auto count =
      std::min(seq.bytes.size(), declared > 4 ? declared - 4 : declared);
  for (std::size_t i = 0; i < count; ++i)
    hash = (hash ^ seq.bytes[i]) * 1099511628211ull;
  if (!hash) hash = 1;
  return {model, seq.boneCount, seq.clips.at(clip).frames, clip, hash};
}
Adjustment Sample(const Track& track, unsigned frame, bool constantOnly) {
  if (constantOnly || track.keys.empty()) return track.constant;
  auto upper = track.keys.upper_bound(frame);
  Adjustment keyed;
  if (upper == track.keys.begin()) {
    keyed = upper->second;
  } else if (upper == track.keys.end()) {
    keyed = std::prev(upper)->second;
  } else {
    const auto lower = std::prev(upper);
    const float t = static_cast<float>(frame - lower->first) /
                    static_cast<float>(upper->first - lower->first);
    keyed = {AngleLerp(lower->second.rotation, upper->second.rotation, t),
             Lerp(lower->second.scale, upper->second.scale, t),
             Lerp(lower->second.translation, upper->second.translation, t)};
  }
  return Combine(track.constant, keyed);
}
void SetKey(Track* track, unsigned frame, unsigned frames,
            const Adjustment& adjustment) {
  if (!track || !frames || frame >= frames)
    throw std::runtime_error("Invalid animation key frame");
  if (track->keys.empty()) {
    track->keys.emplace(0, Adjustment{});
    track->keys.emplace(frames - 1, Adjustment{});
  }
  track->keys[frame] = adjustment;
}
void Apply(const State& state, unsigned frame, Models::Pose* pose) {
  if (!pose || pose->scales.size() != pose->rotations.size()) return;
  for (const auto& [bone, track] : state.bones) {
    if (bone >= pose->rotations.size()) continue;
    const auto a = Sample(track, frame);
    pose->rotations[bone] =
        pose->rotations[bone] + a.rotation * (8192.0f / 360);
    auto& s = pose->scales[bone];
    s = {s.x * a.scale.x, s.y * a.scale.y, s.z * a.scale.z};
  }
  pose->translation = pose->translation + Sample(state.root, frame).translation;
}
void Validate(const Target& target, const State& state) {
  if (target.model > 255 || !target.bones || target.bones > 41 ||
      !target.frames || target.frames > 32767 || target.clip > 254 ||
      (!target.bank && (target.clip || target.frames != 1)))
    throw std::runtime_error("Invalid animation edit target");
  for (const auto& [bone, track] : state.bones) {
    if (bone >= target.bones) throw std::runtime_error("Bone exceeds skeleton");
    ValidateTrack(track, target.frames, false);
  }
  ValidateTrack(state.root, target.frames, true);
}
Library::Library(std::filesystem::path directory)
    : directory_(std::move(directory)) {
  try {
    if (!std::filesystem::exists(directory_)) return;
    unsigned count = 0;
    std::uintmax_t totalBytes = 0;
    for (const auto& file : std::filesystem::directory_iterator(directory_)) {
      if (!file.is_regular_file()) continue;
      const auto name = file.path().filename().string();
      const bool category =
          name.starts_with("category-") && file.path().extension() == ".vsanim";
      if (!category &&
          !(name.starts_with("model-") && file.path().extension() == ".json"))
        continue;
      try {
        if (++count > 4096)
          throw std::runtime_error("Too many animation edit files");
        if (file.file_size() > (category ? 20u : 8u) * 1024 * 1024)
          throw std::runtime_error("Animation edit file exceeds size limit");
        totalBytes += file.file_size();
        if (totalBytes > 64 * 1024 * 1024)
          throw std::runtime_error("Animation edit library exceeds 64 MB");
        std::ifstream stream(file.path(), std::ios::binary);
        if (category) {
          std::vector<std::uint8_t> bytes(std::size_t(file.file_size()));
          stream.read(reinterpret_cast<char*>(bytes.data()),
                      std::streamsize(bytes.size()));
          if (!stream) throw std::runtime_error("Cannot read copied category");
          auto snapshot = std::make_shared<CategorySnapshot>(
              DecodeCategory(Json::from_cbor(bytes)));
          if (file.path().filename() !=
              CategoryFilename(snapshot->model, snapshot->destination))
            throw std::runtime_error(
                "Copied category filename does not match target");
          categories_.emplace(std::pair{snapshot->model, snapshot->destination},
                              CategoryEntry{snapshot, snapshot, {}, {}});
          continue;
        }
        const auto [target, state] = DecodeFile(Json::parse(stream));
        if (file.path().filename() != target.Filename())
          throw std::runtime_error(
              "Animation edit filename does not match target");
        entries_.emplace(target,
                         Entry{state, Encode(target, state).dump(), {}, {}});
      } catch (const std::exception& e) {
        warnings_.push_back(file.path().filename().string() + ": " + e.what());
        if (count > 4096 || totalBytes > 64 * 1024 * 1024) break;
      }
    }
  } catch (const std::exception& e) {
    warnings_.push_back(std::string("Cannot read animation edit directory: ") +
                        e.what());
  }
}
const State* Library::Find(const Target& target) const {
  const auto it = entries_.find(target);
  return it == entries_.end() ? nullptr : &it->second.state;
}
const CategorySnapshot* Library::Category(unsigned model,
                                          unsigned category) const {
  const auto it = categories_.find({model, category});
  return it == categories_.end() || !it->second.state->enabled
             ? nullptr
             : it->second.state.get();
}
void Library::Apply(const Target& target, unsigned frame,
                    Models::Pose* pose) const {
  if (const auto* state = Find(target))
    AnimationEdits::Apply(*state, frame, pose);
}
State Workspace::Get(const Target& target) const {
  if (const auto* state = Find(target)) return *state;
  return {};
}
void Workspace::Change(const Target& target, State state) {
  Validate(target, state);
  auto [it, inserted] = entries_.try_emplace(target);
  auto& entry = it->second;
  if (inserted) entry.saved = Encode(target, State{}).dump();
  if (Encode(target, state) == Encode(target, entry.state)) return;
  if (entry.undo.size() == 128) entry.undo.erase(entry.undo.begin());
  entry.undo.push_back(entry.state);
  entry.redo.clear();
  entry.state = std::move(state);
}
bool Workspace::Undo(const Target& target) {
  const auto it = entries_.find(target);
  if (it == entries_.end() || it->second.undo.empty()) return false;
  auto& e = it->second;
  e.redo.push_back(e.state);
  e.state = std::move(e.undo.back());
  e.undo.pop_back();
  return true;
}
bool Workspace::Redo(const Target& target) {
  const auto it = entries_.find(target);
  if (it == entries_.end() || it->second.redo.empty()) return false;
  auto& e = it->second;
  e.undo.push_back(e.state);
  e.state = std::move(e.redo.back());
  e.redo.pop_back();
  return true;
}
bool Workspace::Dirty(const Target& target) const {
  const auto it = entries_.find(target);
  return it != entries_.end() &&
         Encode(target, it->second.state).dump() != it->second.saved;
}
bool Workspace::Dirty() const {
  for (const auto& [key, entry] : categories_)
    if (entry.state != entry.saved) return true;
  return std::ranges::any_of(
      entries_, [this](const auto& pair) { return Dirty(pair.first); });
}
unsigned Workspace::Save() {
  unsigned count = 0;
  if (Dirty()) std::filesystem::create_directories(directory_);
  for (auto& [key, entry] : categories_) {
    if (entry.state == entry.saved) continue;
    ValidateCategory(*entry.state);
    const auto bytes = Json::to_cbor(EncodeCategory(*entry.state));
    if (bytes.size() > 20 * 1024 * 1024)
      throw std::runtime_error("Copied category exceeds size limit");
    WriteAtomic(
        directory_ / CategoryFilename(key.first, key.second),
        std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    entry.saved = entry.state;
    ++count;
  }
  for (auto& [target, entry] : entries_) {
    if (!Dirty(target)) continue;
    Validate(target, entry.state);
    const auto encoded = Encode(target, entry.state);
    const auto data = encoded.dump(2) + '\n';
    if (data.size() > 8 * 1024 * 1024)
      throw std::runtime_error("Animation edit exceeds 8 MB");
    WriteAtomic(directory_ / target.Filename(), data);
    entry.saved = encoded.dump();
    ++count;
  }
  return count;
}
void Workspace::ChangeCategory(CategorySnapshot snapshot) {
  ValidateCategory(snapshot);
  auto [it, inserted] =
      categories_.try_emplace({snapshot.model, snapshot.destination});
  auto& entry = it->second;
  if (inserted) {
    auto original = std::make_shared<CategorySnapshot>();
    original->model = snapshot.model;
    original->bones = snapshot.bones;
    original->source = original->destination = snapshot.destination;
    original->enabled = false;
    entry.state = entry.saved = original;
  }
  if (!entry.state->enabled && !snapshot.enabled) return;
  if (entry.undo.size() == 16) entry.undo.erase(entry.undo.begin());
  entry.undo.push_back(entry.state);
  entry.redo.clear();
  entry.state = std::make_shared<CategorySnapshot>(std::move(snapshot));
}
bool Workspace::ResetCategory(unsigned model, unsigned category) {
  const auto* current = Category(model, category);
  if (!current) return false;
  auto reset = *current;
  reset.enabled = false;
  reset.clips.clear();
  ChangeCategory(std::move(reset));
  return true;
}
bool Workspace::UndoCategory(unsigned model, unsigned category) {
  const auto it = categories_.find({model, category});
  if (it == categories_.end() || it->second.undo.empty()) return false;
  auto& entry = it->second;
  entry.redo.push_back(entry.state);
  entry.state = entry.undo.back();
  entry.undo.pop_back();
  return true;
}
bool Workspace::RedoCategory(unsigned model, unsigned category) {
  const auto it = categories_.find({model, category});
  if (it == categories_.end() || it->second.redo.empty()) return false;
  auto& entry = it->second;
  entry.undo.push_back(entry.state);
  entry.state = entry.redo.back();
  entry.redo.pop_back();
  return true;
}
std::filesystem::path DefaultDirectory() {
  if (!customDirectory.empty()) return customDirectory;
  const auto* store = DataStore::Get();
  if (!store)
    throw std::runtime_error("Open extracted assets before editing poses");
  return store->Root().parent_path() / "animation-edits";
}
void SetDirectory(const std::filesystem::path& directory) {
  customDirectory = directory;
  ReloadSaved();
}
const Library& Saved() {
  const auto directory = DefaultDirectory();
  if (!savedLibrary || savedLibrary->Directory() != directory)
    savedLibrary = std::make_unique<Library>(directory);
  return *savedLibrary;
}
void ReloadSaved() { savedLibrary.reset(); }

void SavePose(const std::filesystem::path& path, unsigned model,
              const Models::Pose& pose) {
  if (model > 255 || pose.rotations.empty() || pose.rotations.size() > 41 ||
      pose.scales.size() != pose.rotations.size() ||
      !FiniteRange(pose.translation, -16384, 16384))
    throw std::runtime_error("Invalid pose skeleton or root position");
  Json rotations = Json::array(), scales = Json::array();
  for (unsigned bone = 0; bone < pose.rotations.size(); ++bone) {
    if (!FiniteRange(pose.rotations[bone], -1000000, 1000000) ||
        !FiniteRange(pose.scales[bone], 0, 64))
      throw std::runtime_error("Invalid pose rotation or scale");
    rotations.push_back(Vector(pose.rotations[bone]));
    scales.push_back(Vector(pose.scales[bone]));
  }
  const Json data{{"format", "vagrant-story-pose"},
                  {"version", 1},
                  {"model", model},
                  {"rotations", rotations},
                  {"scales", scales},
                  {"translation", Vector(pose.translation)}};
  WriteAtomic(path, data.dump(2) + '\n');
}
Models::Pose LoadPose(const std::filesystem::path& path, unsigned model,
                      unsigned bones) {
  if (!bones || bones > 41 || std::filesystem::file_size(path) > 256 * 1024)
    throw std::runtime_error("Invalid or oversized pose file");
  std::ifstream stream(path, std::ios::binary);
  const auto j = Json::parse(stream);
  if (j.at("format") != "vagrant-story-pose" || j.at("version") != 1 ||
      j.at("model") != model || !j.at("rotations").is_array() ||
      !j.at("scales").is_array() || j.at("rotations").size() != bones ||
      j.at("scales").size() != bones)
    throw std::runtime_error(
        "Pose file belongs to a different model or format");
  Models::Pose pose;
  pose.translation = ReadVector(j.at("translation"));
  if (!FiniteRange(pose.translation, -16384, 16384))
    throw std::runtime_error("Invalid pose root position");
  for (unsigned bone = 0; bone < bones; ++bone) {
    auto r = ReadVector(j.at("rotations").at(bone));
    auto s = ReadVector(j.at("scales").at(bone));
    if (!FiniteRange(r, -1000000, 1000000) || !FiniteRange(s, 0, 64))
      throw std::runtime_error("Invalid pose rotation or scale");
    pose.rotations.push_back(r);
    pose.scales.push_back(s);
  }
  return pose;
}

}  // namespace VS::Content::AnimationEdits
