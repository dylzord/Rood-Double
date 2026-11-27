#include "Content/PlayerAnimations.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <numbers>
#include <random>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "Content/AnimationEdits.hpp"
#include "Content/DataStore.hpp"

namespace VS::Content {
namespace {
using namespace Models;
using Bytes = std::vector<std::uint8_t>;
constexpr int ashley[] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11,
                          12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23};
constexpr int guildenstern[] = {0,  2,  1,  -1, -1, -1, -1, -1, -1, 7,
                                6,  5,  3,  4,  12, 11, 10, 8,  9,  17,
                                16, 13, 14, 21, 20, 18, 19, 22, 23};
constexpr int female[] = {0,  1,  2,  5,  3,  4,  6,  7,  10, 8,
                          9,  11, 12, 15, -1, -1, 13, 14, 16, 17,
                          -1, -1, 18, 19, 20, 21, 22, 23};
constexpr int joshua[] = {0,  1,  2,  -1, -1, 3,  5,  4,  6,  7,  8,  10, 9,
                          11, 12, 13, 14, 16, 17, 18, 19, 20, 21, 22, 23};
constexpr int tia[] = {0,  1,  2,  -1, -1, -1, 5,  3,  4,  6,  7,
                       -1, -1, -1, 10, 8,  9,  11, 12, -1, -1, -1,
                       13, 14, 16, 17, -1, 18, 19, 20, 21, 23};
constexpr int tieger[] = {0, 2,  1,  7,  6,  5,  3,  4,  12, 11, 10, 8,
                          9, 17, 16, 15, 13, 14, 21, 20, 18, 19, 22, 23};
constexpr int hardin[] = {0, 2,  1,  7,  6,  5,  3,  4,  12, 11, 10, 8,
                          9, 17, 16, 13, 14, 21, 20, 18, 19, 22, 23};
constexpr std::array<unsigned, 4> women{3, 5, 10, 11};
bool Female(unsigned id) { return std::ranges::find(women, id) != women.end(); }
bool LeftHanded(unsigned id) { return Female(id) && id != 11; }
unsigned EquippedMotionCategory(unsigned model, unsigned category) {
  // Native equipment categories: greatsword, great axe and polearm/spear.
  // These share the complete female heavy-mace set, including chain poses.
  return Female(model) && (category == 3 || category == 5 || category == 8)
             ? 7
             : category;
}
bool IsSpellRecoverySlot(unsigned slot) { return slot >= 85 && slot <= 94; }
bool HasNativeMotionAliases(unsigned model) {
  return model == 3 || model == 10;
}
bool IsNativeRunSlot(unsigned slot) { return slot == 19 || slot == 20; }
void Word(Bytes& b, std::size_t p, unsigned v) {
  b.at(p) = std::uint8_t(v);
  b.at(p + 1) = std::uint8_t(v >> 8);
}
void Dword(Bytes& b, std::size_t p, unsigned v) {
  Word(b, p, v);
  Word(b, p + 2, v >> 16);
}
void Big(Bytes& b, int v) {
  b.push_back(std::uint8_t(unsigned(v) >> 8));
  b.push_back(std::uint8_t(v));
}
Bytes Read(const std::string& path) {
  const auto* store = DataStore::Get();
  const auto* entry = store ? store->Find(path) : nullptr;
  if (!entry)
    throw std::runtime_error("Missing player animation asset: " + path);
  auto bytes = store->ReadAll(*entry);
  if (!bytes) throw std::runtime_error(bytes.error());
  return std::move(*bytes);
}
bool Present(const Sequence* bank, unsigned slot) {
  return bank && slot < bank->slots.size() && bank->slots[slot] != 255;
}
std::array<unsigned, 65> EventLengths() {
  static std::filesystem::path cachedRoot;
  static std::array<unsigned, 65> cached;
  if (DataStore::Get() && cachedRoot == DataStore::Get()->Root()) return cached;
  const auto bytes = Read("BATTLE/BATTLE.PRG");
  constexpr unsigned offset = 0x80A98;
  if (bytes.size() < offset + 65)
    throw std::runtime_error("Missing native animation event table");
  std::array<unsigned, 65> result;
  std::copy_n(bytes.begin() + offset, 65, result.begin());
  cachedRoot = DataStore::Get()->Root();
  cached = result;
  return result;
}

// Maps channel identity before mapping array indices. Samantha's native
// attacks are right-handed; her equipment tags are the inverse of Merlose's.
int Canonical(unsigned model, unsigned bone) {
  int channel = PlayerBoneChannels(model)[bone];
  if (model == 11) {
    for (auto pair : {std::pair{3, 4},
                      {6, 7},
                      {8, 9},
                      {11, 12},
                      {13, 14},
                      {16, 17},
                      {18, 19},
                      {20, 21},
                      {22, 23}}) {
      if (channel == pair.first) return pair.second;
      if (channel == pair.second) return pair.first;
    }
  }
  return channel;
}
Vec3 Mirror(Vec3 r, bool root, bool rootChild) {
  // Reflect model-space X (left/right), preserving forward Z. The zero-length
  // root uses Sx * R * Sx; its children use Sx * R * Sz. Remaining bones use
  // Sz * R * Sz, preserving their offsets along local X. Treating the root
  // like a child instead reflects front/back. Keeping Sx on both root sides
  // also avoids introducing a half-turn into native pose blending.
  if (root) return {r.x, -r.y, -r.z};
  return rootChild ? Vec3{-r.x, 4096 - r.y, -r.z} : Vec3{-r.x, -r.y, r.z};
}
Vec3 ContinuousBranch(Vec3 r, Vec3 previous) {
  const auto distance = [](float a, float b) {
    return std::remainder(a - b, 8192.0f);
  };
  const auto score = [&](Vec3 v) {
    const float x = distance(v.x, previous.x), y = distance(v.y, previous.y),
                z = distance(v.z, previous.z);
    return x * x + y * y + z * z;
  };
  // These Euler triples describe the same rotation. Use the branch nearest
  // the preceding frame (the native bind pose at the start) so per-axis
  // interpolation does not add a spin within or between clips.
  const Vec3 alternate{r.x + 4096, 4096 - r.y, r.z + 4096};
  return score(alternate) < score(r) ? alternate : r;
}
float LegHeight(const Model& model) {
  float height = 0;
  const auto channels = PlayerBoneChannels(model.id);
  for (unsigned b = 0; b < channels.size(); ++b)
    if (channels[b] == 2 || channels[b] == 6 || channels[b] == 11 ||
        channels[b] == 16)
      height += float(std::abs(model.bones[b].length));
  return std::max(1.0f, height);
}
Pose Retarget(const Model& target, const Model& donor, const Pose& source,
              const Pose& bind, const Pose& previous) {
  if (target.id == donor.id) return source;
  auto result = bind;
  result.translation =
      source.translation * (LegHeight(target) / LegHeight(donor));
  const bool mirror = LeftHanded(target.id) != LeftHanded(donor.id);
  if (mirror) result.translation.x = -result.translation.x;
  for (unsigned b = 0; b < target.bones.size(); ++b) {
    const int channel = Canonical(target.id, b);
    if (channel < 0) continue;
    // Channel 15 is Ashley's upright cowlick, but Neesa uses it for the
    // ponytail base. Keep her native head-relative attachment for male
    // donors; compatible female banks still supply their authored hair motion.
    if (target.id == 10 && channel == 15 && !Female(donor.id)) continue;
    for (unsigned s = 0; s < donor.bones.size(); ++s)
      if (Canonical(donor.id, s) == channel) {
        const auto rotation = mirror ? Mirror(source.rotations[s], b == 0,
                                              target.bones[b].parent == 0)
                                     : source.rotations[s];
        result.rotations[b] = ContinuousBranch(rotation, previous.rotations[b]);
        result.scales[b] = source.scales[s];
        break;
      }
  }
  return result;
}
using Matrix = std::array<std::array<float, 3>, 3>;
Matrix Rotation(Vec3 r) {
  constexpr float unit = 2 * std::numbers::pi_v<float> / 8192;
  const float sx = std::sin(r.x * unit), cx = std::cos(r.x * unit);
  const float sy = std::sin(r.y * unit), cy = std::cos(r.y * unit);
  const float sz = std::sin(r.z * unit), cz = std::cos(r.z * unit);
  return {{{cz * cy, cz * sy * sx - sz * cx, cz * sy * cx + sz * sx},
           {sz * cy, sz * sy * sx + cz * cx, sz * sy * cx - cz * sx},
           {-sy, cy * sx, cy * cx}}};
}
Matrix Multiply(const Matrix& a, const Matrix& b) {
  Matrix r{};
  for (unsigned i = 0; i < 3; ++i)
    for (unsigned j = 0; j < 3; ++j)
      for (unsigned k = 0; k < 3; ++k) r[i][j] += a[i][k] * b[k][j];
  return r;
}
Matrix Transpose(const Matrix& a) {
  Matrix r;
  for (unsigned i = 0; i < 3; ++i)
    for (unsigned j = 0; j < 3; ++j) r[i][j] = a[j][i];
  return r;
}
Vec3 Euler(const Matrix& r) {
  constexpr float unit = 8192 / (2 * std::numbers::pi_v<float>);
  const float y = std::asin(std::clamp(-r[2][0], -1.0f, 1.0f));
  if (std::abs(std::cos(y)) < 0.00001f)
    return {0, y * unit, std::atan2(-r[0][1], r[1][1]) * unit};
  return {std::atan2(r[2][1], r[2][2]) * unit, y * unit,
          std::atan2(r[1][0], r[0][0]) * unit};
}
using Quaternion = std::array<float, 4>;
Quaternion Orientation(const Matrix& r) {
  Quaternion q{};
  const float trace = r[0][0] + r[1][1] + r[2][2];
  if (trace > 0) {
    const float s = 2 * std::sqrt(1 + trace);
    q = {(r[2][1] - r[1][2]) / s, (r[0][2] - r[2][0]) / s,
         (r[1][0] - r[0][1]) / s, s / 4};
  } else {
    unsigned i = r[1][1] > r[0][0] ? 1 : 0;
    if (r[2][2] > r[i][i]) i = 2;
    const unsigned j = (i + 1) % 3, k = (i + 2) % 3;
    const float s = 2 * std::sqrt(1 + r[i][i] - r[j][j] - r[k][k]);
    q[i] = s / 4;
    q[j] = (r[j][i] + r[i][j]) / s;
    q[k] = (r[k][i] + r[i][k]) / s;
    q[3] = (r[k][j] - r[j][k]) / s;
  }
  return q;
}
Matrix BlendOrientation(const Matrix& from, const Matrix& to, float weight) {
  const auto a = Orientation(from), b = Orientation(to);
  float dot = 0;
  for (unsigned i = 0; i < 4; ++i) dot += a[i] * b[i];
  Quaternion q;
  float norm = 0;
  for (unsigned i = 0; i < 4; ++i) {
    q[i] = a[i] * (1 - weight) + b[i] * (dot < 0 ? -weight : weight);
    norm += q[i] * q[i];
  }
  norm = std::sqrt(norm);
  for (auto& v : q) v /= norm;
  const auto [x, y, z, w] = q;
  return {
      {{1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)},
       {2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)},
       {2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)}}};
}
void Dress(Pose& pose, const Pose& bind) {
  // Keep Tia's authored skirt panels, extend their overlap, and distribute
  // hip/upper-leg movement across the panels. Her mesh has no upper thighs;
  // mapping those channels onto the skirt as legs would open the hem seams.
  for (auto [panel, hip, thigh] : {std::tuple{3u, 9u, 17u}, {4u, 10u, 18u}}) {
    auto leg = [&](const Pose& p) {
      return Multiply(
          Multiply(Rotation(p.rotations[2]), Rotation(p.rotations[hip])),
          Rotation(p.rotations[thigh]));
    };
    const auto delta = Multiply(leg(pose), Transpose(leg(bind)));
    pose.rotations[panel] =
        Euler(Multiply(delta, Rotation(bind.rotations[panel])));
    pose.scales[panel] = {1.12f, 1.20f, 1.20f};
  }
  pose.rotations[5] = bind.rotations[5];
  pose.scales[5] = {1.12f, 1.20f, 1.20f};
  for (unsigned b : {11u, 12u, 13u, 19u, 20u, 21u, 26u}) {
    pose.rotations[b] = bind.rotations[b];
    pose.scales[b] = bind.scales[b];
  }
}

