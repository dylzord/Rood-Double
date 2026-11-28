#include "GearSwap.h"

#include "ActorAssets.h"
#include "Actors/ActorRecord.h"
#include "Actors/Animation.h"
#include "Actors/WeaponModel.h"
#include "Audio/Seq/Channel.h"
#include "Battle/Abilities.h"
#include "Battle/ActionFlow.h"
#include "Battle/ActionTable.h"
#include "Battle/Actor.h"
#include "Battle/Damage.h"
#include "Battle/Sphere.h"
#include "Battle/TargetPages.h"
#include "Boot/GameLoop.h"
#include "CdDrive.h"
#include "Field/Interactions.h"
#include "Items/EquipmentStats.h"
#include "Items/EquipmentTier.h"
#include "Items/Inventory.h"
#include "Menu/Framework/ActorPreview.h"
#include "Menu/Inventory/Inventory.h"

enum { AttackAction = 1, ReadyTargetRows = 19, NoTargetsInRange = 16, PlayerLimbs = 5,
       DrawAnimation = 109, SheatheAnimation = 110, AnimationTimeoutTicks = 180 };

static int AttackSphereActive(void) {
  return Boot_isGameplayActive && Field_controlMode == 2 && Battle_actionFlowMode == 1 &&
         Battle_actionState && Battle_actionState->isPlayerAction &&
         Battle_actionState->selection.primaryTarget.target.targetActor == 0 &&
         Battle_actionState->selection.actionId == AttackAction && Battle_targetSphere &&
         Battle_characterState && Battle_actors[0] == Battle_characterState &&
         Battle_characterState->stats && Actors_actorRecords[0];
}

int Rood_CanChangeGear(void) {
  return AttackSphereActive() && (Battle_targetSelectionStep == ReadyTargetRows ||
                                 Battle_targetSelectionStep == NoTargetsInRange);
}

static const Battle_TargetPreview* Highlight(void) {
  if (Battle_targetSelectionStep != ReadyTargetRows) return NULL;
  const int index = Battle_GetTargetPageInfo().selected;
  return Battle_TargetPreviewIndexIsValid(index) && index < Battle_actionState->previewCount
      ? &Battle_actionState->previews[index] : NULL;
}

static Items_InventoryBlade* WeaponBlade(int index) {
  if (index <= 0 || index > Items_Inventory_Slots) return NULL;
  const Items_InventoryWeapon* weapon = &Audio_Seq_unusedInventory.weapons[index - 1];
  if (!weapon->blade || weapon->blade > Items_Inventory_Slots ||
      !weapon->grip || weapon->grip > Items_Inventory_Slots)
    return NULL;
  Items_InventoryBlade* blade = &Audio_Seq_unusedInventory.blades[weapon->blade - 1];
  return blade->id && blade->category >= 1 && blade->category <= 9 &&
         blade->wepId > 0 && blade->wepId < 96 ? blade : NULL;
}

static Items_InventoryShield* Shield(int index) {
  if (index <= 0 || index > Items_Inventory_Slots) return NULL;
  Items_InventoryShield* shield = &Audio_Seq_unusedInventory.shields[index - 1];
  return shield->base.id && shield->base.wepId >= 96 && shield->base.wepId < 128 ? shield : NULL;
}

static int ArmorLimb(int slot) {
  return slot == RoodAccessory ? 7 : slot - RoodRightArm + 1;
}

static Items_InventoryArmor* Armor(int slot, int index) {
  static const int categories[] = {5, 5, 2, 3, 4, 7};
  if (slot < RoodRightArm || slot > RoodAccessory || index <= 0 || index > Items_Inventory_Slots)
    return NULL;
  Items_InventoryArmor* armor = &Audio_Seq_unusedInventory.armor[index - 1];
  return armor->id && armor->category == categories[slot - RoodRightArm] ? armor : NULL;
}

static const Items_EquipmentPartStats* EquippedPart(int slot) {
  const Battle_ActorStats* stats = Battle_characterState->stats;
  switch (slot) {
  case RoodWeapon: return &stats->weapon.blade;
  case RoodShield: return &stats->shield.base;
  case RoodAccessory: return &stats->accessory.accessory;
  default: return &stats->limbs[slot - RoodRightArm].armor.armor;
  }
}

