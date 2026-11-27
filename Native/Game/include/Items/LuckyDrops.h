#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct Items_LootedWeapon;
struct Items_InventoryArmor;

// Loads the authored equipment tables once when enabled; zero on missing data.
int Items_SetLuckyDrops(int enabled);
void Items_ApplyLuckyWeaponDrop(struct Items_LootedWeapon* weapon);
void Items_ApplyLuckyArmorDrop(struct Items_InventoryArmor* armor);

#ifdef __cplusplus
}
#endif
