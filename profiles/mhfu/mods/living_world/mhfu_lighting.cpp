// The lighting in the game (mhfu_lighting.hpp): where the player is, and the
// look of that place for the renderer, once a picture.

#include "mhfu_lighting.hpp"

#include "ge_gpu_backend.hpp"
#include "mhfu_map_look.hpp"
#include "mhfu_mods.hpp"
#include "mhfu_overlays.hpp"
#include "mhfu_stage_edit.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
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
// The lights of the place, set by 0x08860A04 from the place's own data: where the first one, its sun, stands, and whose they are.
constexpr std::uint32_t kLights = 0x08A62D78u, kFirstLight = 0xE0u, kLightsStage = 0x15Cu;
// The area on a hunt: its object, whether its sky has a glare (2: all of them, caves too, with a made-up place), and where that is, far out.
constexpr std::uint32_t kArea = 0x09A4F1A0u, kSkyKind = 0x330u, kInTheSky = 0x3A4u;
constexpr float kReach = 350.0f;   // of the soft shadows: about two hunters high, so that a porch lies in the shade of its roof
constexpr int kBlend = 20;   // pictures from one look to the next, if the place changes before the player's eyes

psprecomp::Runtime *g_runtime = nullptr;
LightingChoice g_choice;
bool g_neutral = false, g_pair = false, g_pair_sun = false, g_pair_ground = false;
float g_shade = -1.0f, g_reach = kReach;   // PSPRECOMP_MHFU_SHADE
float g_fires = -1.0f, g_flicker = 0.12f;  // PSPRECOMP_MHFU_FIRES
float g_sun = -1.0f;                       // PSPRECOMP_MHFU_SUN
bool g_sun_all = false;                    // the same: in every place
constexpr int kPokkeStage = 139;
std::uint32_t g_places = 0u;
unsigned g_built = 0u;                     // stage_edit_model_generation
int g_built_left = 0;                      // pictures
// What the sun adds to a point, and what one out of it loses: warm light, cool shade.
constexpr std::array<float, 3> kSunLight{0.14f, 0.09f, 0.0f}, kSunDark{1.0f, 0.88f, 0.66f};
// The moon: silver light, and its shade is blue.
constexpr std::array<float, 3> kMoonLight{0.0f, 0.09f, 0.20f}, kMoonDark{1.0f, 0.93f, 0.76f};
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
    return stage != 0 && (stage != 0xFF || map == 30);   // 255 is an area of the Great Forest by day
}

// False: not known.
bool light_of(int stage, std::array<float, 3> &from) {
    const psprecomp::GuestMemory &m = g_runtime->memory();
    const std::uint32_t lights = m.load32(kLights);
    if (lights < 0x08800000u || lights >= 0x0A000000u - kLightsStage - 2u || m.load16(lights + kLightsStage) != stage) return false;
    for (std::uint32_t c = 0u; c < 3u; ++c) from[c] = std::bit_cast<float>(m.load32(lights + kFirstLight + 4u * c));
    return true;
}

// Where the sky's glare is, as a direction of length 1: the sun or moon, where one is painted. False: not on a hunt.
bool in_the_sky(std::array<float, 3> &at) {
    if (std::strstr(resident_overlay(0), "game_task") == nullptr) return false;
    const psprecomp::GuestMemory &m = g_runtime->memory();
    const auto inside = [](std::uint32_t p, std::uint32_t size) { return p >= 0x08800000u && p < 0x0A000000u - size && (p & 3u) == 0u; };
    const std::uint32_t holder = m.load32(kArea);
    const std::uint32_t area = inside(holder, 4u) ? m.load32(holder) : 0u;
    if (!inside(area, kInTheSky + 12u) || m.load8(area + kSkyKind) != 2u) return false;
    for (std::uint32_t c = 0u; c < 3u; ++c) at[c] = std::bit_cast<float>(m.load32(area + kInTheSky + 4u * c));
    const float far = std::hypot(at[0], at[1], at[2]);
    if (!std::isfinite(far) || far < 1000.0f) return false;
    for (float &c : at) c /= far;
    return true;
}

