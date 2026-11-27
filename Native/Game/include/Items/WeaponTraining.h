#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void Items_SetGuaranteedWeaponClassGrowth(int enabled);
int Items_GuaranteedWeaponClassGrowth(int actor_id, int equipment_label);

#ifdef __cplusplus
}
#endif
