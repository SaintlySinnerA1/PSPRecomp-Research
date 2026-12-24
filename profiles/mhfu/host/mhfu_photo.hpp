#pragma once
// The photo key (P): the picture as a PNG and beside it a text with where
// the hunter stood and the camera looked, so that somebody else can go to the
// same spot and see what the player means.

#include <string>

namespace psprecomp { class GuestMemory; }

namespace mhfu {

struct StageEditView;

// Once per vblank, after the HUD list was begun.
// PSPRECOMP_MHFU_PHOTOS_DIR: the folder (else photos beside the executable);
// =0: no photo key.
void photo_vblank(const psprecomp::GuestMemory &memory, const StageEditView &view);

// The number of the next photo: one more than the highest in the folder's names
// ("photo_012_..."), so that one can be spoken of as "photo 12".
int photo_number(const std::string &file_name);   // 0: not a photo

} // namespace mhfu
