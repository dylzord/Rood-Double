#include "Items/EquipmentTier.h"

#include "Items/BladeFamilies.hpp"

int Items_EquipmentTier(int item_id) {
  // Shields and each of the four armor types have 16 consecutive tiers.
  const int first_shield = Text_Menu_ITEMNAME_BIN_Index_buckler;
  if (item_id >= first_shield && item_id <= Text_Menu_ITEMNAME_BIN_Index_dreadGlove)
    return (item_id - first_shield) % 16 + 1;
  return VS::Game::Items::BladeTier(item_id);
}
