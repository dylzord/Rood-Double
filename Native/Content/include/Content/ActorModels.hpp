#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace VS::Content::AnimationEdits {
class Library;
}
namespace VS::Content::Models {

struct Vec3 {
  float x = 0, y = 0, z = 0;
  Vec3 operator+(Vec3 b) const { return {x + b.x, y + b.y, z + b.z}; }
  Vec3 operator-(Vec3 b) const { return {x - b.x, y - b.y, z - b.z}; }
  Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
};

struct Bone {
  int length = 0;
  unsigned parent = 0, tag = 0, limb = 0, auxiliary = 0;
};
struct Vertex {
  Vec3 position;
  unsigned bone = 0;
};
struct Corner {
  unsigned vertex = 0;
  float u = 0, v = 0;
  Vec3 color{128, 128, 128};
};
struct Triangle {
  std::array<Corner, 3> corners;
  bool doubleSided = false;
};
struct Texture {
  unsigned width = 0, height = 0;
  std::array<std::vector<std::uint32_t>, 2> palettes;
};
struct Clip {
  unsigned frames = 0, base = 255, scaleFlags = 0;
  unsigned events = 0, translation = 0;
  unsigned rootMotion = 0;
  std::vector<unsigned> rotations, scales;
};
struct Sequence {
  std::string path;
  unsigned boneCount = 0, dataOffset = 0;
  std::vector<std::uint8_t> bytes;
  std::vector<Clip> clips;
  std::vector<unsigned> slots;
  bool embedded = false;
  bool modelSpace = false;
  std::vector<Sequence> generatedClips;
};
struct Model {
  unsigned id = 0;
  std::string path;
  std::vector<Bone> bones;
  std::vector<Vertex> vertices;
  std::vector<Triangle> triangles;
  Texture texture;
  std::array<unsigned, 12> bankLbas{}, bankSectors{};
  std::optional<Sequence> embeddedSequence;
};
struct Pose {
  std::vector<Vec3> rotations, scales;
  Vec3 translation;
};
struct Equipment {
  Model model;
  Pose pose;
};
struct EquipmentChoice {
  unsigned id = 0;
  std::string label;
};
struct BankChoice {
  std::string label, path, problem;
  int category = -1;
  bool embedded = false;
  bool playable = false;
  bool initialAttack = true;
  bool shared = false;
  int specialVariant = -1;
  bool categoryFollowups = false;
};

// These parsers own their data and never construct the game's global actors.
// Malformed input raises std::runtime_error with a diagnostic.
Model ParseModel(std::span<const std::uint8_t> bytes);
Equipment ParseEquipment(std::span<const std::uint8_t> bytes);
Equipment LoadEquipment(unsigned id);
std::vector<EquipmentChoice> EquipmentChoices(bool shields);
int EquipmentBone(const Model& model, bool shield);
Sequence ParseSequence(std::span<const std::uint8_t> bytes);
Pose Sample(const Sequence& sequence, unsigned clip, unsigned frame);
Pose Sample(const Model& model, const Sequence& sequence, unsigned clip,
            unsigned frame);
Model LoadModel(unsigned id);
Sequence LoadSequence(const std::string& path);
Sequence LoadSequence(const Model& model, const BankChoice& bank,
                      const AnimationEdits::Library* edits = nullptr);
Pose DefaultPose(const Model& model);
unsigned DefaultBank(std::span<const BankChoice> banks);
std::vector<BankChoice> BanksFor(const Model& model);
std::vector<unsigned> AvailableModels();
std::filesystem::path FindAssets();
std::string ModelName(unsigned id);

}  // namespace VS::Content::Models