// Each command explicitly resets all three delta axes. Runs are coalesced;
// offsets are checked before narrowing to the SEQ format's 16-bit fields.
using Key = std::array<int, 3>;
Key KeyOf(Vec3 v, float scale) {
  return {int(std::lround(v.x * scale)), int(std::lround(v.y * scale)),
          int(std::lround(v.z * scale))};
}
unsigned Track(Bytes& data, const std::vector<Key>& keys, bool rotation,
               bool scale) {
  const unsigned offset = unsigned(data.size());
  auto previous = keys.front();
  if (scale) {
    data.insert(data.end(), {254, 1});
    for (int v : previous) Big(data, v);
  } else {
    for (auto& v : previous) {
      v = (v / 2) * 2;
      Big(data, v / 2);
    }
  }
  std::vector<Key> deltas;
  for (unsigned f = 1; f < keys.size(); ++f) {
    Key delta;
    for (unsigned a = 0; a < 3; ++a) {
      delta[a] = keys[f][a] - previous[a];
      if (rotation) delta[a] = (delta[a] + 4096 & 8191) - 4096;
    }
    deltas.push_back(delta);
    previous = keys[f];
  }
  for (unsigned i = 0; i < deltas.size();) {
    const auto d = deltas[i];
    const bool byte =
        std::ranges::all_of(d, [](int v) { return v >= -128 && v <= 127; });
    unsigned run = 1;
    const unsigned limit = byte ? 287 : 259;
    while (i + run < deltas.size() && deltas[i + run] == d && run < limit)
      ++run;
    const unsigned mask = byte ? 31 : 3;
    data.push_back(
        std::uint8_t((byte ? 0xE0 : 0x1C) | std::min(run - 1, mask)));
    if (run > mask) data.push_back(std::uint8_t(run - mask - 1));
    if (byte) {
      for (int v : d) data.push_back(std::uint8_t(v));
    } else {
      // Packed first axis has thirteen signed bits; rotation deltas use the
      // shortest arc and translations/scales are bounded before encoding.
      if (d[0] < -4096 || d[0] > 4095 || d[1] < -32768 || d[1] > 32767 ||
          d[2] < -32768 || d[2] > 32767)
        throw std::runtime_error("Retargeted SEQ delta exceeds native range");
      Big(data, int((unsigned(d[0]) & 8191) << 3) | 7);
      Big(data, d[1]);
      Big(data, d[2]);
    }
    i += run;
  }
  data.push_back(0);
  return offset;
}
void Frame(Bytes& data, unsigned frame) {
  if (frame > 510)
    throw std::runtime_error("Animation event exceeds native frame range");
  if (frame >= 255) data.push_back(255);
  data.push_back(std::uint8_t(frame >= 255 ? frame - 255 : frame));
}
Bytes RootTrack(const Sequence& seq, unsigned clip) {
  const unsigned offset = seq.clips.at(clip).rootMotion;
  if (!offset) return {};
  const auto start = std::size_t(seq.dataOffset) + offset;
  std::size_t p = start + 6;
  if (p > seq.bytes.size()) throw std::runtime_error("Truncated root motion");
  for (;;) {
    if (p >= seq.bytes.size())
      throw std::runtime_error("Unterminated root motion");
    unsigned flags = seq.bytes[p++];
    if (!flags) break;
    unsigned mask = flags & 0xE0 ? 31 : 3;
    if ((flags & mask) == mask) ++p;
    if (flags & 0xE0) {
      p += !!(flags & 128) + !!(flags & 64) + !!(flags & 32);
    } else {
      if (p + 2 > seq.bytes.size())
        throw std::runtime_error("Truncated root command");
      unsigned packed = seq.bytes[p + 1] & 7;
      p += 2 * std::max(1, !!(packed & 4) + !!(packed & 2) + !!(packed & 1));
      const unsigned remaining = (flags << 3) & ~(packed << 5);
      p += !!(remaining & 128) + !!(remaining & 64) + !!(remaining & 32);
    }
  }
  return {seq.bytes.begin() + start, seq.bytes.begin() + p};
}
Sequence Encode(unsigned model, const std::vector<Pose>& poses,
                const Sequence& reference, unsigned referenceClip,
                const std::vector<AnimationEvent>& events) {
  const unsigned bones = unsigned(poses.front().rotations.size());
  const unsigned map = 16 + bones * 4 + 10, dataStart = map + 2;
  Bytes bytes(dataStart), data(1);  // offset zero means no events/root motion
  Word(bytes, 0, 1);
  bytes[2] = std::uint8_t(bones);
  Word(bytes, 16, unsigned(poses.size()));
  bytes[18] = 255;
  bytes[19] = 3;  // independent base pose, initial scales and scale tracks
  const auto putOffset = [&](unsigned p, unsigned offset) {
    if (offset > 65535)
      throw std::runtime_error("Generated SEQ exceeds 16-bit track offsets");
    Word(bytes, p, offset);
  };
  std::vector<Key> keys;
  for (const auto& pose : poses) keys.push_back(KeyOf(pose.translation, 2));
  putOffset(22, Track(data, keys, false, false));
  for (unsigned bone = 0; bone < bones; ++bone) {
    keys.clear();
    for (const auto& pose : poses)
      keys.push_back(KeyOf(pose.rotations[bone], 1));
    putOffset(26 + bone * 2, Track(data, keys, true, false));
    keys.clear();
    for (const auto& pose : poses) keys.push_back(KeyOf(pose.scales[bone], 64));
    putOffset(26 + (bones + bone) * 2, Track(data, keys, false, true));
  }
  const auto root = RootTrack(reference, referenceClip);
  if (!root.empty()) {
    putOffset(24, unsigned(data.size()));
    data.insert(data.end(), root.begin(), root.end());
  }
  if (!events.empty()) {
    putOffset(20, unsigned(data.size()));
    for (const auto& event : events) {
      Frame(data, event.frame);
      data.insert(data.end(), event.command.begin(), event.command.end());
    }
    Frame(data, 510);
    data.push_back(0);
  }
  bytes.insert(bytes.end(), data.begin(), data.end());
  Dword(bytes, 4, unsigned(bytes.size() - 8));
  Dword(bytes, 8, dataStart - 8);
  Dword(bytes, 12, map - 8);
  auto seq = ParseSequence(bytes);
  seq.modelSpace = true;
  seq.path = std::format("Playable/{:02X}", model);
  return seq;
}
}  // namespace

