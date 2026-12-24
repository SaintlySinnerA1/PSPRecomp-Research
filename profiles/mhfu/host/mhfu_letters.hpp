#pragma once
// Letters for what the host draws over the picture, as the game shows its own.

#include <cstdint>
#include <string>

namespace mhfu {
void letters_ready();   // makes them, once
constexpr float kLetters = 8.6f;   // a letter is 6.9 wide then, as on the game's quest pages
// With the game's dark edge. align: 0 left, 1 middle, 2 right.
void letters(float x, float y, const std::string &s, std::uint32_t rgba, int align = 0, float size = kLetters, float a = 1.0f);
float letters_width(const std::string &s, float size = kLetters);
} // namespace mhfu
