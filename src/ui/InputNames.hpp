#pragma once

#include <string>

// German display names for the plain-int key and gamepad codes of InputBindings.

namespace horror {

std::string keyDisplayName(int scancode);
std::string padDisplayName(int code);

} // namespace horror