std::span<const int> PlayerBoneChannels(unsigned model) {
  switch (model) {
    case 0:
    case 0x78:
    case 2:
      return ashley;
    case 1:
      return guildenstern;
    case 3:
    case 10:
    case 11:
      return female;
    case 4:
      return joshua;
    case 5:
      return tia;
    case 9:
      return tieger;
    case 0x82:
      return hardin;
    default:
      return {};
  }
}
bool HasPlayerAnimationProfile(unsigned model) {
  return !PlayerBoneChannels(model).empty();
}
int PlayerBoneForChannel(unsigned model, int channel) {
  auto channels = PlayerBoneChannels(model);
  for (unsigned b = 0; b < channels.size(); ++b)
    if (Canonical(model, b) == channel) return int(b);
  // Tia has one authored attachment branch. The other hand uses its wrist
  // endpoint; never reuse a dress bone for equipment.
  if (model == 5 && channel == 22) return 27;
  return -1;
}
std::vector<AnimationEvent> ReadAnimationEvents(const Sequence& sequence,
                                                unsigned clip) {
  const auto& c = sequence.clips.at(clip);
  std::vector<AnimationEvent> events;
  if (!c.events) return events;
  const auto lengths = EventLengths();
  std::size_t p = std::size_t(sequence.dataOffset) + c.events;
  for (unsigned count = 0; count < 4096; ++count) {
    if (p >= sequence.bytes.size())
      throw std::runtime_error("Truncated event frame");
    unsigned frame = sequence.bytes[p++];
    if (frame == 255) {
      if (p >= sequence.bytes.size())
        throw std::runtime_error("Truncated long event frame");
      frame += sequence.bytes[p++];
    }
    if (frame > c.frames) return events;
    if (p >= sequence.bytes.size())
      throw std::runtime_error("Truncated event opcode");
    const unsigned op = sequence.bytes[p];
    if (op == 0) return events;
    if (op >= lengths.size() || lengths[op] == 0)
      throw std::runtime_error("Unknown animation event opcode");
    unsigned n = lengths[op] + (op == 41 ? 5 : 0);
    if (p + n > sequence.bytes.size())
      throw std::runtime_error("Truncated event command");
    events.push_back(
        {frame, {sequence.bytes.begin() + p, sequence.bytes.begin() + p + n}});
    p += n;
  }
  throw std::runtime_error("Unterminated animation event script");
}

