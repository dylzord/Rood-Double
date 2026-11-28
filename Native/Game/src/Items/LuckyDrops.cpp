#include "Items/LuckyDrops.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <optional>

#include "Content/DataStore.hpp"
#include "Items/BladeFamilies.hpp"
#include "Legacy/Psx.h"

extern "C" {
#include "Audio/Seq/Channel.h"
#include "Core/Random.h"
#include "Items/Inventory.h"
#include "Items/Loot.h"
}

namespace {
using Blade = std::array<std::uint8_t, 16>;
using Armor = std::array<std::uint8_t, 8>;
struct Catalog {
  std::array<Blade, 96> blades{};
  std::array<Armor, 17> shields{};
  std::array<Armor, 81> armor{};
  std::array<std::array<char, 24>, 512> names{};
};
std::optional<Catalog> catalog;
bool enabled = false;
constexpr int kDamascus = 7;

template <typename Rows>
bool ReadRows(const VS::Content::DataStore& store, const char* path,
              Rows& rows) {
  const auto* entry = store.Find(path);
  if (!entry) return false;
  const auto bytes = store.ReadAll(*entry);
  if (!bytes || bytes->size() < 12) return false;
  std::uint32_t offset = 0;
  for (int i = 0; i < 4; ++i)
    offset |= static_cast<std::uint32_t>((*bytes)[8 + i]) << (8 * i);
  if (offset < 12 || offset > bytes->size() ||
      sizeof(rows) > bytes->size() - offset)
    return false;
  std::memcpy(rows.data(), bytes->data() + offset, sizeof(rows));
  return true;
}

int TierIncrease(int roll) {
  if (roll == 0) return 2;
  return roll == 1 || roll == 2 ? 1 : 0;
}

template <typename Rows>
int HigherTier(const Rows& rows, int id, int category, int increase) {
  while (increase-- > 0 && id + 1 < static_cast<int>(rows.size()) &&
         rows[id + 1][0] == id + 1 && rows[id + 1][2] == category)
    ++id;
  return id;
}

int Signed(std::uint8_t value) { return static_cast<std::int8_t>(value); }

// Keep enemy-specific bonuses and training, adding the authored tier/material
// differences. Match the workshop's STR/INT/AGI material columns.
signed char Stat(int current, int old_base, int new_base, int old_material,
                 int new_material, int column) {
  const int difference =
      Signed(Audio_Seq_unusedMaterialModifiers[new_material][column]) -
      Signed(Audio_Seq_unusedMaterialModifiers[old_material][column]);
  return static_cast<signed char>(
      std::clamp(current + new_base - old_base + difference, -128, 127));
}

template <typename Item>
void UpdateStats(Item& item, int old_strength, int old_intelligence,
                 int old_agility, int strength, int intelligence, int agility,
                 int material) {
  item.strength =
      Stat(item.strength, old_strength, strength, item.material, material, 24);
  item.intelligence = Stat(item.intelligence, old_intelligence, intelligence,
                           item.material, material, 26);
  item.agility =
      Stat(item.agility, old_agility, agility, item.material, material, 28);
  item.material = static_cast<std::uint16_t>(material);
}
}  // namespace

int Items_SetLuckyDrops(int requested) {
  enabled = false;
  if (!requested) return 1;
  const auto* store = VS::Content::DataStore::Get();
  if (!store) return 0;
  Catalog loaded;
  if (!ReadRows(*store, "MENU/BLADE.SYD", loaded.blades) ||
      !ReadRows(*store, "MENU/SHIELD.SYD", loaded.shields) ||
      !ReadRows(*store, "MENU/ARMOR.SYD", loaded.armor))
    return 0;
  const auto* names_entry = store->Find("MENU/ITEMNAME.BIN");
  if (!names_entry) return 0;
  const auto names = store->ReadAll(*names_entry);
  if (!names || names->size() < sizeof(loaded.names)) return 0;
  std::memcpy(loaded.names.data(), names->data(), sizeof(loaded.names));
  catalog = loaded;
  enabled = true;
  return 1;
}

