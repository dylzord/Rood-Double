#pragma once

#include <span>

#include "Core/Types.hpp"

namespace VS::Android::ComboHelper {
void Initialize(std::span<const u8> itemNames);
void Update(bool lowerAttached);
}