struct PlayerAnimations::Impl {
  const AnimationEdits::Library* edits = nullptr;
  const AnimationEdits::Library& Edits() const {
    return edits ? *edits : AnimationEdits::Saved();
  }
  std::map<std::tuple<unsigned, unsigned, unsigned, bool, std::uint64_t>,
           PlayerAnimation>
      copied;
  const PlayerAnimation* Copied(unsigned model, unsigned category,
                                unsigned action, bool opening) {
    const auto* snapshot = Edits().Category(model, category);
    if (!snapshot) return nullptr;
    const auto source = snapshot->clips.find({action, opening});
    if (source == snapshot->clips.end()) return nullptr;
    const auto key =
        std::tuple{model, category, action, opening, snapshot->revision};
    const auto existing = copied.find(key);
    if (existing != copied.end()) return &existing->second;
    // Actors can still blend from an old bank after a category is replaced.
    // Retain clip ownership in the compiler, like the native generated banks.
    return &copied.emplace(key, source->second).first->second;
  }
  std::map<unsigned, Model> models;
  std::map<std::string, Sequence> banks;
  std::map<std::tuple<unsigned, unsigned, unsigned, bool>, PlayerAnimation>
      clips;
  std::map<std::tuple<unsigned, unsigned, Bytes, Bytes, bool>,
           std::map<unsigned, PlayerAnimation>>
      shared;
  const Model& Rig(unsigned id) {
    auto it = models.find(id);
    if (it == models.end()) {
      auto model = LoadModel(id);
      if (model.bones.size() != PlayerBoneChannels(id).size())
        throw std::runtime_error(
            "Player anatomical profile differs from model skeleton");
      it = models.emplace(id, std::move(model)).first;
    }
    return it->second;
  }
  const Sequence* Bank(unsigned id, unsigned category) {
    const auto& rig = Rig(id);
    const auto* store = DataStore::Get();
    const auto* entry =
        category < 11 ? store->FindBySector(rig.bankLbas[category]) : nullptr;
    if (!entry || category > 10 || !rig.bankSectors[category]) return nullptr;
    auto it = banks.find(entry->path);
    if (it == banks.end())
      it = banks.emplace(entry->path, LoadSequence(entry->path)).first;
    return &it->second;
  }
  const Sequence* Chain(unsigned category) {
    const auto path = std::format("OBJ/00CCBT{:X}.SEQ", category);
    auto it = banks.find(path);
    if (it == banks.end()) it = banks.emplace(path, LoadSequence(path)).first;
    return &it->second;
  }
  PlayerAnimation Build(unsigned target, unsigned donor, const Sequence& source,
                        unsigned sourceClip, const Sequence& reference,
                        unsigned referenceClip, bool filled,
                        const Sequence* timing = nullptr,
                        unsigned timingClip = 0, bool nativeImpact = false,
                        bool alignImpact = false) {
    const auto& rig = Rig(target);
    const auto& donorRig = Rig(donor);
    const auto bind = DefaultPose(rig);
    const auto referenceFrames = reference.clips.at(referenceClip).frames;
    const auto sourceFrames = source.clips.at(sourceClip).frames;
    const auto impactFrame = [](const Sequence& bank, unsigned clip) {
      for (const auto& event : ReadAnimationEvents(bank, clip))
        if (event.command[0] == 2) return event.frame;
      return ~0u;
    };
    const auto referenceImpact = nativeImpact || alignImpact
                                     ? impactFrame(reference, referenceClip)
                                     : ~0u;
    const auto sourceImpact =
        nativeImpact || alignImpact ? impactFrame(source, sourceClip) : ~0u;
    const bool matchedImpact = referenceImpact > 0 &&
                               referenceImpact < referenceFrames &&
                               sourceImpact > 0 && sourceImpact < sourceFrames;
    nativeImpact = nativeImpact && matchedImpact;
    alignImpact = alignImpact && matchedImpact && !nativeImpact && !timing;
    const auto frames =
        nativeImpact
            ? sourceFrames
            : (timing ? timing->clips.at(timingClip).frames : referenceFrames);
    const auto sampleFrame = [](unsigned frame, unsigned span,
                                unsigned duration) {
      return static_cast<unsigned>(static_cast<std::uint64_t>(frame) * span /
                                   duration);
    };
    std::vector<Pose> poses;
    const auto editTarget =
        AnimationEdits::ClipTarget(target, source, sourceClip);
    const auto* correction =
        donor == target ? Edits().Find(editTarget) : nullptr;
    for (unsigned f = 0; f < frames; ++f) {
      unsigned donorFrame =
          frames == 1 ? 0 : sampleFrame(f, sourceFrames - 1, frames - 1);
      if (alignImpact) {
        // Keep the equipped weapon's event timeline for chains and other
        // attacks, but place the borrowed swing's contact on that exact hit.
        donorFrame =
            f <= referenceImpact
                ? sampleFrame(f, sourceImpact, referenceImpact)
                : sourceImpact +
                      sampleFrame(f - referenceImpact,
                                  sourceFrames - 1 - sourceImpact,
                                  referenceFrames - 1 - referenceImpact);
      }
      auto sourcePose = Sample(donorRig, source, sourceClip, donorFrame);
      if (correction)
        AnimationEdits::Apply(*correction, donorFrame, &sourcePose);
      auto pose = Retarget(rig, donorRig, sourcePose, bind,
                           poses.empty() ? bind : poses.back());
      if (target == 5) Dress(pose, bind);
      poses.push_back(std::move(pose));
    }
    auto events = ReadAnimationEvents(reference, referenceClip);
    if (nativeImpact) {
      // Keep the native first swing at its authored speed. Ashley still
      // supplies gameplay commands; anchor their impact to the native contact
      // frame instead of compressing the swing and leaving the hit behind.
      const auto rescale = [](unsigned frame, unsigned from, unsigned to) {
        return unsigned((std::uint64_t(frame) * to + from / 2) / from);
      };
      for (auto& event : events)
        event.frame =
            event.frame <= referenceImpact
                ? rescale(event.frame, referenceImpact, sourceImpact)
                : sourceImpact + rescale(event.frame - referenceImpact,
                                         referenceFrames - referenceImpact,
                                         sourceFrames - sourceImpact);
    }
    if (timing) {
      // Field draw/sheath uses the menu's existing motion and duration. Keep
      // player-control events (including 64), but use menu visibility timing.
      std::erase_if(events, [](const auto& e) {
        return e.command[0] == 26 || e.command[0] == 27;
      });
      for (auto& event : events)
        event.frame =
            referenceFrames <= 1
                ? 0
                : unsigned((std::uint64_t(event.frame) * (frames - 1) +
                            (referenceFrames - 1) / 2) /
                           (referenceFrames - 1));
      for (const auto& event : ReadAnimationEvents(*timing, timingClip))
        if (event.command[0] == 26 || event.command[0] == 27)
          events.push_back(event);
      std::stable_sort(
          events.begin(), events.end(),
          [](const auto& a, const auto& b) { return a.frame < b.frame; });
    }
    std::erase_if(events, [](const auto& e) {
      const unsigned op = e.command[0];
      // Ashley vertex morphs/texture rectangles address his mesh and atlas.
      // They have no gameplay role and cannot index a replacement model.
      return (op >= 36 && op <= 39) || op == 30 || op == 31 || op == 44;
    });
    for (auto& e : events)
      if (e.command[0] == 56 || e.command[0] == 57) {
        const int b = PlayerBoneForChannel(target, e.command.at(1));
        if (b < 0)
          throw std::runtime_error("Missing retargeted pose-lock bone");
        e.command[1] = std::uint8_t(b);
      }
    return {Encode(target, poses, reference, referenceClip, events),
            donor,
            source.path,
            filled,
            ~0u,
            LeftHanded(target) != LeftHanded(donor)};
  }
};
PlayerAnimations::PlayerAnimations(const AnimationEdits::Library* edits)
    : impl_(std::make_unique<Impl>()) {
  impl_->edits = edits;
}
PlayerAnimations::~PlayerAnimations() = default;

