#include "Field/Convenience.h"

namespace {
bool save_anywhere = false;
bool workshop_anywhere = false;
// The original seventh workshop entry accepts every equipment material.
constexpr int kAllMaterialsWorkshop = 6;
}  // namespace

void Field_SetConvenienceOptions(int save, int workshop) {
  save_anywhere = save != 0;
  workshop_anywhere = workshop != 0;
}

int Field_CanSaveAtLocation(int save_point, int saving_disabled) {
  return save_anywhere || (save_point != 0 && saving_disabled == 0);
}

int Field_WorkshopForLocation(int workshop) {
  return workshop_anywhere ? kAllMaterialsWorkshop : workshop;
}