static RoodGearChoice EquippedGear(int slot) {
  const Battle_ActorStats* stats = Battle_characterState->stats;
  RoodGearChoice choice = {.damage = -1, .itemId = EquippedPart(slot)->id};
  switch (slot) {
  case RoodWeapon:
    choice.index = stats->weapon.index;
    if (choice.index)
      Rood_DecodePanelName(choice.name, stats->weapon.name, sizeof(stats->weapon.name));
    break;
  case RoodShield:
    choice.index = stats->shield.index;
    break;
  case RoodAccessory:
    choice.index = stats->accessory.index;
    break;
  default:
    choice.index = stats->limbs[slot - RoodRightArm].armor.index;
    break;
  }
  return choice;
}

void Rood_ReadEquippedItems(RoodEquippedItem items[RoodGearSlots]) {
  for (int slot = RoodWeapon; slot < RoodGearSlots; ++slot) {
    const RoodGearChoice equipped = EquippedGear(slot);
    RoodEquippedItem* item = &items[slot];
    *item = (RoodEquippedItem){0};
    if (!equipped.index) continue;
    const Items_EquipmentPartStats* part = EquippedPart(slot);
    item->itemId = part->id;
    item->type = part->category;
    item->tier = Items_EquipmentTier(part->id);
    item->material = part->material;
    memcpy(item->name, equipped.name, sizeof item->name);
  }
}

static int SingleHitDamage(int source, int target, int limb) {
  Battle_HitResult from = {0}, to = {0};
  from.target.targetActor = source;
  to.target.targetActor = target;
  to.target.targetLimb = limb;
  return Battle_PhysicalDamageWithDebuffs(&Battle_actionDefinitions[AttackAction],
                                        &from, &to, 0, 0);
}

static int GearDamage(int slot, int actor, int limb) {
  if (slot == RoodWeapon) return SingleHitDamage(0, actor, limb);
  if (slot >= RoodRightArm && slot < RoodAccessory)
    return SingleHitDamage(actor, 0, slot - RoodRightArm);
  // Shield and accessory estimates cover every vulnerable part.
  int worst = 0;
  for (int part = 0; part < PlayerLimbs; ++part) {
    const int damage = SingleHitDamage(actor, 0, part);
    if (damage > worst) worst = damage;
  }
  return worst;
}

static int HighlightedEnemy(const Battle_TargetPreview* target, int* limb) {
  if (!target || target->actorId == 0 || target->actorId >= 16) return -1;
  const Battle_Actor* actor = Battle_actors[target->actorId];
  // Breakable scenery can have a target row, but its stats use a sentinel
  // actor ID. The physical damage calculator uses that ID as an array index.
  if (!actor || !actor->stats || actor->stats->actorId != target->actorId) return -1;
  *limb = target->limb >= 0 ? target->limb : actor->stats->defaultTargetLimb;
  return *limb < 6 ? target->actorId : -1;
}

static void ReadWeaponRatings(RoodGearChoice* choice, const Items_WeaponLoadout* weapon) {
  choice->ratings[0] = weapon->damageType;
  choice->ratings[1] = weapon->damageTypeValue;
  // Use the same dominant affinity as the basic attack calculation.
  for (int i = 0; i < 7; ++i) {
    const int affinity = weapon->classAffinityCurrent.affinities[0][i];
    if (affinity > choice->ratings[3]) {
      choice->ratings[2] = i;
      choice->ratings[3] = affinity;
    }
  }
  for (int i = 0; i < RoodGearClassCount; ++i)
    choice->classes[i] = weapon->classAffinityCurrent.classes[0][i];
}