const PlayerAnimation* PlayerAnimations::Find(unsigned model, unsigned category,
                                              unsigned animation,
                                              bool initialAttack) {
  if (!HasPlayerAnimationProfile(model) || category > 10 || animation > 219)
    return nullptr;
  const unsigned requestedSlot = animation < 100 ? animation : animation - 100;
  const unsigned activeCategory = category ? category : 10;
  const unsigned motionCategory = EquippedMotionCategory(model, activeCategory);
  const bool spellRecovery =
      Female(model) && IsSpellRecoverySlot(requestedSlot);
  const unsigned resolvedCategory =
      animation < 100 && !(spellRecovery || (HasNativeMotionAliases(model) &&
                                             IsNativeRunSlot(requestedSlot)))
          ? 0
          : activeCategory;
  initialAttack = initialAttack && Female(model) && category >= 1 &&
                  category <= 8 && animation >= 172 && animation <= 174;
  const auto key =
      std::tuple{model, resolvedCategory, animation, initialAttack};
  if (category && (animation >= 101 || resolvedCategory != 0))
    if (const auto* copied =
            impl_->Copied(model, category, animation, initialAttack))
      return copied;
  if (auto it = impl_->clips.find(key); it != impl_->clips.end())
    return &it->second;
  if (animation == 0) return nullptr;  // native embedded pose
  unsigned slot = animation < 100 ? animation : animation - 100;
  unsigned bankCategory = animation < 100 ? 0 : (category ? category : 10);
  const unsigned sourceCategory = bankCategory ? motionCategory : 0;
  const Sequence* reference = nullptr;
  const Sequence* source = nullptr;
  const Sequence* timing = nullptr;
  unsigned timingSlot = 0;
  unsigned sourceSlot = slot;
  bool missingOwnSlot = false;
  unsigned donor = model;
  if (animation >= 202) {
    reference = impl_->Chain(activeCategory);
    source = impl_->Chain(motionCategory);
    donor = 0;
    slot = animation - 202;
    sourceSlot = slot;
    missingOwnSlot = true;
  } else {
    reference = impl_->Bank(0, bankCategory);
    source = impl_->Bank(model, sourceCategory);
    missingOwnSlot = !Present(source, slot);
    // Keep the entire armed crossbow locomotion family in a crossbow bank.
    // Searching the model's unarmed run first mixes a one-handed run into
    // the two-handed walk borrowed from Merlose.
    const bool crossbowMotion =
        Female(model) && bankCategory == 9 &&
        (slot == 1 || slot == 6 || (slot >= 13 && slot <= 26));
    if (missingOwnSlot && crossbowMotion) {
      for (unsigned candidate : women) {
        const auto* bank = impl_->Bank(candidate, 9);
        const unsigned nativeSlot = slot == 25 || slot == 26 ? slot - 6 : slot;
        if (!Present(bank, nativeSlot)) continue;
        source = bank;
        sourceSlot = nativeSlot;
        donor = candidate;
        break;
      }
    }
    if (missingOwnSlot && spellRecovery && Present(reference, slot)) {
      // The women's common banks stop at slot 57. Their cast/item finish and
      // beneficial-effect poses live in their weapon banks instead. Slot 94
      // is Ashley's alternate entry for the same reaction as slot 91.
      const unsigned nativeSlot = slot == 94 ? 91 : slot;
      const auto tryBank = [&](unsigned candidate) {
        const auto* bank = impl_->Bank(model, candidate);
        if (!Present(bank, nativeSlot)) return false;
        source = bank;
        sourceSlot = nativeSlot;
        return true;
      };
      if (!tryBank(motionCategory) && !tryBank(10))
        for (unsigned candidate = 1; candidate <= 10; ++candidate)
          if (tryBank(candidate)) break;
    }
    if (!Present(source, sourceSlot) && missingOwnSlot &&
        HasNativeMotionAliases(model) &&
        (IsNativeRunSlot(slot) || (animation >= 109 && animation <= 112))) {
      // These are semantic aliases, not a general common-to-battle fallback.
      // In particular, lift/place/push and attack slots never enter this path.
      const bool fieldDraw = animation == 109 || animation == 110;
      const unsigned nativeSlot = fieldDraw ? slot + 2 : slot;
      source = nullptr;
      const auto tryBank = [&](unsigned candidate) {
        const auto* bank = impl_->Bank(model, candidate);
        if (!Present(bank, nativeSlot)) return false;
        source = bank;
        sourceSlot = nativeSlot;
        return true;
      };
      if (!tryBank(motionCategory) && !(IsNativeRunSlot(slot) && tryBank(0)) &&
          !tryBank(10))
        for (unsigned candidate = 1; candidate <= 10; ++candidate)
          if (tryBank(candidate)) break;
      if (source && fieldDraw && Present(reference, nativeSlot)) {
        timing = reference;
        timingSlot = nativeSlot;
      }
    }
    if (!Present(source, sourceSlot) && Female(model))
      for (unsigned candidate : women) {
        const auto* bank = impl_->Bank(candidate, sourceCategory);
        if (Present(bank, slot)) {
          source = bank;
          sourceSlot = slot;
          donor = candidate;
          break;
        }
      }
    if (!Present(source, sourceSlot)) {
      source = impl_->Bank(0, sourceCategory);
      sourceSlot = slot;
      donor = 0;
    }
  }
  if (!Present(source, sourceSlot)) return nullptr;
  // Ashley's action timeline defines player semantics, even where an NPC
  // populated the same numeric slot with a different sequence of events.
  if (!Present(reference, slot)) reference = source;
  auto result = impl_->Build(model, donor, *source, source->slots[sourceSlot],
                             *reference, reference->slots[slot], missingOwnSlot,
                             timing, timing ? timing->slots[timingSlot] : 0,
                             initialAttack, motionCategory != activeCategory);
  result.donorSlot = sourceSlot;
  return &impl_->clips.emplace(key, std::move(result)).first->second;
}
const PlayerAnimation* PlayerAnimations::FromAshleyBank(
    unsigned model, std::span<const std::uint8_t> envelope, unsigned slot) {
  if (!HasPlayerAnimationProfile(model) || envelope.size() < 16) return nullptr;
  auto bytes = Bytes(envelope.begin(), envelope.end());
  bytes[2] = 24;
  bytes[3] = 0;
  auto reference = ParseSequence(bytes);
  reference.path = "Ashley shared/special action";
  return FromBank(model, 0, reference, reference, slot);
}
const PlayerAnimation* PlayerAnimations::FromBank(
    unsigned model, unsigned donor, const Sequence& source,
    const Sequence& reference, unsigned slot, unsigned sourceSlot,
    bool alignImpact) {
  if (sourceSlot == ~0u) sourceSlot = slot;
  if (!Present(&source, sourceSlot) || !Present(&reference, slot))
    return nullptr;
  const auto key =
      std::tuple{model, donor, source.bytes, reference.bytes, alignImpact};
  auto& clips = impl_->shared[key];
  const unsigned keySlot = sourceSlot << 16 | slot;
  if (auto it = clips.find(keySlot); it != clips.end()) return &it->second;
  auto result = impl_->Build(model, donor, source, source.slots[sourceSlot],
                             reference, reference.slots[slot], donor != model,
                             nullptr, 0, false, alignImpact);
  result.donorSlot = sourceSlot;
  return &clips.emplace(keySlot, std::move(result)).first->second;
}
const PlayerAnimation* PlayerAnimations::FromSpecialBank(
    unsigned model, unsigned category, unsigned variant,
    std::span<const std::uint8_t> referenceBytes, unsigned pitch) {
  if (category < 1 || category > 10 || variant > 3 || pitch > 2) return nullptr;
  if (const auto* copied =
          impl_->Copied(model, category, 1000 + variant * 3 + pitch, false))
    return copied;
  auto reference = ParseSequence(referenceBytes);
  reference.path = std::format("OBJ/00BT{:X}B{:02X}.SEQ", category, variant);
  const unsigned motionCategory = EquippedMotionCategory(model, category);
  const unsigned sourceSlot = (motionCategory - 1) * 3 + pitch;
  const auto tryModel = [&](unsigned donor) -> const PlayerAnimation* {
    const auto path = std::format("OBJ/{:02X}SP{:02X}.SEQ", donor, variant);
    if (!DataStore::Get()->Find(path)) return nullptr;
    auto it = impl_->banks.find(path);
    if (it == impl_->banks.end())
      it = impl_->banks.emplace(path, LoadSequence(path)).first;
    return FromBank(model, donor, it->second, reference, pitch, sourceSlot,
                    motionCategory != category);
  };
  if (const auto* own = tryModel(model)) return own;
  if (Female(model))
    for (unsigned donor : women)
      if (const auto* borrowed = tryModel(donor)) return borrowed;
  if (motionCategory != category) {
    const auto path =
        std::format("OBJ/00BT{:X}B{:02X}.SEQ", motionCategory, variant);
    auto it = impl_->banks.find(path);
    if (it == impl_->banks.end())
      it = impl_->banks.emplace(path, LoadSequence(path)).first;
    return FromBank(model, 0, it->second, reference, pitch, pitch, true);
  }
  return FromBank(model, 0, reference, reference, pitch);
}
const PlayerAnimation* PlayerAnimations::FromSharedContainer(
    unsigned model, std::span<const std::uint8_t> container, unsigned slot) {
  const auto word = [&](std::size_t p) {
    if (p > container.size() || container.size() - p < 4)
      throw std::runtime_error("Truncated shared animation container");
    return unsigned(container[p]) | unsigned(container[p + 1]) << 8 |
           unsigned(container[p + 2]) << 16 | unsigned(container[p + 3]) << 24;
  };
  const unsigned count = word(0);
  if (count > 16)
    throw std::runtime_error("Invalid shared animation model count");
  std::map<unsigned, Sequence> sequences;
  for (unsigned i = 0; i < count; ++i) {
    const unsigned id = word(4 + i * 4);
    if (!HasPlayerAnimationProfile(id)) continue;
    const std::size_t start =
        std::size_t(4) + count * 12 + word(4 + count * 8 + i * 4);
    const auto size = std::size_t(8) + word(start + 4);
    if (start > container.size() || size > container.size() - start)
      throw std::runtime_error("Shared animation bank exceeds container");
    Bytes bytes(container.begin() + start, container.begin() + start + size);
    bytes[2] = std::uint8_t(PlayerBoneChannels(id).size());
    bytes[3] = 0;
    auto seq = ParseSequence(bytes);
    seq.modelSpace = id == 5;  // authored ESQ dress channels use Tia's full rig
    seq.path = std::format("Shared/{:02X}", id);
    sequences.emplace(id, std::move(seq));
  }
  auto reference = sequences.find(0);
  if (reference == sequences.end() || !Present(&reference->second, slot))
    return nullptr;
  auto source = sequences.find(model);
  if ((source == sequences.end() || !Present(&source->second, slot)) &&
      Female(model))
    for (unsigned candidate : women) {
      const auto it = sequences.find(candidate);
      if (it != sequences.end() && Present(&it->second, slot)) {
        source = it;
        break;
      }
    }
  if (source == sequences.end() || !Present(&source->second, slot))
    source = reference;
  return FromBank(model, source->first, source->second, reference->second,
                  slot);
}
Models::Sequence PlayerAnimations::ViewerBank(unsigned model, unsigned category,
                                              bool initialAttack) {
  Sequence bank;
  bank.modelSpace = true;
  bank.boneCount = unsigned(PlayerBoneChannels(model).size());
  bank.path = std::format("Playable/{:02X}/{}", model, category);
  const unsigned first = category == 0 ? 1 : 101,
                 last = category == 0 ? 99 : 219;
  bank.slots.resize(category == 0 ? 100 : 120, 255);
  for (unsigned animation = first; animation <= last; ++animation)
    if (const auto* clip = Find(model, category, animation, initialAttack)) {
      bank.slots[category == 0 ? animation : animation - 100] =
          unsigned(bank.clips.size());
      bank.clips.push_back(clip->sequence.clips[0]);
      bank.generatedClips.push_back(clip->sequence);
      bank.generatedClips.back().path =
          ModelName(clip->donor) + " / " + clip->donorPath;
      if (clip->donorSlot != ~0u)
        bank.generatedClips.back().path +=
            std::format(" / slot {}", clip->donorSlot);
      if (clip->mirrored) bank.generatedClips.back().path += " / mirrored";
    }
  return bank;
}
Models::Sequence PlayerAnimations::ViewerShared(
    unsigned model, std::span<const std::uint8_t> container) {
  Sequence bank;
  bank.modelSpace = true;
  bank.boneCount = unsigned(PlayerBoneChannels(model).size());
  bank.slots.resize(34, 255);
  for (unsigned slot = 0; slot < 34; ++slot)
    if (const auto* clip = FromSharedContainer(model, container, slot)) {
      bank.slots[slot] = unsigned(bank.clips.size());
      bank.clips.push_back(clip->sequence.clips[0]);
      bank.generatedClips.push_back(clip->sequence);
      bank.generatedClips.back().path = ModelName(clip->donor) +
                                        " / shared spell or item / slot " +
                                        std::to_string(slot);
    }
  return bank;
}
Models::Sequence PlayerAnimations::ViewerSpecial(unsigned model,
                                                 unsigned category,
                                                 unsigned variant) {
  const auto path = std::format("OBJ/00BT{:X}B{:02X}.SEQ", category, variant);
  const auto* entry = DataStore::Get()->Find(path);
  if (!entry) throw std::runtime_error("Special animation bank is missing");
  const auto bytes = DataStore::Get()->ReadAll(*entry);
  if (!bytes) throw std::runtime_error(bytes.error());
  Sequence bank;
  bank.modelSpace = true;
  bank.boneCount = unsigned(PlayerBoneChannels(model).size());
  bank.path = path;
  bank.slots.resize(3, 255);
  for (unsigned pitch = 0; pitch < 3; ++pitch)
    if (const auto* clip =
            FromSpecialBank(model, category, variant, *bytes, pitch)) {
      bank.slots[pitch] = unsigned(bank.clips.size());
      bank.clips.push_back(clip->sequence.clips[0]);
      bank.generatedClips.push_back(clip->sequence);
      bank.generatedClips.back().path =
          ModelName(clip->donor) + " / " + clip->donorPath;
    }
  return bank;
}

