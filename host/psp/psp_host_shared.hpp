#pragma once
// Parts of the PSP host (vcs_profile.cpp) that game adapters use. Kept small
// on purpose: an adapter needing more should ask for a named function here,
// not reach into vcs_profile.cpp's internals.

#include <cstdint>

namespace psprecomp {
class Runtime;
struct AllegrexContext;
}

namespace vcs {

// Displayed vblanks since boot (60 per second of game time).
const std::uint64_t &host_display_vblank_index();
// True while a mod menu has the pad (the game sees no buttons).
const bool &host_mod_input_captured();
// The menu-click navigator: a click on a highlighted menu row steers the
// D-pad there and presses Cross. `gameplay` stops it while the player plays.
void host_run_click_navigator(bool gameplay);
// The colour of a game's menu highlight, for the navigator: true for a pixel
// of the selected item's marker. nullptr (the default) is Coded Arms' orange.
using MenuHighlightColor = bool (*)(int r, int g, int b);
// text, when given, is the colour of a chosen word in a question ("[Yes] - No"),
// looked for first: such a question can stand over a list with its own marker.
void host_set_menu_highlight(MenuHighlightColor color, MenuHighlightColor text = nullptr);
// A game's own pointer handling for menus it knows, tried before the
// navigator's D-pad walk. Given the pointer (0..1 on the picture) and
// whether it clicked, it returns kMenuPointerUnknown to leave the pointer to
// the navigator, or the buttons to press once (0: nothing; a click on a row
// it selected directly returns Cross).
constexpr std::uint32_t kMenuPointerUnknown = 0xFFFFFFFFu;
using MenuPointer = std::uint32_t (*)(float u, float v, bool click);
void host_set_menu_pointer(MenuPointer pointer);
// For a game that waits for a GE callback's flag in a loop with no system
// call (on the PSP an interrupt sets it): with the GE on its own thread
// (PSPRECOMP_GE_ASYNC=1), finish the GE work now and start the callbacks it
// left. Call from a hook at the waiting function's entry, with ctx.pc there.
// True when the hook must not run the function yet: a callback was started
// (ctx now runs it and comes back to ctx.pc), or the GE failed and the run
// stops. False otherwise (no GE thread, nothing pending): run it.
bool host_ge_settle_for_poll(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx);
// Whether the game is held to its own speed (PSPRECOMP_FRAME_LIMIT, off in tests).
bool host_frame_limiter_on();

} // namespace vcs
