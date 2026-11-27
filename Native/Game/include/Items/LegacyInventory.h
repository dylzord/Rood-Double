#pragma once

#include "Items/Inventory.h"

// Original disc/memory-card layouts. Runtime inventory has larger arrays.
typedef struct Items_LegacyInventory {
  Items_InventoryWeapon weapons[8];
  Items_InventoryShield shields[8];
  Items_InventoryBlade blades[16];
  Items_InventoryGrip grips[16];
  Items_InventoryArmor armor[16];
  Items_InventoryGem gems[48];
  Items_InventoryMisc misc[64];
} Items_LegacyInventory;
typedef struct Items_LegacyInventoryIndices {
  u_char weapons[8], blades[16], grips[16], shields[8], armor[16], gems[48],
      misc[64];
} Items_LegacyInventoryIndices;
typedef struct Items_LegacyContainerData {
  Items_InventoryWeapon weapons[32];
  Items_InventoryShield shields[32];
  Items_InventoryBlade blades[64];
  Items_InventoryGrip grips[64];
  Items_InventoryArmor armor[64];
  Items_InventoryGem gems[192];
  Items_InventoryMisc misc[256];
} Items_LegacyContainerData;

_Static_assert(sizeof(Items_LegacyInventory) == 0xF00,
               "Original inventory layout");
_Static_assert(sizeof(Items_LegacyInventoryIndices) == 0xB0,
               "Original inventory order layout");
_Static_assert(sizeof(Items_LegacyContainerData) == 0x3C00,
               "Original storage layout");

#ifdef __cplusplus
extern "C" {
#define ITEMS_LEGACY_CAN_THROW noexcept(false)
#else
#define ITEMS_LEGACY_CAN_THROW
#endif
void Items_Inventory_LoadLegacy(Items_Inventory* target, const void* source);
void Items_Inventory_LoadLegacyOrder(
    Items_InventoryIndices* target, const Items_LegacyInventoryIndices* source);
void Items_Inventory_StoreLegacy(Items_LegacyInventory* target,
                                 const Items_Inventory* source)
    ITEMS_LEGACY_CAN_THROW;
void Items_Inventory_StoreLegacyOrder(Items_LegacyInventoryIndices* target,
                                      const Items_InventoryIndices* source);
#ifdef __cplusplus
}
#endif
#undef ITEMS_LEGACY_CAN_THROW