AnimationEdits::CategorySnapshot PlayerAnimations::CopyCategory(
    unsigned model, unsigned source, unsigned destination) {
  if (!model || !HasPlayerAnimationProfile(model) || source < 1 ||
      source > 10 || destination < 1 || destination > 10 ||
      source == destination)
    throw std::runtime_error(
        "Select different source and destination weapon categories");
  AnimationEdits::CategorySnapshot snapshot;
  snapshot.model = model;
  snapshot.bones = unsigned(PlayerBoneChannels(model).size());
  snapshot.source = source;
  snapshot.destination = destination;
  std::random_device random;
  do {
    snapshot.revision = (std::uint64_t(random()) << 32) | random();
  } while (!snapshot.revision);
  const auto copy = [&](unsigned action, bool opening,
                        const PlayerAnimation* motion,
                        const PlayerAnimation* reference) {
    if (!motion || !reference) return;
    const auto& from = motion->sequence;
    const auto& to = reference->sequence;
    const auto sourceFrames = from.clips[0].frames, frames = to.clips[0].frames;
    const auto impact = [](const Sequence& sequence) {
      for (const auto& event : ReadAnimationEvents(sequence, 0))
        if (event.command[0] == 2) return event.frame;
      return ~0u;
    };
    const auto sourceImpact = impact(from), targetImpact = impact(to);
    const bool align = sourceImpact > 0 && sourceImpact < sourceFrames &&
                       targetImpact > 0 && targetImpact < frames;
    const auto sample = [](unsigned f, unsigned span, unsigned duration) {
      return duration ? unsigned(std::uint64_t(f) * span / duration) : 0;
    };
    const auto target = AnimationEdits::ClipTarget(model, from, 0);
    std::vector<Pose> poses;
    for (unsigned frame = 0; frame < frames; ++frame) {
      unsigned f = sample(frame, sourceFrames - 1, frames - 1);
      if (align)
        f = frame <= targetImpact
                ? sample(frame, sourceImpact, targetImpact)
                : sourceImpact + sample(frame - targetImpact,
                                        sourceFrames - 1 - sourceImpact,
                                        frames - 1 - targetImpact);
      auto pose = Sample(from, 0, f);
      impl_->Edits().Apply(target, f, &pose);
      poses.push_back(std::move(pose));
    }
    auto sequence = Encode(model, poses, to, 0, ReadAnimationEvents(to, 0));
    // Identity bytes are outside all tracks/events. Native bank registration
    // sees the same bytes, so copied categories cannot share pose overrides.
    auto& bytes = sequence.bytes;
    const auto tail = bytes.size();
    bytes.resize(tail + 24, 0);
    bytes[tail] = 'V';
    bytes[tail + 1] = 'S';
    bytes[tail + 2] = 'C';
    bytes[tail + 3] = '1';
    bytes[tail + 4] = std::uint8_t(model);
    bytes[tail + 5] = std::uint8_t(destination);
    Word(bytes, tail + 6, action);
    bytes[tail + 8] = std::uint8_t(opening);
    for (unsigned i = 0; i < 8; ++i)
      bytes[tail + 12 + i] = std::uint8_t(snapshot.revision >> (8 * i));
    Dword(bytes, 4, unsigned(bytes.size() - 8));
    auto result = *motion;
    result.sequence = std::move(sequence);
    result.donorPath =
        std::format("Copied {} / {}", AnimationEdits::CategoryName(source),
                    motion->donorPath);
    snapshot.clips.emplace(std::pair{action, opening}, std::move(result));
  };
  for (unsigned action = 1; action <= 219; ++action) {
    if (action < 101 && !(Female(model) && IsSpellRecoverySlot(action)) &&
        !(HasNativeMotionAliases(model) && IsNativeRunSlot(action)))
      continue;
    copy(action, false, Find(model, source, action, false),
         Find(model, destination, action, false));
    if (Female(model) && destination <= 8 && action >= 172 && action <= 174)
      copy(action, true, Find(model, source, action, true),
           Find(model, destination, action, true));
  }
  for (unsigned variant = 0; variant < 4; ++variant) {
    const auto read = [&](unsigned category) {
      const auto* entry = DataStore::Get()->Find(
          std::format("OBJ/00BT{:X}B{:02X}.SEQ", category, variant));
      if (!entry) return Bytes{};
      auto bytes = DataStore::Get()->ReadAll(*entry);
      if (!bytes) throw std::runtime_error(bytes.error());
      return std::move(*bytes);
    };
    const auto from = read(source), to = read(destination);
    if (from.empty() || to.empty()) continue;
    for (unsigned pitch = 0; pitch < 3; ++pitch)
      copy(1000 + variant * 3 + pitch, false,
           FromSpecialBank(model, source, variant, from, pitch),
           FromSpecialBank(model, destination, variant, to, pitch));
  }
  AnimationEdits::ValidateCategory(snapshot);
  return snapshot;
}