// The card under a large monster: 552 corners, whatever monster (LEARNINGS 2026-12-29).
constexpr std::uint32_t kGroundShadow = 552u;
bool g_on_ground = true;

void log_counts() {
    static std::uint32_t pictures = 0;
    static std::uint64_t before = 0, sun_before = 0;
    if (++pictures % 600u != 0u) return;
    const vcs::GePictureLookCounts n = vcs::ge_gpu_backend_picture_look_counts();
    std::fprintf(stderr, "[lighting] lit %llu, shaded %llu, between %llu, no scene %llu, no clear %llu, flat first %llu, %llu lights, %llu us a picture for them, sun: %llu pieces of the place, drawn %llu times, %llu moving, %llu us, %llu round shadows laid on the ground\n", static_cast<unsigned long long>(n.lit), static_cast<unsigned long long>(n.shaded),
                 static_cast<unsigned long long>(n.between), static_cast<unsigned long long>(n.no_world), static_cast<unsigned long long>(n.no_clear),
                 static_cast<unsigned long long>(n.flat_first), static_cast<unsigned long long>(n.lights), static_cast<unsigned long long>((n.lights_us - before) / 600u), static_cast<unsigned long long>(n.sun_pieces), static_cast<unsigned long long>(n.sun_far), static_cast<unsigned long long>(n.sun_moving), static_cast<unsigned long long>((n.sun_us - sun_before) / 600u), static_cast<unsigned long long>(n.on_ground));
    before = n.lights_us, sun_before = n.sun_us;
}

bool picture_look(vcs::GePictureLook &look, bool world) {
    log_counts();
    int stage = -1, map = -1;
    const bool here = where(stage, map);
    if (!here) stage = map = -1;
    // The village editor builds the place anew while one stands in it: its pieces are other ones then.
    // Again a little later: pictures already sent still have the old ones.
    if (const unsigned built = stage_edit_model_generation(); built != g_built) g_built = built, g_built_left = 10, g_now.place = ++g_places;
    else if (g_built_left > 0 && --g_built_left == 0) g_now.place = ++g_places;
    if (stage != g_stage || map != g_map) {
        g_stage = stage;
        g_map = map;
        g_now.place = ++g_places;
        g_from = g_now;
        if (here) {
            const PlaceLight &row = place_light(stage, map);
            const PlaceLight l = light_with(row, g_choice);
            const bool first = !g_goal.on;
            g_goal.on = true;
            g_goal.light = l.light, g_goal.shadow = l.shadow, g_goal.contrast = l.contrast, g_goal.pivot = l.pivot, g_goal.colour = l.colour, g_goal.corners = l.corners, g_goal.glow = l.glow, g_goal.glow_from = l.glow_from, g_goal.glow_warm = l.glow_warm, g_goal.shade = g_shade >= 0.0f ? g_shade : l.shade, g_goal.fires = g_fires >= 0.0f ? g_fires : l.fires, g_goal.sun = g_sun >= 0.0f && (row.sun > 0.0f || g_sun_all) ? g_sun : l.sun;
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
                                            &vcs::GePictureLook::colour, &vcs::GePictureLook::corners, &vcs::GePictureLook::glow, &vcs::GePictureLook::glow_from, &vcs::GePictureLook::glow_warm, &vcs::GePictureLook::shade, &vcs::GePictureLook::fires, &vcs::GePictureLook::sun})
        between(part);
    g_now.on = g_goal.on || g_left > 0;
    g_now.shade_reach = g_reach;
    g_now.flicker = g_flicker;
    if (std::array<float, 3> light{}, sky{}, from{}; g_now.sun > 0.0f && g_stage >= 0 && light_of(g_stage, light) && shadow_from(g_map, light, in_the_sky(sky) ? &sky : nullptr, from)) g_now.sun_from = from; else g_now.sun = 0.0f;
    if (static int said = -1; g_stage >= 0 && said != g_stage * 256 + g_map)
        if (std::array<float, 3> light{}, sky{}; light_of(g_stage, light)) {
            said = g_stage * 256 + g_map;
            const float size = std::hypot(light[0], light[1], light[2]);
            const bool seen = in_the_sky(sky);
            std::fprintf(stderr, "[lighting] stage %d: its light from (%.3f %.3f %.3f), in the sky (%.3f %.3f %.3f)%s\n", g_stage, static_cast<double>(light[0] / size), static_cast<double>(light[1] / size), static_cast<double>(light[2] / size),
                         static_cast<double>(sky[0]), static_cast<double>(sky[1]), static_cast<double>(sky[2]), seen ? "" : ": not known");
        }
    const bool night = by_night(g_map);
    g_now.sun_light = night ? kMoonLight : kSunLight, g_now.sun_dark = night ? kMoonDark : kSunDark;
    g_now.sky_wall = g_stage == kPokkeStage ? map_look_clouds() : std::array<float, 4>{};
    g_now.ground_shadow = g_on_ground ? kGroundShadow : 0u;
    look = g_now;
    if (g_neutral) look = {.on = g_now.on, .neutral = true};
    look.between_too = !g_pair, look.between_sun = !g_pair_sun, look.between_ground = !g_pair_ground;
    return look.on;
}

} // namespace