void Rood_ReadGearOverview(RoodGearChoice choices[RoodGearSlots]) {
  const Battle_ActorStats* stats = Battle_characterState->stats;
  for (int slot = RoodWeapon; slot < RoodGearSlots; ++slot) {
    RoodGearChoice* choice = &choices[slot];
    *choice = EquippedGear(slot);
    if (!choice->index) continue;
    if (slot == RoodWeapon) {
      ReadWeaponRatings(choice, &stats->weapon);
      continue;
    }
    const u_short* types;
    const short* classes;
    if (slot == RoodShield) {
      types = stats->shield.types;
      classes = stats->shield.classAffinityCurrent.classes[0];
    } else if (slot == RoodAccessory) {
      types = stats->accessory.types;
      // Accessories store signed class ratings in unsigned halfwords.
      classes = (const short*)stats->accessory.classes;
    } else {
      const Items_ArmorLoadout* armor = &stats->limbs[slot - RoodRightArm].armor;
      types = armor->types;
      classes = armor->classAffinityCurrent.classes[0];
    }
    for (int i = 1; i <= 3; ++i) choice->ratings[i - 1] = types[i];
    for (int i = 0; i < RoodGearClassCount; ++i) choice->classes[i] = classes[i];
  }
}

static int WeaponReaches(const Battle_ActorStats* stats, const Battle_TargetPreview* target) {
  Battle_TargetVolume volume;
  memcpy(&volume, &Battle_actionState->rangeShape, sizeof(volume));
  volume.scale.extents[0] = stats->weapon.range.range + stats->reach;
  volume.scale.extents[1] = stats->weapon.range.secondRange + stats->reach;
  volume.scale.extents[2] = stats->weapon.range.thirdRange + stats->reach;
  volume.scale.extents[3] = stats->weapon.range.attackShapeAngle * 8;
  SVECTOR point = target->position;
  return Battle_IsPointInTargetVolume(&volume, (u_short*)&point);
}

int Rood_ListGear(int slot, RoodGearChoice choices[RoodMaxGearChoices]) {
  if (!Rood_CanChangeGear() || slot < RoodWeapon || slot >= RoodGearSlots) return 0;
  Battle_ActorStats* player = Battle_characterState->stats;
  const int current = EquippedGear(slot).index;
  const Battle_TargetPreview* target = Highlight();
  int limb = -1;
  const int actor = HighlightedEnemy(target, &limb);
  const int baseline = actor < 0 ? -1 : GearDamage(slot, actor, limb);
  int count = 0;
  for (int index = 1; index <= Items_Inventory_Slots; ++index) {
    RoodGearChoice choice = {.index = index, .damage = -1};
    Battle_ActorStats candidate = *player;
    if (slot == RoodWeapon) {
      Items_InventoryBlade* blade = WeaponBlade(index);
      if (!blade) continue;
      Items_InventoryWeapon* weapon = &Audio_Seq_unusedInventory.weapons[index - 1];
      choice.itemId = blade->id;
      Rood_DecodePanelName(choice.name, weapon->name, sizeof(weapon->name));
      if (index != current) {
        Items_LoadInventoryWeaponStats(&candidate.weapon, weapon);
        if (player->shield.index && Menu_Inventory_IsTwoHandedWeapon(blade->category))
          choice.flags |= RoodClearsOtherHand;
      }
      ReadWeaponRatings(&choice, &candidate.weapon);
    } else if (slot == RoodShield) {
      Items_InventoryShield* shield = Shield(index);
      if (!shield) continue;
      choice.itemId = shield->base.id;
      if (index != current) {
        Items_LoadInventoryShieldStats(&candidate.shield, shield);
        if (player->weapon.index && Menu_Inventory_IsTwoHandedWeapon(player->weapon.blade.category))
          choice.flags |= RoodClearsOtherHand;
      }
    } else {
      Items_InventoryArmor* armor = Armor(slot, index);
      if (!armor) continue;
      choice.itemId = armor->id;
      if (armor->limb && armor->limb != ArmorLimb(slot))
        choice.flags |= RoodOtherSlot;
      if (index != current) {
        if (slot == RoodAccessory) Items_LoadInventoryAccessoryStats(&candidate.accessory, armor);
        else Items_LoadInventoryArmorStats(&candidate.limbs[slot - RoodRightArm].armor, armor);
      }
    }
    if (index == current) choice.flags |= RoodEquipped;
    if (actor >= 0 && !(choice.flags & RoodOtherSlot)) {
      // The calculator reads the live actor table. Substitute only a local
      // stat copy and use its deterministic, non-applying damage path.
      Battle_characterState->stats = &candidate;
      choice.damage = GearDamage(slot, actor, limb);
      Battle_characterState->stats = player;
      if (slot == RoodWeapon && !WeaponReaches(&candidate, target))
        choice.flags |= RoodOutOfRange;
      if (!(choice.flags & (RoodOutOfRange | RoodEquipped)) &&
          (slot == RoodWeapon ? choice.damage > baseline : choice.damage < baseline))
        choice.flags |= RoodUpgrade;
    }
    choices[count++] = choice;
  }
  return count;
}