Models::Sequence PlayerAnimations::ViewerFollowups(unsigned model,
                                                   unsigned category) {
  Sequence bank;
  bank.modelSpace = true;
  bank.boneCount = unsigned(PlayerBoneChannels(model).size());
  bank.slots.resize(100, 255);
  for (unsigned action = 1; action < 100; ++action) {
    if (!(Female(model) && IsSpellRecoverySlot(action)) &&
        !(HasNativeMotionAliases(model) && IsNativeRunSlot(action)))
      continue;
    if (const auto* clip = Find(model, category, action)) {
      bank.slots[action] = unsigned(bank.clips.size());
      bank.clips.push_back(clip->sequence.clips[0]);
      bank.generatedClips.push_back(clip->sequence);
      bank.generatedClips.back().path =
          ModelName(clip->donor) + " / " + clip->donorPath;
    }
  }
  return bank;
}

Models::Pose PlayerAnimations::Blend(unsigned model, const Models::Pose& from,
                                     const Models::Pose& to, float weight) {
  const auto& rig = impl_->Rig(model);
  const auto count = rig.bones.size();
  if (from.rotations.size() != count || to.rotations.size() != count ||
      from.scales.size() != count || to.scales.size() != count)
    throw std::runtime_error("Player blend skeleton mismatch");
  if (weight <= 0) return from;
  if (weight >= 1) return to;
  auto result = from;
  std::vector<Matrix> a(count), b(count), blended(count);
  for (unsigned bone = 0; bone < count; ++bone) {
    a[bone] = Rotation(from.rotations[bone]);
    b[bone] = Rotation(to.rotations[bone]);
    const auto parent = rig.bones[bone].parent;
    if (bone != 0) {
      if (parent >= bone) throw std::runtime_error("Invalid player hierarchy");
      a[bone] = Multiply(a[parent], a[bone]);
      b[bone] = Multiply(b[parent], b[bone]);
    }
    // Blend model-space orientations, then recover local rotations. This
    // avoids counter-rotating parent/child Euler frames sending limbs through
    // a half-turn even when both endpoint poses face the same way.
    blended[bone] = BlendOrientation(a[bone], b[bone], weight);
    const auto local =
        bone == 0 ? blended[bone]
                  : Multiply(Transpose(blended[parent]), blended[bone]);
    result.rotations[bone] =
        ContinuousBranch(Euler(local), from.rotations[bone]);
    result.scales[bone] =
        from.scales[bone] * (1 - weight) + to.scales[bone] * weight;
  }
  result.translation =
      from.translation * (1 - weight) + to.translation * weight;
  return result;
}
}  // namespace VS::Content
