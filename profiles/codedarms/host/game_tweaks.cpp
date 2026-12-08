// Small changes to how the original game behaves, each behind a setting.
//
// ModernAmmoCount ([Display]): the game keeps one count per gun of every
// round you carry, the ones in the gun included -- Weapon_ConsumeRound
// (0x0884A0C4) takes a shot off the clip and off that count, Weapon_Reload
// (0x0884A144) just refills the clip from it -- and the HUD shows clip / count,
// so both numbers fall with each shot. Player_UpdateHud (0x0889EFF0) passes
// them to Hud_SetAmmo (0x08861438, a0 hud, a1 clip, a2 count); the tweak shows
// count - clip there instead: the rounds outside the gun, which only fall when
// you reload. Only that call (return address 0x0889F0E0) is changed: guns with
// charges (+0x58) go through the call before it, and the empty-hands one after.

#include "game_tweaks.hpp"

#include "mod_hooks.hpp"
#include "vcs_config.hpp"

#include <cstdint>
#include <cstdlib>
#include <iostream>

namespace vcs {
namespace {

constexpr std::uint32_t kHudSetAmmo = 0x08861438u;
constexpr std::uint32_t kAfterGunAmmoCall = 0x0889F0E0u;

bool g_synced = false;

bool on_hud_set_ammo(psprecomp::Runtime &, psprecomp::AllegrexContext &ctx, mod::HookPhase phase) {
    if (phase != mod::HookPhase::before || ctx.gpr[31] != kAfterGunAmmoCall) return false;
    const auto clip = static_cast<std::int32_t>(ctx.gpr[5]);
    const auto count = static_cast<std::int32_t>(ctx.gpr[6]);
    if (clip > 0 && count >= clip) ctx.set_gpr(6, static_cast<std::uint32_t>(count - clip));
    return false;
}

} // namespace

void game_tweaks_sync(psprecomp::Runtime &runtime) {
    if (g_synced) return;
    g_synced = true;
    const char *env = std::getenv("PSPRECOMP_MODERN_AMMO");
    const bool ammo = env != nullptr ? std::atoi(env) != 0 : vcs_configuration().display.modern_ammo_count;
    if (ammo) mod::set_native_hook(runtime, kHudSetAmmo, on_hud_set_ammo);
    std::cerr << "[tweaks] modern ammo count " << (ammo ? "on" : "off") << "\n";
}

} // namespace vcs
