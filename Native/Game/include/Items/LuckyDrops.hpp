#pragma once

#include "Items/LuckyDrops.h"

namespace VS::Game::LuckyDrops {
// Deterministic quality application, also used by the random drop entry points.
// Rolls are in [0, 10) and [0, 50), respectively.
void ImproveWeapon(Items_LootedWeapon& weapon, int tier_roll,
                   int material_roll);
void ImproveArmor(Items_InventoryArmor& armor, int tier_roll,
                  int material_roll);
}  // namespace VS::Game::LuckyDrops
