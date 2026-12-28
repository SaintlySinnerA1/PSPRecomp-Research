// The lighting in the game (mhfu_lighting.hpp): where the player is, and the
// look of that place for the renderer, once a picture.

#include "mhfu_lighting.hpp"

#include "ge_gpu_backend.hpp"
#include "mhfu_mods.hpp"
#include "mhfu_overlays.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

namespace mhfu {
namespace {

constexpr std::uint32_t kGame = 0x089CC558u, kStage = 0x6AF0Eu, kMap = 0x6AF10u;
constexpr float kReach = 350.0f;   // of the soft shadows: about two hunters high, so that a porch lies in the shade of its roof
constexpr int kBlend = 20;   // pictures from one look to the next, if the place changes before the player's eyes

psprecomp::Runtime *g_runtime = nullptr;
LightingChoice g_choice;
bool g_neutral = false, g_pair = false;
float g_shade = -1.0f, g_reach = kReach;   // PSPRECOMP_MHFU_SHADE
float g_fires = -1.0f, g_flicker = 0.12f;  // PSPRECOMP_MHFU_FIRES
int g_stage = -1, g_map = -1, g_left = 0;
vcs::GePictureLook g_now, g_goal, g_from;

// False: no place on screen (title, the Game Menu, between two programs).
bool where(int &stage, int &map) {
    const char *program = resident_overlay(0);
    if (std::strstr(program, "lobby_task") == nullptr && std::strstr(program, "game_task") == nullptr) return false;
    const psprecomp::GuestMemory &m = g_runtime->memory();
    const std::uint32_t game = m.load32(kGame);
    if (game < 0x08800000u || game >= 0x0A000000u - kMap - 1u) return false;
    stage = m.load16(game + kStage);
    map = m.load8(game + kMap);
    return stage != 0 && stage != 0xFF;
}

void log_counts() {
    static std::uint32_t pictures = 0;
    static std::uint64_t before = 0;
    if (++pictures % 600u != 0u) return;
    const vcs::GePictureLookCounts n = vcs::ge_gpu_backend_picture_look_counts();
    std::fprintf(stderr, "[lighting] lit %llu, shaded %llu, between %llu, no scene %llu, no clear %llu, flat first %llu, %llu lights, %llu us a picture for them\n", static_cast<unsigned long long>(n.lit), static_cast<unsigned long long>(n.shaded),
                 static_cast<unsigned long long>(n.between), static_cast<unsigned long long>(n.no_world), static_cast<unsigned long long>(n.no_clear),
                 static_cast<unsigned long long>(n.flat_first), static_cast<unsigned long long>(n.lights), static_cast<unsigned long long>((n.lights_us - before) / 600u));
    before = n.lights_us;
}

bool picture_look(vcs::GePictureLook &look, bool world) {
    log_counts();
    int stage = -1, map = -1;
    const bool here = where(stage, map);
    if (!here) stage = map = -1;
    if (stage != g_stage || map != g_map) {
        g_stage = stage;
        g_map = map;
        g_from = g_now;
        if (here) {
            const PlaceLight &row = place_light(stage, map);
            const PlaceLight l = light_with(row, g_choice);
            const bool first = !g_goal.on;
            g_goal.on = true;
            g_goal.light = l.light, g_goal.shadow = l.shadow, g_goal.contrast = l.contrast, g_goal.pivot = l.pivot, g_goal.colour = l.colour, g_goal.corners = l.corners, g_goal.glow = l.glow, g_goal.glow_from = l.glow_from, g_goal.glow_warm = l.glow_warm, g_goal.shade = g_shade >= 0.0f ? g_shade : l.shade, g_goal.fires = g_fires >= 0.0f ? g_fires : l.fires;
            if (first) g_from.pivot = l.pivot, g_from.glow_from = l.glow_from, g_from.glow_warm = l.glow_warm;
            std::fprintf(stderr, "[lighting] stage %d, map %d: %s%s\n", stage, map, row.name, world ? ", before the player's eyes" : "");
        } else {
            const float pivot = g_goal.pivot, glow_from = g_goal.glow_from, glow_warm = g_goal.glow_warm;
            g_goal = {};
            g_goal.pivot = pivot, g_goal.glow_from = glow_from, g_goal.glow_warm = glow_warm;
            std::fprintf(stderr, "[lighting] no place: the game's own look%s\n", world ? ", before the player's eyes" : "");
        }
        g_left = world ? kBlend : 0;   // behind a black screen nobody sees it change
    }
    if (g_left > 0 && !world) g_left = 0;
    const float t = g_left > 0 ? 1.0f - static_cast<float>(--g_left) / kBlend : 1.0f;
    const auto between = [&](float vcs::GePictureLook::*part) { g_now.*part = g_from.*part + (g_goal.*part - g_from.*part) * t; };
    for (float vcs::GePictureLook::*part : {&vcs::GePictureLook::light, &vcs::GePictureLook::shadow, &vcs::GePictureLook::contrast, &vcs::GePictureLook::pivot,
                                            &vcs::GePictureLook::colour, &vcs::GePictureLook::corners, &vcs::GePictureLook::glow, &vcs::GePictureLook::glow_from, &vcs::GePictureLook::glow_warm, &vcs::GePictureLook::shade, &vcs::GePictureLook::fires})
        between(part);
    g_now.on = g_goal.on || g_left > 0;
    g_now.shade_reach = g_reach;
    g_now.flicker = g_flicker;
    look = g_now;
    if (g_neutral) look = {.on = g_now.on, .neutral = true};
    look.between_too = !g_pair;
    return look.on;
}

} // namespace

void install_lighting(psprecomp::Runtime &runtime) {
    g_runtime = &runtime;
    std::string from = "the default";
    // Not in tests: they have no mods folder.
    if (const int mod = mod_index("living_world"); mod >= 0 && mod_works(mods_now(), mod)) {
        if (const std::filesystem::path folder = mod_folder("living_world"); !folder.empty()) {
            const std::filesystem::path path = folder / "lighting.ini";
            std::error_code error;
            if (std::filesystem::exists(path, error)) {
                std::ostringstream text;
                text << std::ifstream(path).rdbuf();
                g_choice = lighting_read(text.str());
                from = "lighting.ini";
            } else {
                std::ofstream(path) << lighting_text(g_choice);
            }
        }
    }
    // PSPRECOMP_MHFU_LIGHTING=original|cinematic[:strength]|neutral
    if (const char *text = std::getenv("PSPRECOMP_MHFU_LIGHTING"); text != nullptr && *text != '\0') {
        const std::string value = text;
        const std::size_t colon = value.find(':');
        g_choice = lighting_read("lighting=" + value.substr(0, colon) + (colon == std::string::npos ? "" : "\nstrength=" + value.substr(colon + 1)), LightingChoice{});
        g_neutral = value == "neutral";
        from = "PSPRECOMP_MHFU_LIGHTING";
    }
    // PSPRECOMP_MHFU_LIGHTING_PAIR=1: the pictures between keep the game's look, for before and after of one moment.
    if (const char *text = std::getenv("PSPRECOMP_MHFU_LIGHTING_PAIR"); text != nullptr && *text == '1') g_pair = true;
    // PSPRECOMP_MHFU_SHADE=strength[:reach]: the soft shadows alone, in every place.
    if (const char *text = std::getenv("PSPRECOMP_MHFU_SHADE"); text != nullptr && *text != '\0') {
        char *end = nullptr;
        g_shade = std::max(0.0f, std::strtof(text, &end));
        if (*end == ':') g_reach = std::max(1.0f, std::strtof(end + 1, nullptr));
    }
    // PSPRECOMP_MHFU_FIRES=strength[:flicker]: the light of flames and lamps, in every place.
    if (const char *text = std::getenv("PSPRECOMP_MHFU_FIRES"); text != nullptr && *text != '\0') {
        char *end = nullptr;
        g_fires = std::max(0.0f, std::strtof(text, &end));
        if (*end == ':') g_flicker = std::clamp(std::strtof(end + 1, nullptr), 0.0f, 1.0f);
    }
    const bool on = g_shade > 0.0f || g_fires > 0.0f || g_neutral || (g_choice.cinematic && g_choice.strength > 0.0f);
    std::fprintf(stderr, "[lighting] %s, strength %.2f (%s)\n", g_neutral ? "neutral" : g_choice.cinematic && g_choice.strength > 0.0f ? "cinematic" : on ? "soft shadows alone" : "original", static_cast<double>(g_choice.strength), from.c_str());
    if (on) vcs::ge_gpu_backend_set_picture_look(&picture_look);
}

} // namespace mhfu
