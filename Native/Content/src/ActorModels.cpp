#include "Content/ActorModels.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <stdexcept>
#include <string_view>
#include <utility>

#include "Content/DataStore.hpp"
#include "Content/PlayerAnimations.hpp"
#include "Content/PlayerModels.hpp"
#include "Platform/App.hpp"

namespace VS::Content::Models {
namespace {

// Checked on-disk readers. Layout provenance: Content/ActorAssets.c,
// Actors/Skeleton.h, Actors/Animation.c (func_800AD008) and
// Actors/SequencePlayback.c (func_800AFDE8). See README for format references.
class Reader {
 public:
  explicit Reader(std::span<const std::uint8_t> bytes) : bytes_(bytes) {}
  void Check(std::size_t p, std::size_t n) const {
    if (p > bytes_.size() || n > bytes_.size() - p)
      throw std::runtime_error(
          std::format("Truncated asset at 0x{:X} ({} bytes requested)", p, n));
  }
  unsigned U8(std::size_t p) const {
    Check(p, 1);
    return bytes_[p];
  }
  unsigned U16(std::size_t p) const { return U8(p) | (U8(p + 1) << 8); }
  std::uint32_t U32(std::size_t p) const {
    return U16(p) | (std::uint32_t(U16(p + 2)) << 16);
  }
  int S16(std::size_t p) const { return static_cast<std::int16_t>(U16(p)); }
  int S32(std::size_t p) const { return static_cast<std::int32_t>(U32(p)); }
  int Big(std::size_t p) const {
    return static_cast<std::int16_t>((U8(p) << 8) | U8(p + 1));
  }
  Vec3 Vector(std::size_t p) const {
    return {float(Big(p)), float(Big(p + 2)), float(Big(p + 4))};
  }