void install_lighting(psprecomp::Runtime &runtime) {
    g_runtime = &runtime;
    // Part of the Living World: on with it, off without it, unless its file says otherwise.
    const char *living_world = std::getenv("PSPRECOMP_MHFU_LIVING_WORLD");
    g_choice.cinematic = living_world != nullptr && *living_world == '1';
    std::string from = "the default";
    // The file: not in tests, they have no mods folder.
    if (const int mod = mod_index("living_world"); mod >= 0 && mod_works(mods_now(), mod)) {
        if (const std::filesystem::path folder = mod_folder("living_world"); !folder.empty()) {
            const std::filesystem::path path = folder / "lighting.ini";
            std::error_code error;
            if (std::filesystem::exists(path, error)) {
                std::ostringstream text;
                text << std::ifstream(path).rdbuf();
                g_choice = lighting_read(text.str(), g_choice);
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
    // PSPRECOMP_MHFU_LIGHTING_PAIR=1: the pictures between keep the game's look, for before and after of one moment; =sun: they lack the sun's shadows alone; =ground: they have the game's round shadows.
    if (const char *text = std::getenv("PSPRECOMP_MHFU_LIGHTING_PAIR"); text != nullptr) g_pair = *text == '1', g_pair_sun = std::strcmp(text, "sun") == 0, g_pair_ground = std::strcmp(text, "ground") == 0;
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
    // PSPRECOMP_MHFU_GROUND_SHADOW=0: the round shadows under monsters as the game draws them, flat cards.
    if (const char *text = std::getenv("PSPRECOMP_MHFU_GROUND_SHADOW"); text != nullptr) g_on_ground = *text != '0';
    // PSPRECOMP_MHFU_SUN=strength[:all]: the shadows of the sun, where there is one, or in every place.
    if (const char *text = std::getenv("PSPRECOMP_MHFU_SUN"); text != nullptr && *text != '\0') {
        g_sun = std::clamp(std::strtof(text, nullptr), 0.0f, 0.95f);
        g_sun_all = std::strstr(text, ":all") != nullptr;
    }
    const bool on = g_shade > 0.0f || g_fires > 0.0f || g_sun > 0.0f || g_neutral || (g_choice.cinematic && g_choice.strength > 0.0f);
    std::fprintf(stderr, "[lighting] %s, strength %.2f (%s)\n", g_neutral ? "neutral" : g_choice.cinematic && g_choice.strength > 0.0f ? "cinematic" : on ? "soft shadows alone" : "original", static_cast<double>(g_choice.strength), from.c_str());
    if (on) vcs::ge_gpu_backend_set_picture_look(&picture_look);
}

} // namespace mhfu
