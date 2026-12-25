#pragma once
// The model of a piece of armour or a weapon in the shops, turned with the
// mouse and brought nearer with the wheel (mhfu_model_viewer.cpp).

#include <cstdint>
#include <string>

namespace psprecomp {
class Runtime;
class GuestMemory;
}

namespace mhfu {
enum class PspButton;

void install_model_viewer(psprecomp::Runtime &rt);
// Once a frame of the game, when it has read its pad.
void model_viewer_frame(psprecomp::GuestMemory &memory);
// The pointer over it, or dragging it (480 x 272). True: it is the model's.
bool model_viewer_pointer(float x, float y, bool click);
bool model_viewer_open();
// It is open because the player opened it, and a move in the list closes it.
bool model_viewer_stays();
// The bar under the model: the key and the word there, by who draws them (and
// the game's own word, in the language it runs in); 0 and nullptr for anything else.
int model_viewer_key(std::uint32_t from, PspButton button);
const char *model_viewer_word(std::uint32_t from, const std::string &own);
} // namespace mhfu
