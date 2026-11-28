#pragma once

#include "StatusPanel.h"

#ifdef __cplusplus
extern "C" {
#endif

enum RoodGearSlot { RoodWeapon, RoodShield, RoodRightArm, RoodLeftArm,
                   RoodHead, RoodBody, RoodLegs, RoodAccessory, RoodGearSlots };
enum RoodGearFlags { RoodEquipped = 1, RoodUpgrade = 2, RoodOutOfRange = 4,
                     RoodOtherSlot = 8, RoodClearsOtherHand = 16 };
enum { RoodMaxGearChoices = 100, RoodGearRatingCount = 4, RoodGearClassCount = 6 };

typedef struct RoodGearChoice {
  int index, itemId, flags, damage;
  int ratings[RoodGearRatingCount];
  int classes[RoodGearClassCount];
  uint16_t name[RoodPanelNameUnits];
} RoodGearChoice;

typedef struct RoodEquippedItem {
  int itemId, type, tier, material;
  uint16_t name[RoodPanelNameUnits];
} RoodEquippedItem;

int Rood_CanChangeGear(void);
int Rood_CanOpenGearMenu(void);
void Rood_ReadGearOverview(RoodGearChoice choices[RoodGearSlots]);
void Rood_ReadEquippedItems(RoodEquippedItem items[RoodGearSlots]);
int Rood_ListGear(int slot, RoodGearChoice choices[RoodMaxGearChoices]);
typedef enum RoodGearChangeResult {
  RoodGearFailed, RoodGearEquipped, RoodGearChanging
} RoodGearChangeResult;

typedef struct RoodGearChange {
  struct Actors_ActorRecord* player;
  int slot, index, ticksRemaining, drawing;
  RoodGearChangeResult equippedResult;
} RoodGearChange;

RoodGearChangeResult Rood_BeginGearChange(RoodGearChange* change, int slot, int index);
RoodGearChangeResult Rood_AdvanceGearChange(RoodGearChange* change);

#ifdef __cplusplus
}
#endif
