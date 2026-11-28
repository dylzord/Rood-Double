#pragma once

#include <array>
#include <cstddef>

#include "Content/StringTables.h"

namespace VS::Game::Items {
struct BladeFamily {
  int first, end;
};

// BLADE.SYD orders each design by tier. Axes and maces have separate
// progressions even though they share a combat category and Break Arts.
constexpr BladeFamily FindBladeFamily(int id) {
  constexpr std::array starts{
      Text_Menu_ITEMNAME_BIN_Index_battleKnife,
      Text_Menu_ITEMNAME_BIN_Index_spatha,
      Text_Menu_ITEMNAME_BIN_Index_broadSword,
      Text_Menu_ITEMNAME_BIN_Index_handAxe,
      Text_Menu_ITEMNAME_BIN_Index_goblinClub,
      Text_Menu_ITEMNAME_BIN_Index_guisarme,
      Text_Menu_ITEMNAME_BIN_Index_wizardStaff,
      Text_Menu_ITEMNAME_BIN_Index_langdebeve,
      Text_Menu_ITEMNAME_BIN_Index_spear,
      Text_Menu_ITEMNAME_BIN_Index_gastraphBow,
      Text_Menu_ITEMNAME_BIN_Index_item91,
  };
  for (std::size_t i = 1; i < starts.size(); ++i) {
    if (id >= starts[i - 1] && id < starts[i]) return {starts[i - 1], starts[i]};
  }
  return {};
}

constexpr int BladeTier(int id) {
  const auto family = FindBladeFamily(id);
  return family.first == 0 ? 0 : id - family.first + 1;
}
}  // namespace VS::Game::Items