typedef struct EquipmentAppearance {
  int category, weapon, weaponMaterial, shield, shieldMaterial;
} EquipmentAppearance;

static void QueueModelIfChanged(int slot, int modelId, int material) {
  const Actors_WeaponModel* current = Actors_weaponModels[slot];
  if (current && current->boneCount && current->modelId == modelId &&
      current->material == material) return;
  if (current) Content_ReleaseWeaponModel(slot);
  Menu_Inventory_QueueEquipmentModel(modelId, material);
}

static int SetAppearance(EquipmentAppearance appearance) {
  Actors_ActorRecord* player = Actors_actorRecords[0];
  if (appearance.category < 0 || appearance.category >= 12) return 0;
  if (player->sequenceModelId != appearance.category || !player->battleSequence) {
    if (!(player->chainAttackAnimationIds[appearance.category] >> 11)) return 0;
    Menu_Framework_QueueAshleyWeaponAnimations(appearance.category);
  }
  QueueModelIfChanged(0, appearance.weapon, appearance.weaponMaterial);
  QueueModelIfChanged(1, appearance.shield, appearance.shieldMaterial);
  int ok = 1;
  int load;
  while ((load = Content_UpdateActorAssetQueue()) != 0) {
    if (load < 0) ok = 0;
    Content_UpdateDiscQueue();
  }
  return ok;
}

static void RebuildAttackSphere(int actor, int limb) {
  const short wireShape = Battle_targetSphere->wireShape;
  const short phaseA = Battle_targetSphere->wirePhaseA;
  const short phaseB = Battle_targetSphere->wirePhaseB;
  const short phaseC = Battle_targetSphere->wirePhaseC;
  Battle_UpdateTargetSelectionHighlight(1);
  Battle_reuseSphereVolumes = 0;
  Battle_InitSphere();
  Battle_actionState->selectedPreview = Battle_actionState->cameraPreview = 255;
  Battle_InitializeActionTargeting(AttackAction);
  // The new range takes effect immediately without replaying the opening effect.
  Battle_targetSphere->wireShape = wireShape;
  Battle_targetSphere->wirePhaseA = phaseA;
  Battle_targetSphere->wirePhaseB = phaseB;
  Battle_targetSphere->wirePhaseC = phaseC;
  Battle_FocusTargetPreview(actor, limb);
}

static int ApplyGearChange(int slot, int index) {
  const Battle_TargetPreview* current = Highlight();
  const int actor = current ? current->actorId : -1;
  const int limb = current ? current->limb : -1;
  Battle_ActorStats* stats = Battle_characterState->stats;
  Items_Inventory* inventory = &Audio_Seq_unusedInventory;

  if (slot == RoodWeapon || slot == RoodShield) {
    Items_InventoryBlade* blade = slot == RoodWeapon ? WeaponBlade(index) : NULL;
    Items_InventoryShield* shield = slot == RoodShield ? Shield(index) : NULL;
    if (!blade && !shield) return 0;
    const EquipmentAppearance previous = {Actors_actorRecords[0]->sequenceModelId,
        stats->weapon.wepId, stats->weapon.blade.material, stats->shield.wepId, stats->shield.base.material};
    EquipmentAppearance next = previous;
    if (blade) {
      next.category = blade->category;
      next.weapon = blade->wepId;
      next.weaponMaterial = blade->material;
      if (Menu_Inventory_IsTwoHandedWeapon(next.category)) next.shield = 0;
    } else {
      next.shield = shield->base.wepId;
      next.shieldMaterial = shield->base.material;
      if (stats->weapon.index && Menu_Inventory_IsTwoHandedWeapon(stats->weapon.blade.category)) {
        next.category = 10;
        next.weapon = 0;
      }
    }
    if (!SetAppearance(next)) {
      if (SetAppearance(previous)) Menu_Framework_ResetAshleyEquipmentPose();
      return 0;
    }
    Items_Inventory_StoreEquippedStats();
    if (blade) {
      Items_Inventory_UnequipWeapon();
      if (!next.shield && stats->shield.index) Items_Inventory_UnequipShield();
      Items_InventoryWeapon* weapon = &inventory->weapons[index - 1];
      weapon->isEquipped = 1;
      Items_EquipAshleyWeapon(weapon);
    } else {
      Items_Inventory_UnequipShield();
      if (!next.weapon && stats->weapon.index) Items_Inventory_UnequipWeapon();
      shield->isEquipped = 1;
      Items_EquipAshleyShield(shield);
    }
    Menu_Framework_ResetAshleyEquipmentPose();
  } else {
    Items_InventoryArmor* armor = Armor(slot, index);
    if (!armor || armor->limb) return 0;
    const int old = EquippedGear(slot).index;
    Items_Inventory_StoreEquippedStats();
    if (old) inventory->armor[old - 1].limb = 0;
    armor->limb = ArmorLimb(slot);
    if (slot == RoodAccessory) Items_EquipAshleyAccessory(armor);
    else Items_EquipAshleyArmor(slot - RoodRightArm, armor);
  }
  RebuildAttackSphere(actor, limb);
  return 1;
}

