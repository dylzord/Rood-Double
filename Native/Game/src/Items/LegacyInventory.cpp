#include "Items/LegacyInventory.h"

#include <string.h>

#include <stdexcept>

#define COPY_CATEGORIES(target, source) \
  COPY_CATEGORY(weapons);               \
  COPY_CATEGORY(shields);               \
  COPY_CATEGORY(blades);                \
  COPY_CATEGORY(grips);                 \
  COPY_CATEGORY(armor);                 \
  COPY_CATEGORY(gems);                  \
  COPY_CATEGORY(misc)

void Items_Inventory_LoadLegacy(Items_Inventory* target, const void* bytes) {
  const auto* source = static_cast<const Items_LegacyInventory*>(bytes);
  memset(target, 0, sizeof *target);
#define COPY_CATEGORY(field) \
  memcpy(target->field, source->field, sizeof source->field)
  COPY_CATEGORIES(target, source);
#undef COPY_CATEGORY
}

void Items_Inventory_LoadLegacyOrder(
    Items_InventoryIndices* target,
    const Items_LegacyInventoryIndices* source) {
  memset(target, 0, sizeof *target);
#define COPY_CATEGORY(field) \
  memcpy(target->field, source->field, sizeof source->field)
  COPY_CATEGORIES(target, source);
#undef COPY_CATEGORY
}

void Items_Inventory_StoreLegacy(
    Items_LegacyInventory* target,
    const Items_Inventory* source) noexcept(false) {
  // Native saves store every slot. Never silently truncate an original-card
  // export.
  const unsigned char* end;
  const unsigned char* cursor;
#define COPY_CATEGORY(field)                                                 \
  cursor = (const unsigned char*)source->field + sizeof target->field;       \
  end = (const unsigned char*)(source->field + sizeof source->field /        \
                                                   sizeof source->field[0]); \
  while (cursor < end) {                                                     \
    if (*cursor++)                                                           \
      throw std::runtime_error(                                              \
          "Original PS1 save inventory capacity exceeded");                  \
  }                                                                          \
  memcpy(target->field, source->field, sizeof target->field)
  COPY_CATEGORIES(target, source);
#undef COPY_CATEGORY
}

void Items_Inventory_StoreLegacyOrder(Items_LegacyInventoryIndices* target,
                                      const Items_InventoryIndices* source) {
#define COPY_CATEGORY(field) \
  memcpy(target->field, source->field, sizeof target->field)
  COPY_CATEGORIES(target, source);
#undef COPY_CATEGORY
}
#undef COPY_CATEGORIES