namespace VS::Game::LuckyDrops {
void ImproveWeapon(Items_LootedWeapon& weapon, int tier_roll,
                   int material_roll) {
  auto& blade = weapon.blade;
  if (!enabled || !catalog || !blade.id || blade.id >= catalog->blades.size() ||
      blade.material >= 8)
    return;
  const auto& old = catalog->blades[blade.id];
  if (old[0] != blade.id || old[2] != blade.category) return;
  const auto family = Items::FindBladeFamily(blade.id);
  if (family.first == 0) return;
  const int increase = std::min(TierIncrease(tier_roll), family.end - blade.id - 1);
  const int id = HigherTier(catalog->blades, blade.id, blade.category, increase);
  const int material = material_roll == 0 ? kDamascus : blade.material;
  const auto& next = catalog->blades[id];
  UpdateStats(blade, Signed(old[8]), Signed(old[9]), Signed(old[10]),
              Signed(next[8]), Signed(next[9]), Signed(next[10]), material);
  if (id == blade.id) return;
  blade.id = static_cast<unsigned char>(id);
  blade.subId = static_cast<char>(id);
  blade.wepId = static_cast<char>(next[1]);
  blade.category = static_cast<char>(next[2]);
  blade.damageType = next[3] & 3;
  blade.costType = next[4] & 7;
  blade.cost = static_cast<char>(next[5]);
  blade.opaque12 = next[6];
  static_assert(sizeof(blade.range) == 4);
  std::memcpy(&blade.range, next.data() + 12, sizeof(blade.range));
  std::memcpy(weapon.name, catalog->names[id].data(), sizeof(weapon.name));
}

void ImproveArmor(Items_InventoryArmor& armor, int tier_roll,
                  int material_roll) {
  if (!enabled || !catalog || !armor.id || armor.material >= 8) return;
  const int material = material_roll == 0 ? kDamascus : armor.material;
  const Armor* old = nullptr;
  const Armor* next = nullptr;
  int id = armor.subId;
  if (armor.id == id + 126 && id > 0 && id < 81) {
    const auto find = [&](const auto& rows) {
      if (id >= static_cast<int>(rows.size()) || rows[id][0] != id ||
          rows[id][2] != armor.category)
        return;
      old = &rows[id];
      id = HigherTier(rows, id, armor.category, TierIncrease(tier_roll));
      next = &rows[id];
    };
    if (armor.category == 1)
      find(catalog->shields);
    else if (armor.category >= 2 && armor.category <= 5)
      find(catalog->armor);
  }
  // Accessories have material but no authored tier progression.
  if (!old || !next) {
    UpdateStats(armor, 0, 0, 0, 0, 0, 0, material);
    return;
  }
  UpdateStats(armor, Signed((*old)[4]), Signed((*old)[5]), Signed((*old)[6]),
              Signed((*next)[4]), Signed((*next)[5]), Signed((*next)[6]),
              material);
  if (id == armor.subId) return;
  armor.id = static_cast<unsigned char>(id + 126);
  armor.subId = static_cast<unsigned char>(id);
  armor.wepId = static_cast<char>((*next)[1]);
  armor.category = static_cast<char>((*next)[2]);
  armor.gemSlots = static_cast<char>((*next)[3]);
}
}  // namespace VS::Game::LuckyDrops

void Items_ApplyLuckyWeaponDrop(Items_LootedWeapon* weapon) {
  if (!enabled || !weapon || !weapon->blade.id) return;
  const int tier = Core_Random_NextBounded(10);
  const int material = Core_Random_NextBounded(50);
  VS::Game::LuckyDrops::ImproveWeapon(*weapon, tier, material);
}

void Items_ApplyLuckyArmorDrop(Items_InventoryArmor* armor) {
  if (!enabled || !armor || !armor->id) return;
  const int tier = Core_Random_NextBounded(10);
  const int material = Core_Random_NextBounded(50);
  VS::Game::LuckyDrops::ImproveArmor(*armor, tier, material);
}