static int StartWeaponAnimation(Actors_ActorRecord* player, int drawn) {
  const int animation = drawn ? DrawAnimation : SheatheAnimation;
  u_short* frames = NULL;
  if (!player->instance.isFrozen || player->animationLocked ||
      !Actors_FindActorAnimationHeader(player, animation, &frames) || !frames || !*frames)
    return 0;
  Actors_SetActorWeaponDrawn(0, drawn, 0);
  return player->animationId == animation;
}

static void RestoreDrawnPose(void) {
  Actors_SetActorWeaponDrawn(0, 1, 2);
  Menu_Framework_ResetAshleyEquipmentPose();
}

RoodGearChangeResult Rood_BeginGearChange(RoodGearChange* change, int slot, int index) {
  if (!Rood_CanChangeGear() || Content_FindFreeActorAssetRequest() != 0 ||
      slot < RoodWeapon || slot >= RoodGearSlots)
    return RoodGearFailed;
  if (index == EquippedGear(slot).index) return RoodGearEquipped;

  Actors_ActorRecord* player = Actors_actorRecords[0];
  if (slot == RoodWeapon ? !WeaponBlade(index) : slot == RoodShield && !Shield(index))
    return RoodGearFailed;
  if ((slot == RoodWeapon || slot == RoodShield) && player->modelId == 0 &&
      player->instance.weaponDrawn) {
    if (StartWeaponAnimation(player, 0)) {
      *change = (RoodGearChange){.player = player, .slot = slot, .index = index,
                                .ticksRemaining = AnimationTimeoutTicks};
      return RoodGearChanging;
    }
    if (!player->instance.weaponDrawn) RestoreDrawnPose();
  }

  return ApplyGearChange(slot, index) ? RoodGearEquipped : RoodGearFailed;
}

RoodGearChangeResult Rood_AdvanceGearChange(RoodGearChange* change) {
  Actors_ActorRecord* player = change->player;
  const int animation = change->drawing ? DrawAnimation : SheatheAnimation;
  if (!AttackSphereActive() || player != Actors_actorRecords[0]) {
    if (Boot_isGameplayActive && player == Actors_actorRecords[0] &&
        player->animationId == animation && Battle_characterState &&
        (Battle_characterState->weaponDrawn & 1))
      RestoreDrawnPose();
    change->player = NULL;
    return change->equippedResult;
  }

  if (player->animationId == animation && --change->ticksRemaining > 0)
    return RoodGearChanging;

  if (!change->drawing) {
    if (Content_FindFreeActorAssetRequest() == 0 && ApplyGearChange(change->slot, change->index))
      change->equippedResult = RoodGearEquipped;
    if (StartWeaponAnimation(player, 1)) {
      change->drawing = 1;
      change->ticksRemaining = AnimationTimeoutTicks;
      return RoodGearChanging;
    }
    RestoreDrawnPose();
  } else if (player->animationId == animation) {
    RestoreDrawnPose();
  }

  change->player = NULL;
  return change->equippedResult;
}
