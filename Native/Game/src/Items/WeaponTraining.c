#include "Items/WeaponTraining.h"

static int guaranteed_weapon_class_growth;

void Items_SetGuaranteedWeaponClassGrowth(int enabled) {
  guaranteed_weapon_class_growth = enabled != 0;
}

int Items_GuaranteedWeaponClassGrowth(int actor_id, int equipment_label) {
  // The shared class-growth routine also handles enemies, shields and armor.
  return guaranteed_weapon_class_growth && actor_id == 0 &&
         equipment_label == 0xF0;
}
