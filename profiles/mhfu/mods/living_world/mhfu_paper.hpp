#pragma once
// The game's quest paper and its button signs, for pages of our own. Read out of
// the game's memory as it runs: nothing of them is in this repository.

#include <cstdint>

namespace psprecomp { class GuestMemory; }

namespace mhfu {

enum class PaperSign { Green, Square, Cross, Circle };   // Green: a piece of the prompt's band
void paper_ready(const psprecomp::GuestMemory &m);       // takes them, once
void paper(float x, float y, float w, float h);          // plain where the game's is not there
// A button's sign: the player's own key for it, while the keys are in use.
void paper_sign(PaperSign sign, float x, float y, float w, float h, std::uint32_t rgba);

}  // namespace mhfu
