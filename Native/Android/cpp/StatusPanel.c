#include "StatusPanel.h"

#include "Battle/Abilities.h"
#include "Battle/Action.h"
#include "Battle/ActionFlow.h"
#include "Battle/Actor.h"
#include "Battle/Damage.h"
#include "Battle/Hud.h"
#include "Battle/TargetPages.h"
#include "Boot/GameLoop.h"
#include "Core/Text/TextCode.h"
#include "Field/Interactions.h"

// Actor names use the game's Western font encoding.
void Rood_DecodePanelName(uint16_t name[RoodPanelNameUnits], const char* encoded,
                          size_t length) {
  static const uint16_t letters[] =
      u"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
      u"ŒÀÁÂÄÇÈÉÊËÌÍÎÏÒÓÔÖÙÚÛÜßœàáâäçèéêëìíîïòóôöùúûü";
  static const uint16_t punctuation[] =
      u" !\"#$%&'()=@[];:,./\\<>?_-+*`{}";
  name[0] = 0;
  if (!encoded) return;

  size_t used = 0;
  for (size_t i = 0; i < length && used < RoodPanelNameUnits - 1; ++i) {
    const unsigned glyph = (unsigned char)encoded[i];
    if (glyph == Core_TextCode_Terminator) break;
    if (glyph >= Core_TextCode_Control) {
      if (glyph == Core_TextCode_Spacing && used && name[used - 1] != ' ')
        name[used++] = ' ';
      ++i;  // In-band control with an argument byte.
      continue;
    }
    if (glyph < sizeof(letters) / sizeof(letters[0]) - 1) {
      name[used++] = letters[glyph];
    } else if (glyph >= Core_TextCode_Space &&
               glyph - Core_TextCode_Space < sizeof(punctuation) / sizeof(punctuation[0]) - 1) {
      if (glyph != Core_TextCode_Space || used != 0)
        name[used++] = punctuation[glyph - Core_TextCode_Space];
    }
  }
  while (used > 0 && name[used - 1] == ' ') --used;
  name[used] = 0;
}

void Rood_ReadStatusPanel(RoodPanelState* panel) {
  memset(panel, 0, sizeof(*panel));
  int* values = panel->values;
  if (!Boot_isGameplayActive || !Battle_characterState ||
      !Battle_characterState->stats)
    return;
  Battle_ActorStats* player = Battle_characterState->stats;
  values[0] = 1;
  values[1] = player->currentHp;
  values[2] = player->maxHp;
  values[3] = player->currentMp;
  values[4] = player->maxMp;
  values[5] = player->risk;
  values[6] = Battle_StatusIconFlags(player);
  for (int limb = 0; limb < 5; ++limb) {
    values[7 + limb * 2] = player->limbs[limb].hp;
    values[8 + limb * 2] = player->limbs[limb].maxHp;
  }

  if (!Battle_actionState || Field_controlMode != 2 ||
      Battle_actionFlowMode < 1 || Battle_actionFlowMode > 10 ||
      Battle_actionState->selection.primaryTarget.target.targetActor != 0)
    return;
  unsigned target_id;
  int limb;
  if (Battle_actionFlowMode <= 3) {
    // The sphere owns the live highlight. selectedPreview is only assigned
    // when the player confirms. Page info maps the visible row into previews.
    const int selection = Battle_GetTargetPageInfo().selected;
    if (selection < 0 || selection >= Battle_actionState->previewCount ||
        selection >= 255)
      return;
    const Battle_TargetPreview* chosen =
        &Battle_actionState->previews[selection];
    target_id = chosen->actorId;
    limb = chosen->limb;
  } else {
    const Battle_ActionRequest* action = &Battle_actionState->selection;
    if (action->targetCount == 0 || action->targets[0].targetsPosition != 0)
      return;
    target_id = action->targets[0].target.targetActor;
    limb = action->targets[0].target.targetLimb;
  }
  if (target_id >= 16 || !Battle_actors[target_id]) return;
  const Battle_ActorStats* target = Battle_actors[target_id]->stats;
  if (!target) return;
  if (limb < 0) limb = target->defaultTargetLimb;
  if (limb < 0 || limb >= 6) return;
  values[17] = 1;
  values[18] = target->currentHp;
  values[19] = target->maxHp;
  values[20] = target->currentMp;
  values[21] = target->maxMp;
  values[22] = target->enemyClass;
  values[23] = limb;
  const Battle_LimbStats* part = &target->limbs[limb];
  for (int type = 1; type <= 3; ++type) values[23 + type] = part->types[type];
  for (int affinity = 0; affinity < 7; ++affinity)
    values[27 + affinity] = part->affinities[affinity];
  values[34] = target_id;
  values[35] = target->isAnalyzed;
  Rood_DecodePanelName(panel->targetName, target->name, sizeof(target->name));
  if (part->nameIndex < sizeof(Battle_limbNames) / sizeof(Battle_limbNames[0])) {
    const char* name = Battle_limbNames[part->nameIndex];
    // Compact HUD labels are ASCII with an optional column marker.
    if (name && name[0] == '#') ++name;
    for (size_t i = 0; name && i < RoodPanelNameUnits - 1 && name[i]; ++i)
      panel->limbName[i] = (unsigned char)name[i];
  }
}
