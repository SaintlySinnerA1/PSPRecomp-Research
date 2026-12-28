#pragma once
// "Where to?": the places one can go to from the village's gate without a quest,
// on the game's quest paper.

#include <cstdint>
#include <string>
#include <vector>

namespace psprecomp { class GuestMemory; }

namespace mhfu {

struct RoamRow { std::string place, there; };   // there: who of the village is out there, or nothing

void roam_page_show(const std::vector<RoamRow> &rows, int row);
void roam_page_close();
bool roam_page_open();
// Once per vblank while in the village: the row chosen just now, else -1.
int roam_page_vblank(const psprecomp::GuestMemory &m);

}  // namespace mhfu
