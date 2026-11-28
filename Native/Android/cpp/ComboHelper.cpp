#include "ComboHelper.hpp"

#include <jni.h>

#include <algorithm>
#include <array>
#include <mutex>
#include <tuple>
#include <vector>

#include "Items/BladeFamilies.hpp"
#include "StatusPanel.h"

extern "C" {
#include "Audio/Seq/Channel.h"
#include "Content/DiscLayout.h"
#include "Menu/Setup/Combination.h"
}

namespace VS::Android::ComboHelper {
namespace {
using Kind = Menu_Setup_CombinationKind;
constexpr int kArmorIdOffset = 126;
constexpr int kNameCount = 207; // Highest combinable item ID is 126 + 80.
constexpr int kNameBytes = 24;
constexpr int kMaterialCount = 8;
constexpr int kRowSize = 9;

struct Ingredient {
  int id = 0, category = 0, material = 0;
  auto operator<=>(const Ingredient&) const = default;
};

struct Inventory {
  Kind kind = Menu_Setup_CombineNone;
  unsigned materials = 0;
  std::array<Ingredient, Items_Inventory_Slots> parts{};
  bool operator==(const Inventory&) const = default;
};

struct RecipeTables {
  const char* items = nullptr;
  const char* materials = nullptr;
  std::array<int, 96> tiers{};
  std::array<int, 96> categories{};
};

struct OwnedPart {
  Ingredient item;
  int count;
};

struct Recipe {
  Ingredient first, second;
  Menu_Setup_CombinationResult result;
  int tier;
  bool tierUpgrade, available;
};

Inventory lastInventory;
std::mutex comboMutex;
int revision = 0;
std::vector<jint> published{0, Menu_Setup_CombineNone};
std::array<std::array<uint16_t, RoodPanelNameUnits>, kNameCount> names;

Inventory ReadInventory(Kind kind) {
  Inventory inventory;
  inventory.kind = kind;
  if (kind == Menu_Setup_CombineNone) return inventory;
  inventory.materials = static_cast<unsigned char>(
      Menu_Setup_workshopMaterials[Menu_Setup_currentWorkshop]);
  const auto armorPart = [](const Items_InventoryArmor& armor) -> Ingredient {
    if (!armor.id) return {};
    return {armor.subId, armor.category, armor.material};
  };
  const auto& items = Audio_Seq_unusedInventory;
  switch (kind) {
    case Menu_Setup_CombineBlade:
      std::ranges::transform(items.blades, inventory.parts.begin(),
          [](const Items_InventoryBlade& blade) -> Ingredient {
            return {blade.id, blade.category, blade.material};
          });
      break;
    case Menu_Setup_CombineShield:
      std::ranges::transform(items.shields, inventory.parts.begin(),
          [&](const Items_InventoryShield& shield) { return armorPart(shield.base); });
      break;
    case Menu_Setup_CombineArmor:
      std::ranges::transform(items.armor, inventory.parts.begin(), armorPart);
      break;
    default:
      break;
  }
  return inventory;
}

RecipeTables ReadRecipeTables(Kind kind) {
  // These are the matrices and catalog records loaded by the Combine menu.
  struct Layout {
    unsigned size, firstId, ids, recordSize, materialBytes;
    int minCategory, maxCategory;
  };
  constexpr Layout layouts[] = {
      {},
      {VS_BLADE_SYD_SIZE, 0, 96, 16, 2500, 0, 9},
      {VS_SHIELD_SYD_SIZE, 0, 17, 8, 64, 1, 1},
      {VS_ARMOR_SYD_SIZE, 16, 81, 8, 1024, 2, 5},
  };
  const auto& layout = layouts[kind];
  const auto* header = static_cast<const Menu_Setup_SydHeader*>(Menu_Setup_sydData);
  if (!header) return {};
  const auto* bytes = reinterpret_cast<const char*>(header);
  const auto table = [&](unsigned offset, unsigned length) -> const char* {
    if (offset < sizeof(*header) || offset > layout.size || length > layout.size - offset)
      return nullptr;
    return bytes + offset;
  };
  RecipeTables tables;
  const unsigned itemCount = layout.ids - layout.firstId;
  tables.items = table(header->combinationsOffset, itemCount * itemCount);
  tables.materials = table(header->materialsOffset, layout.materialBytes);
  const auto* details = reinterpret_cast<const unsigned char*>(
      table(header->initDataOffset, layout.ids * layout.recordSize));
  if (!tables.items || !tables.materials || !details) return {};
  for (unsigned id = std::max(1u, layout.firstId); id < layout.ids; ++id) {
    const auto* row = details + id * layout.recordSize;
    const int category = row[2];
    if (row[0] != id || category < layout.minCategory || category > layout.maxCategory)
      continue;
    tables.categories[id] = category;
    if (kind == Menu_Setup_CombineBlade) {
      tables.tiers[id] = VS::Game::Items::BladeTier(static_cast<int>(id));
    } else {
      tables.tiers[id] = category == tables.categories[id - 1] ? tables.tiers[id - 1] + 1 : 1;
    }
  }
  return tables;
}

std::vector<Recipe> FindUpgrades(Inventory inventory) {
  if (inventory.kind == Menu_Setup_CombineNone) return {};
  const auto tables = ReadRecipeTables(inventory.kind);
  if (!tables.items) return {};
  std::ranges::sort(inventory.parts);
  std::vector<OwnedPart> owned;
  for (const auto& item : inventory.parts) {
    if (item.id <= 0 || item.id >= static_cast<int>(tables.tiers.size()) ||
        !tables.tiers[item.id] || item.category != tables.categories[item.id] ||
        item.material <= 0 || item.material >= kMaterialCount ||
        (inventory.kind == Menu_Setup_CombineBlade && item.material < 3))
      continue;
    if (owned.empty() || owned.back().item != item) {
      owned.push_back({item, 1});
    } else {
      ++owned.back().count;
    }
  }

  std::vector<Recipe> upgrades;
  const auto lookup = [&](const Ingredient& first, const Ingredient& second) {
    return Menu_Setup_LookupCombination(inventory.kind, tables.items, tables.materials,
        {first.id, first.category, first.material}, {second.id, second.category, second.material});
  };
  const auto add = [&](const Ingredient& first, const Ingredient& second,
                       const Menu_Setup_CombinationResult& result) {
    if (result.id >= tables.tiers.size() || result.material == 0 ||
        result.material >= kMaterialCount)
      return;
    const int tier = tables.tiers[result.id];
    const auto best = std::max(std::pair{tables.tiers[first.id], first.material},
                               std::pair{tables.tiers[second.id], second.material});
    if (std::pair{tier, static_cast<int>(result.material)} <= best) return;
    const unsigned required = (1u << first.material) | (1u << second.material);
    upgrades.push_back({first, second, result, tier, tier > best.first,
                        (inventory.materials & required) == required});
  };

  for (size_t i = 0; i < owned.size(); ++i) {
    const auto& first = owned[i].item;
    for (size_t j = i + (owned[i].count == 1); j < owned.size(); ++j) {
      const auto& second = owned[j].item;
      if (inventory.kind == Menu_Setup_CombineArmor && first.category != second.category)
        continue;
      const auto forward = lookup(first, second);
      add(first, second, forward);
      if (i != j) {
        const auto reverse = lookup(second, first);
        if (reverse.id != forward.id || reverse.material != forward.material)
          add(second, first, reverse);
      }
    }
  }
  std::stable_sort(upgrades.begin(), upgrades.end(), [](const Recipe& first, const Recipe& second) {
    return std::tie(first.available, first.tierUpgrade, first.tier, first.result.material) >
           std::tie(second.available, second.tierUpgrade, second.tier, second.result.material);
  });
  return upgrades;
}
}  // namespace

void Initialize(std::span<const u8> itemNames) {
  lastInventory = {};
  std::scoped_lock lock(comboMutex);
  published = {++revision, Menu_Setup_CombineNone};
  for (size_t id = 0; id < names.size(); ++id) {
    const size_t offset = id * kNameBytes;
    const char* text = offset + kNameBytes <= itemNames.size()
        ? reinterpret_cast<const char*>(itemNames.data() + offset) : nullptr;
    Rood_DecodePanelName(names[id].data(), text, kNameBytes);
  }
}

void Update(bool lowerAttached) {
  const auto kind = lowerAttached ? Menu_Setup_ActiveCombination() : Menu_Setup_CombineNone;
  const auto inventory = ReadInventory(kind);
  if (lastInventory == inventory) return;
  lastInventory = inventory;
  const auto recipes = FindUpgrades(inventory);
  std::vector<jint> rows;
  rows.reserve(2 + recipes.size() * kRowSize);
  rows.insert(rows.end(), {++revision, kind});
  const int offset = kind == Menu_Setup_CombineBlade ? 0 : kArmorIdOffset;
  for (const auto& recipe : recipes) {
    rows.insert(rows.end(), {recipe.first.id + offset, recipe.first.material,
        recipe.second.id + offset, recipe.second.material, recipe.result.id + offset,
        recipe.result.material, recipe.tier, recipe.tierUpgrade, recipe.available});
  }
  std::scoped_lock lock(comboMutex);
  published = std::move(rows);
}

extern "C" JNIEXPORT jintArray JNICALL
Java_org_rooddouble_GameActivity_readCombo(JNIEnv* env, jclass, jint previousRevision,
                                           jobjectArray itemNames) {
  std::scoped_lock lock(comboMutex);
  if (published[0] == previousRevision) return nullptr;
  const auto size = static_cast<jsize>(published.size());
  auto rows = env->NewIntArray(size);
  if (!rows) return nullptr;
  env->SetIntArrayRegion(rows, 0, size, published.data());

  std::array<bool, kNameCount> needed{};
  for (size_t i = 2; i < published.size(); i += kRowSize) {
    needed[published[i]] = needed[published[i + 2]] = needed[published[i + 4]] = true;
  }
  for (size_t id = 1; id < names.size(); ++id) {
    if (!needed[id] || !names[id][0]) continue;
    const auto length = std::ranges::find(names[id], 0) - names[id].begin();
    auto text = env->NewString(names[id].data(), static_cast<jsize>(length));
    if (!text) return nullptr;
    env->SetObjectArrayElement(itemNames, static_cast<jsize>(id), text);
    env->DeleteLocalRef(text);
  }
  return rows;
}
}