 private:
  std::span<const std::uint8_t> bytes_;
};

const Content::DataStore& Store() {
  const auto* store = Content::DataStore::Get();
  if (!store)
    throw std::runtime_error("Open an extracted asset directory first.");
  return *store;
}

std::vector<std::uint8_t> ReadFile(const std::string& path) {
  const auto& store = Store();
  const auto* entry = store.Find(path);
  if (!entry) throw std::runtime_error("Asset not in files.tsv: " + path);
  if (entry->size > 16 * 1024 * 1024)
    throw std::runtime_error("Model/sequence exceeds size limit: " + path);
  auto bytes = store.ReadAll(*entry);
  if (!bytes) throw std::runtime_error(bytes.error());
  return std::move(*bytes);
}

Texture ReadTexture(std::span<const std::uint8_t> bytes, std::size_t p) {
  Reader r(bytes);
  if (r.U32(p) == 4)
    throw std::runtime_error(
        "Shared texture requires loading its source model");
  const unsigned format = r.U8(p + 4), colors = r.U8(p + 7);
  if ((format != 1 && format != 16) || colors == 0)
    throw std::runtime_error("Unsupported SHP texture format");
  Texture t;
  const unsigned storedWidth = r.U8(p + 5) * 2;
  t.width = storedWidth * (format == 16 ? 2 : 1);
  t.height = r.U8(p + 6) * 2;
  if (!t.width || !t.height) throw std::runtime_error("Empty SHP texture");
  const std::size_t pixels = p + 8 + colors * 4;
  r.Check(pixels, std::size_t(storedWidth) * t.height);
  for (unsigned palette = 0; palette < 2; ++palette) {
    auto& out = t.palettes[palette];
    out.resize(std::size_t(t.width) * t.height);
    for (std::size_t i = 0; i < out.size(); ++i) {
      unsigned index = r.U8(pixels + (format == 16 ? i / 2 : i));
      if (format == 16) index = (index >> ((i & 1) * 4)) & 15;
      if (index >= colors) continue;
      const unsigned c = r.U16(p + 8 + (palette * colors + index) * 2);
      if (c == 0) continue;
      const auto expand = [](unsigned v) { return (v << 3) | (v >> 2); };
      out[i] = 0xFF000000u | (expand(c & 31) << 16) |
               (expand((c >> 5) & 31) << 8) | expand((c >> 10) & 31);
    }
  }
  return t;
}

Vec3 Track(const Reader& r, std::size_t p, Vec3 initial, unsigned skip,
           unsigned frame, bool rotation) {
  p += skip;
  Vec3 delta;
  unsigned next = 0;
  for (unsigned f = 1; f <= frame; ++f) {
    while (next < f) {
      unsigned flags = r.U8(p++);
      if (flags == 0) return initial;
      const unsigned mask = (flags & 0xE0) ? 31 : 3;
      const unsigned run = flags & mask;
      next += run + 1;
      if (run == mask) next += r.U8(p++);
      if ((flags & 0xE0) == 0) {
        flags <<= 3;
        const int packed = r.Big(p);
        p += 2;
        int value = packed >> 3;
        if (packed & 4) {
          delta.x = float(value);
          flags &= 0x60;
          if (packed & 3) {
            value = r.Big(p);
            p += 2;
          }
        }
        if (packed & 2) {
          delta.y = float(value);
          flags &= 0xA0;
          if (packed & 1) {
            value = r.Big(p);
            p += 2;
          }
        }
        if (packed & 1) {
          delta.z = float(value);
          flags &= 0xC0;
        }
      }
      const auto byte = [&] {
        return float(static_cast<std::int8_t>(r.U8(p++)));
      };
      if (flags & 0x80) delta.x = byte();
      if (flags & 0x40) delta.y = byte();
      if (flags & 0x20) delta.z = byte();
    }
    initial = initial + delta;
    const auto wrap = [rotation](float v) {
      const auto bits = static_cast<std::uint16_t>(static_cast<int>(v));
      return rotation ? float(bits & 8191)
                      : float(static_cast<std::int16_t>(bits));
    };
    initial = {wrap(initial.x), wrap(initial.y), wrap(initial.z)};
  }
  return initial;
}

struct MeshLayout {
  std::size_t base, end;
  unsigned groups, groupsHeader, verticesHeader, facesHeader;
  std::array<unsigned, 3> faces;
};
void ReadMesh(const Reader& r, Model* model, const MeshLayout& layout) {
  auto& m = *model;
  const auto section = [&](unsigned header, std::size_t n) {
    const std::size_t p = layout.base + r.U32(header);
    if (p > layout.end || n > layout.end - p)
      throw std::runtime_error("Invalid SHP section offset");
    return p;
  };
  const std::size_t gp = section(layout.groupsHeader, layout.groups * 4);
  const unsigned vertices = r.U16(gp + (layout.groups - 1) * 4 + 2);
  if (vertices == 0 || vertices > 65535)
    throw std::runtime_error("Invalid SHP vertex count");
  const std::size_t vp = section(layout.verticesHeader, vertices * 8);
  unsigned previous = 0;
  for (unsigned g = 0; g < layout.groups; ++g) {
    const unsigned bone = r.U16(gp + g * 4), end = r.U16(gp + g * 4 + 2);
    if (bone >= m.bones.size() || end < previous || end > vertices)
      throw std::runtime_error("Invalid SHP vertex group");
    for (unsigned i = previous; i < end; ++i) {
      const std::size_t p = vp + i * 8;
      m.vertices.push_back(
          {{float(r.S16(p)), float(r.S16(p + 2)), float(r.S16(p + 4))}, bone});
    }
    previous = end;
  }
  std::size_t p = section(layout.facesHeader, 0);
  const unsigned faces = layout.faces[0] + layout.faces[1] + layout.faces[2];
  if (faces > 65535) throw std::runtime_error("Too many SHP polygons");
  // Some SHPs store all faces in the Gouraud layout; inspect the first packet.
  const bool colored = r.U8(p) != 0x24 && r.U8(p) != 0x2C;
  for (unsigned f = 0; f < faces; ++f) {
    const unsigned type = r.U8(p + (colored ? 11 : 0));
    const bool quad = type == 0x2C || type == 0x3C;
    if (type != (colored ? (quad ? 0x3C : 0x34) : (quad ? 0x2C : 0x24)))
      throw std::runtime_error("Unsupported SHP polygon packet");
    const unsigned count = quad ? 4 : 3;
    const unsigned size = colored ? (quad ? 32 : 24) : (quad ? 20 : 16);
    if (p > layout.end || size > layout.end - p)
      throw std::runtime_error("Polygon exceeds SHP model section");
    std::array<Corner, 4> c;
    for (unsigned j = 0; j < count; ++j) {
      const unsigned index = r.U16(p + (colored ? 0 : 4) + j * 2);
      if (index % 4 != 0 || index / 4 >= vertices)
        throw std::runtime_error("Invalid SHP polygon vertex");
      c[j].vertex = index / 4;
      const unsigned uvCorner = quad ? j : (j + 1) % 3;
      const unsigned uv = colored
                              ? (quad ? 24 + uvCorner * 2
                                      : (uvCorner == 0 ? 6 : 18 + uvCorner * 2))
                              : (quad ? 12 : 10) + uvCorner * 2;
      c[j].u = float(r.U8(p + uv));
      c[j].v = float(r.U8(p + uv + 1));
      if (colored)
        c[j].color = {float(r.U8(p + 8 + j * 4)), float(r.U8(p + 9 + j * 4)),
                      float(r.U8(p + 10 + j * 4))};
    }
    const bool special = f >= layout.faces[0] + layout.faces[1];
    const bool doubleSided = special && (r.U8(p + (colored ? 19 : 2)) & 1);
    m.triangles.push_back({{c[0], c[1], c[2]}, doubleSided});
    if (quad) m.triangles.push_back({{c[1], c[3], c[2]}, doubleSided});
    p += size;
  }
}

}  // namespace

Model ParseModel(std::span<const std::uint8_t> bytes) {
  Reader r(bytes);
  if (r.U32(0) != 0x00313048) throw std::runtime_error("Not an H01 SHP model");
  Model m;
  const unsigned bones = r.U8(4), groups = r.U8(5);
  if (bones == 0 || bones > 42 || groups == 0 || groups > bones)
    throw std::runtime_error("Invalid SHP bone/group count");
  const std::size_t modelEnd = std::size_t(248) + r.U32(244);
  r.Check(248, r.U32(244));
  if (modelEnd < 312 + bones * 16)
    throw std::runtime_error("SHP model section is too small");
  for (unsigned i = 0; i < bones; ++i) {
    const std::size_t p = 312 + i * 16;
    const unsigned parent = r.U8(p + 4);
    if (i != 0 && parent >= i)
      throw std::runtime_error("Cyclic or unordered SHP skeleton");
    m.bones.push_back(
        {r.S32(p), parent, r.U8(p + 6), r.U8(p + 7), r.U8(p + 8)});
  }
  for (unsigned i = 0; i < 12; ++i) {
    m.bankLbas[i] = r.U32(124 + 4 * i);
    m.bankSectors[i] = r.U16(172 + 2 * i) >> 11;
  }
  ReadMesh(
      r, &m,
      {248, modelEnd, groups, 300, 304, 308, {r.U16(6), r.U16(8), r.U16(10)}});
  r.Check(modelEnd + 8, r.U32(modelEnd + 4));
  const unsigned embeddedSize = r.U32(modelEnd + 4);
  if (embeddedSize != 0) {
    // The SHP owns a compact bank with no standalone SEQ envelope. Supply the
    // eight-byte envelope, retaining the bank-relative map/data offsets.
    const unsigned slots = r.U32(modelEnd);
    if (slots == 0 || slots > 65535)
      throw std::runtime_error("Invalid embedded SHP animation slot count");
    std::vector<std::uint8_t> sequence(8 + embeddedSize);
    sequence[0] = std::uint8_t(slots);
    sequence[1] = std::uint8_t(slots >> 8);
    sequence[2] = std::uint8_t(bones);
    for (unsigned byte = 0; byte < 4; ++byte)
      sequence[4 + byte] = std::uint8_t(embeddedSize >> (byte * 8));
    std::copy_n(bytes.begin() + modelEnd + 8, embeddedSize,
                sequence.begin() + 8);
    m.embeddedSequence = ParseSequence(sequence);
    m.embeddedSequence->embedded = true;
  }
  const std::size_t texture = modelEnd + 8 + r.U32(modelEnd + 4);
  // A shared texture is resolved by LoadModel; the geometry remains usable.
  if (r.U32(texture) != 4) m.texture = ReadTexture(bytes, texture);
  return m;
}

Equipment ParseEquipment(std::span<const std::uint8_t> bytes) {
  Reader r(bytes);
  if (r.U32(0) != 0x00313048) throw std::runtime_error("Not an H01 WEP model");
  Equipment equipment;
  auto& model = equipment.model;
  const unsigned bones = r.U8(4), groups = r.U8(5);
  const std::size_t end = std::size_t(16) + r.U32(12);
  r.Check(16, r.U32(12));
  if (!bones || bones > 4 || !groups || groups > bones || end < 80 ||
      std::size_t(16) + r.U32(64) != end)
    throw std::runtime_error("Invalid WEP skeleton or section bounds");
  for (unsigned bone = 0; bone < bones; ++bone) {
    const auto p = std::size_t(16) + bone * 16;
    const unsigned parent = r.U8(p + 4);
    if (bone && parent >= bone)
      throw std::runtime_error("Invalid WEP skeleton parent");
    model.bones.push_back(
        {r.S32(p), parent, r.U8(p + 6), r.U8(p + 7), r.U8(p + 8)});
  }
  ReadMesh(r, &model,
           {16, end, groups, 68, 72, 76, {r.U16(6), r.U16(8), r.U16(10)}});
  // WEP palettes share a fixed prefix, then have seven material-specific
  // suffixes. Native _loadMaterialPalette uses the same layout.
  const unsigned colors = r.U8(end + 7);
  if (r.U8(end + 4) != 1 || (colors != 48 && colors != 96))
    throw std::runtime_error("Unsupported WEP texture format");
  auto& texture = model.texture;
  texture.width = r.U8(end + 5) * 2;
  texture.height = r.U8(end + 6) * 2;
  if (!texture.width || !texture.height)
    throw std::runtime_error("Empty WEP texture");
  const unsigned common = colors / 3, material = common * 2;
  const auto paletteStart = end + 8;
  const auto pixels = paletteStart + (common + material * 7) * 2;
  const auto pixelCount = std::size_t(texture.width) * texture.height;
  r.Check(pixels, pixelCount + bones * 8);
  for (unsigned palette = 0; palette < 2; ++palette) {
    auto& output = texture.palettes[palette];
    output.resize(pixelCount);
    for (std::size_t pixel = 0; pixel < pixelCount; ++pixel) {
      const unsigned index = r.U8(pixels + pixel);
      // Some unused NPC sheets reference palette entries absent from the
      // file. Match SHP decoding and leave those texels transparent.
      if (index >= colors) continue;
      const auto offset =
          index < common ? index : common + palette * material + index - common;
      const unsigned color = r.U16(paletteStart + offset * 2);
      if (!color) continue;
      const auto expand = [](unsigned v) { return (v << 3) | (v >> 2); };
      output[pixel] = 0xFF000000u | (expand(color & 31) << 16) |
                      (expand((color >> 5) & 31) << 8) |
                      expand((color >> 10) & 31);
    }
  }
  equipment.pose.rotations.resize(bones);
  equipment.pose.scales.resize(bones, {1, 1, 1});
  for (unsigned bone = 1; bone < bones; ++bone) {
    const auto p = pixels + pixelCount + bone * 8;
    equipment.pose.rotations[bone] = {
        float(r.S16(p) * 2), float(r.S16(p + 2) * 2), float(r.S16(p + 4) * 2)};
  }
  return equipment;
}

Equipment LoadEquipment(unsigned id) {
  if (!id || id > 255) throw std::runtime_error("Invalid equipment model ID");
  const auto path = std::format("OBJ/{:02X}.WEP", id);
  auto equipment = ParseEquipment(ReadFile(path));
  equipment.model.id = id;
  equipment.model.path = path;
  return equipment;
}

std::vector<EquipmentChoice> EquipmentChoices(bool shields) {
  const auto& store = Store();
  const std::string path = shields ? "MENU/SHIELD.SYD" : "MENU/BLADE.SYD";
  if (!store.Find(path)) return {};
  const auto bytes = ReadFile(path);
  Reader r(bytes);
  const auto start = r.U32(8);
  const unsigned count = shields ? 17 : 96, stride = shields ? 8 : 16;
  r.Check(start, count * stride);
  const auto names = store.Find("MENU/ITEMNAME.BIN")
                         ? ReadFile("MENU/ITEMNAME.BIN")
                         : std::vector<std::uint8_t>{};
  std::vector<EquipmentChoice> choices;
  for (unsigned item = 1; item < count; ++item) {
    const auto p = std::size_t(start) + item * stride;
    const unsigned id = r.U8(p + 1);
    if (r.U8(p) != item || !id ||
        !store.Find(std::format("OBJ/{:02X}.WEP", id)))
      continue;
    std::string name;
    const auto offset = std::size_t(shields ? item + 126 : item) * 24;
    if (offset <= names.size() && 24 <= names.size() - offset)
      for (unsigned j = 0; j < 24; ++j) {
        const auto c = names[offset + j];
        if (c == 0xE7) break;
        if (c < 10)
          name += char('0' + c);
        else if (c < 36)
          name += char('A' + c - 10);
        else if (c < 62)
          name += char('a' + c - 36);
        else if (c == 0x8F)
          name += ' ';
        else if (c == 0xA7)
          name += '-';
        else if (c == 0xFA && j + 1 < 24) {
          name += ' ';
          ++j;
        } else
          name += '?';
      }
    if (name.empty()) name = shields ? "Shield" : "Weapon";
    choices.push_back({id, std::format("{} / {:02X}.WEP", name, id)});
  }
  return choices;
}

int EquipmentBone(const Model& model, bool shield) {
  const unsigned tag = shield ? 0xF1 : 0xF0;
  for (unsigned bone = 0; bone < model.bones.size(); ++bone)
    if (model.bones[bone].tag == tag) return int(bone);
  if (Content::HasPlayerAnimationProfile(model.id)) {
    const int bone = Content::PlayerBoneForChannel(model.id, shield ? 23 : 22);
    if (bone >= 0 && std::size_t(bone) < model.bones.size()) return bone;
  }
  return -1;
}

Sequence ParseSequence(std::span<const std::uint8_t> bytes) {
  Reader r(bytes);
  Sequence s;
  const unsigned slots = r.U16(0);
  s.boneCount = r.U8(2);
  if (s.boneCount > 42) throw std::runtime_error("Invalid SEQ bone count");
  const std::size_t declaredEnd = std::size_t(8) + r.U32(4);
  // Standalone SEQs declare a word-aligned allocation size; the final 0-3
  // padding bytes are not necessarily stored in the disc file. Never invent
  // readable bytes for that padding: all tracks remain bounded by the file.
  if (declaredEnd > bytes.size() && declaredEnd - bytes.size() > 3)
    throw std::runtime_error("Truncated SEQ payload");
  const std::size_t end = std::min(declaredEnd, bytes.size());
  const std::size_t map = std::size_t(8) + r.U32(12),
                    data = std::size_t(8) + r.U32(8);
  const unsigned stride = s.boneCount * 4 + 10;
  if (map < 16 || map > end || slots > end - map || data < map + slots ||
      data >= end || (map - 16) % stride)
    throw std::runtime_error("Invalid SEQ header/map/data offsets");
  s.dataOffset = static_cast<unsigned>(data);
  const auto count = (map - 16) / stride;
  if (count == 0 || count > 255)
    throw std::runtime_error("Invalid SEQ animation count");
  for (std::size_t i = 0; i < count; ++i) {
    const std::size_t p = 16 + i * stride;
    Clip c;
    c.frames = r.U16(p);
    c.base = r.U8(p + 2);
    c.scaleFlags = r.U8(p + 3);
    if (c.frames == 0 || c.frames > 32767 || (c.base != 255 && c.base >= count))
      throw std::runtime_error("Invalid SEQ clip duration/base pose");
    c.events = r.U16(p + 4);
    c.translation = r.U16(p + 6);
    c.rootMotion = r.U16(p + 8);
    for (unsigned b = 0; b < s.boneCount; ++b) {
      c.rotations.push_back(r.U16(p + 10 + b * 2));
      c.scales.push_back(r.U16(p + 10 + s.boneCount * 2 + b * 2));
    }
    s.clips.push_back(std::move(c));
  }
  for (unsigned i = 0; i < slots; ++i) {
    const unsigned id = r.U8(map + i);
    if (id != 255 && id >= count)
      throw std::runtime_error("Invalid SEQ animation slot");
    s.slots.push_back(id);
  }
  s.bytes.assign(bytes.begin(), bytes.begin() + end);
  return s;
}

Pose Sample(const Sequence& sequence, unsigned clip, unsigned frame) {
  if (!sequence.generatedClips.empty())
    return Sample(sequence.generatedClips.at(clip), 0, frame);
  if (clip >= sequence.clips.size())
    throw std::runtime_error("Animation ID out of range");
  const auto& c = sequence.clips[clip];
  const auto& base = c.base == 255 ? c : sequence.clips[c.base];
  if (c.base != 255 && base.base != 255)
    throw std::runtime_error("SEQ base pose references another base pose");
  frame = std::min(frame, c.frames - 1);
  Reader r(sequence.bytes);
  const auto address = [&](unsigned offset, unsigned n) {
    const auto p = std::size_t(sequence.dataOffset) + offset;
    r.Check(p, n);
    return p;
  };
  Pose pose;
  pose.translation = Track(r, address(c.translation, 0),
                           r.Vector(address(base.translation, 6)) * 2,
                           c.base == 255 ? 6 : 0, frame, false) *
                     0.5f;
  for (unsigned b = 0; b < sequence.boneCount; ++b) {
    const Vec3 initial = r.Vector(address(base.rotations[b], 6)) * 2;
    pose.rotations.push_back(Track(r, address(c.rotations[b], 0), initial,
                                   c.base == 255 ? 6 : 0, frame, true));
    Vec3 scale{64, 64, 64};
    unsigned skip = 0;
    if (base.scaleFlags & 1) {
      const auto p = address(base.scales[b], 3);
      if (r.U8(p) == 254 && r.U8(p + 1) == 1) {
        scale = r.Vector(p + 2);
        skip = 8;
      } else {
        scale = {float(r.U8(p)), float(r.U8(p + 1)), float(r.U8(p + 2))};
        skip = 3;
      }
    }
    if (c.scaleFlags & 2)
      scale = Track(r, address(c.scales[b], 0), scale, c.base == 255 ? skip : 0,
                    frame, false);
    pose.scales.push_back(scale * (1.0f / 64));
  }
  return pose;
}

Pose Sample(const Model& model, const Sequence& sequence, unsigned clip,
            unsigned frame) {
  auto pose = Sample(sequence, clip, frame);
  if (sequence.boneCount != model.bones.size())
    throw std::runtime_error("Model/sequence skeleton mismatch");
  if (sequence.modelSpace) return pose;
  if (model.id == 5 && model.bones.size() == 32 && !sequence.embedded) {
    // Tia's standalone banks retain the 28-channel humanoid ordering. Her SHP
    // interleaves clothing branches and omits the humanoid hair/helper joints.
    const auto source = pose;
    const auto bind =
        model.embeddedSequence ? Sample(*model.embeddedSequence, 0, 0) : pose;
    constexpr std::array<int, 32> bodyChannels{
        0,  1,  2,  -1, -1, -1, 3,  4,  5,  6,  7,  -1, -1, -1, 8,  9,
        10, 11, 12, -1, -1, -1, 16, 17, 18, 19, -1, 22, 23, 24, 25, 27};
    for (unsigned bone = 0; bone < bodyChannels.size(); ++bone) {
      const int channel = bodyChannels[bone];
      pose.rotations[bone] =
          channel < 0 ? bind.rotations[bone] : source.rotations[channel];
      pose.scales[bone] =
          channel < 0 ? bind.scales[bone] : source.scales[channel];
    }
  } else if (model.id == 0xA9 && model.bones.size() == 30) {
    // Extended Samantha adds the right forearm/helper before the leg channels;
    // the banks retain the original 28-channel Samantha ordering. The new arm
    // uses the mirrored left-arm pose instead of unrelated leg/head tracks.
    const auto source = pose;
    for (unsigned bone = 13; bone < 30; ++bone) {
      pose.rotations[bone] = source.rotations[bone - 2];
      pose.scales[bone] = source.scales[bone - 2];
    }
    for (const auto [target, from] :
         {std::pair{11u, 9u}, std::pair{12u, 10u}, std::pair{19u, 16u}}) {
      const auto r = source.rotations[from];
      pose.rotations[target] = {-r.x, -r.y, r.z};
      pose.scales[target] = source.scales[from];
    }
  }
  return pose;
}

Model LoadModel(unsigned id) {
  const auto path = std::format("OBJ/{:02X}.SHP", id);
  auto bytes = ReadFile(path);
  Model m = ParseModel(bytes);
  m.id = id;
  m.path = path;
  if (m.embeddedSequence) m.embeddedSequence->path = path + "#embedded";
  if (m.texture.width == 0) {
    Reader r(bytes);
    auto textureOffset = [](const Reader& rd) {
      const std::size_t end = std::size_t(248) + rd.U32(244);
      return end + 8 + rd.U32(end + 4);
    };
    unsigned source = r.U32(textureOffset(r) + 4);
    std::vector<unsigned> visited{id};
    for (;;) {
      if (source > 255 || std::ranges::find(visited, source) != visited.end())
        throw std::runtime_error("Cyclic/invalid shared SHP texture");
      visited.push_back(source);
      auto shared = ReadFile(std::format("OBJ/{:02X}.SHP", source));
      Reader sr(shared);
      const auto offset = textureOffset(sr);
      if (sr.U32(offset) != 4) {
        m.texture = ReadTexture(shared, offset);
        break;
      }
      source = sr.U32(offset + 4);
    }
  }
  return m;
}

Sequence LoadSequence(const std::string& path) {
  auto s = ParseSequence(ReadFile(path));
  s.path = path;
  return s;
}

Sequence LoadSequence(const Model& model, const BankChoice& bank,
                      const AnimationEdits::Library* edits) {
  if (!bank.problem.empty()) throw std::runtime_error(bank.problem);
  if (bank.shared) {
    PlayerAnimations animations(edits);
    auto sequence = animations.ViewerShared(model.id, ReadFile(bank.path));
    sequence.path = bank.path;
    return sequence;
  }
  if (bank.playable) {
    PlayerAnimations animations(edits);
    if (bank.categoryFollowups)
      return animations.ViewerFollowups(model.id, unsigned(bank.category));
    if (bank.specialVariant >= 0)
      return animations.ViewerSpecial(model.id, unsigned(bank.category),
                                      unsigned(bank.specialVariant));
    return animations.ViewerBank(model.id, unsigned(bank.category),
                                 bank.initialAttack);
  }
  if (bank.embedded) {
    if (!model.embeddedSequence)
      throw std::runtime_error("Model has no embedded animation bank");
    return *model.embeddedSequence;
  }
  return LoadSequence(bank.path);
}

Pose DefaultPose(const Model& model) {
  if (model.embeddedSequence) {
    const auto& sequence = *model.embeddedSequence;
    const auto slot = sequence.slots.empty() ? 0u : sequence.slots.front();
    if (slot == 255) throw std::runtime_error("Embedded model pose is missing");
    return Sample(model, sequence, slot, 0);
  }
  Pose pose;
  pose.rotations.resize(model.bones.size());
  pose.scales.resize(model.bones.size(), {1, 1, 1});
  return pose;
}

unsigned DefaultBank(std::span<const BankChoice> banks) {
  for (unsigned i = 0; i < banks.size(); ++i)
    if (banks[i].problem.empty() && banks[i].embedded) return i;
  for (unsigned i = 0; i < banks.size(); ++i)
    if (banks[i].problem.empty() && banks[i].path.ends_with("_COM.SEQ"))
      return i;
  for (unsigned i = 0; i < banks.size(); ++i)
    if (banks[i].problem.empty() && banks[i].category >= 0) return i;
  for (unsigned i = 0; i < banks.size(); ++i)
    if (banks[i].problem.empty()) return i;
  return 0;
}

std::vector<BankChoice> BanksFor(const Model& model) {
  static constexpr std::array names{
      "Common",          "Dagger",    "Sword",   "Great sword",
      "Axe / mace",      "Great axe", "Staff",   "Heavy mace",
      "Polearm / spear", "Crossbow",  "Unarmed", "Reserved"};
  const auto& store = Store();
  std::vector<BankChoice> choices;
  if (model.embeddedSequence)
    choices.push_back({"Embedded model pose / " + model.path,
                       model.embeddedSequence->path, "", -1, true});
  const std::string common = std::format("OBJ/{:02X}_COM.SEQ", model.id);
  if (store.Find(common))
    choices.push_back({"Common / " + common, common, "", -1});
  for (int i = 0; i < 12; ++i) {
    BankChoice b;
    b.category = i;
    b.label = std::format("{}: {}", i, names[i]);
    const auto* entry = store.FindBySector(model.bankLbas[i]);
    if (!model.bankSectors[i])
      b.problem =
          "MISSING: model declares zero sectors for this weapon category.";
    else if (!entry || entry->lba != model.bankLbas[i] ||
             !entry->path.ends_with(".SEQ"))
      b.problem =
          "Bank is declared, but its SEQ file is absent from the extracted "
          "manifest.";
    else if (entry->SectorCount() != model.bankSectors[i])
      b.problem = "SEQ sector count differs from the SHP header.";
    else
      b.path = entry->path;
    b.label += b.problem.empty() ? " / " + b.path : " / MISSING";
    choices.push_back(std::move(b));
  }
  const std::string prefix = std::format("OBJ/{:02X}", model.id);
  for (const auto& entry : store.Entries()) {
    if (entry.path.starts_with(prefix) && entry.path.ends_with(".SEQ") &&
        std::ranges::none_of(
            choices, [&](const auto& b) { return b.path == entry.path; }))
      choices.push_back({"Other / " + entry.path, entry.path, "", -1});
  }
  if (HasPlayerAnimationProfile(model.id)) {
    choices.push_back({"Playable: completed common actions", "Playable/Common",
                       "", 0, false, true});
    for (int category = 1; category <= 10; ++category) {
      choices.push_back({std::format("Playable: completed {}", names[category]),
                         "Playable/" + std::to_string(category), "", category,
                         false, true});
      choices.push_back(
          {std::format("Playable: completed {} / follow-up attacks",
                       names[category]),
           "Playable/" + std::to_string(category) + "/follow-up", "", category,
           false, true, false});
      if (model.id == 3 || model.id == 5 || model.id == 10 || model.id == 11)
        choices.push_back(
            {std::format("Playable: {} / unarmed follow-ups", names[category]),
             "Playable/Followups", "", category, false, true, false, false, -1,
             true});
      for (int variant = 0; variant < 4; ++variant)
        if (store.Find(
                std::format("OBJ/00BT{:X}B{:02X}.SEQ", category, variant)))
          choices.push_back(
              {std::format("Playable: {} special actions / variant {}",
                           names[category], variant),
               "Playable/Special", "", category, false, true, false, false,
               variant});
    }
    for (const auto& entry : store.Entries())
      if (entry.path.starts_with("OBJ/") && entry.path.ends_with(".ESQ"))
        choices.push_back({"Playable: shared spell / item / " + entry.path,
                           entry.path, "", -1, false, true, false, true});
  }
  return choices;
}

std::vector<unsigned> AvailableModels() {
  std::vector<unsigned> ids;
  for (unsigned id = 0; id < 256; ++id)
    if (Store().Find(std::format("OBJ/{:02X}.SHP", id))) ids.push_back(id);
  return ids;
}

std::string ModelName(unsigned id) {
  const char* name = "Model";
  for (const auto& model : Content::kKnownModels)
    if (unsigned(model.id) == id) {
      name = model.name;
      break;
    }
  return std::format("{} ({:02X}.SHP)", name, id);
}

std::filesystem::path FindAssets() {
  std::vector<std::filesystem::path> candidates;
  if (auto user = Platform::UserDataDir())
    candidates.push_back(*user / "assets");
  const auto exe = Platform::ExecutableDir();
  candidates.push_back(exe / "data");
  candidates.push_back(exe / ".." / ".." / "Native" / "data");
  candidates.push_back(std::filesystem::current_path() / "Native" / "data");
  for (const auto& path : candidates)
    if (std::filesystem::is_regular_file(path / "files.tsv")) return path;
  return {};
}

}  // namespace VS::Content::Models
