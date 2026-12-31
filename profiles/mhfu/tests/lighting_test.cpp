// The lighting's rows and its settings file, without the game.
#include "mhfu_lighting.hpp"

#include <cmath>
#include <cstdio>
#include <string>

using namespace mhfu;
static int g_bad = 0;
static void check(bool ok, const char *what) { if (!ok) { ++g_bad; std::printf("%s\n", what); } }

int main() {
    const auto name = [](int stage, int map) { return std::string(place_light(stage, map).name); };
    check(name(139, 0) == "Pokke" && name(46, 0) == "Pokke Farm" && name(66, 0) == "a house" && name(85, 0) == "the Guild Hall", "the village");
    check(name(98, 11) == "the Snowy Mountains" && name(97, 11) == "the peak" && name(93, 11) == "a cave in the snow", "the Snowy Mountains by day");
    check(name(107, 21) == "night" && name(102, 21) == "a cave in the snow", "the Snowy Mountains by night");
    check(name(140, 3) == "the Desert" && name(45, 17) == "night" && name(50, 17) == "a cave", "the Desert");
    check(name(110, 6) == "the Jungle" && name(1, 20) == "night" && name(16, 18) == "night" && name(151, 4) == "the Swamp", "the Jungle and the Swamp");
    check(name(169, 5) == "the Volcano" && name(169, 19) == "the Volcano" && name(21, 2) == "the Forest and Hills", "the Volcano and the Forest");
    check(name(25, 7) == "another place" && name(9999, 255) == "another place", "an unknown place");
    // Never so strong that the shader's curve turns round: contrast up to 0.25 keeps it rising for each pivot.
    for (int map = 0; map < 32; ++map)
        for (int stage = 0; stage < 267; ++stage) {
            const PlaceLight l = light_with(place_light(stage, map), {true, 2.0f, 2.0f});
            check(l.contrast >= 0 && l.contrast <= 0.25f && l.corners <= 0.5f && std::fabs(l.light) <= 0.2f && std::fabs(l.shadow) <= 0.2f && l.pivot > 0 && l.pivot < 1 && l.glow >= 0 && l.glow <= 1 && l.glow_from >= 0.5f && l.glow_from < 1, "a look out of bounds");
            float before = -1.0f;
            for (int i = 0; i <= 255; ++i) {
                const float c = i / 255.0f, v = c + 4 * l.contrast * c * (1 - c) * (c - l.pivot);
                check(v >= before && v >= 0 && v <= 1.0001f, "the contrast curve falls");
                before = v;
            }
        }
    // The sun: by day, under the sky, on six maps.
    const auto sun = [](int stage, int map) { return place_light(stage, map).sun; };
    check(sun(139, 0) == 38 && sun(46, 0) == 38 && sun(85, 0) == 0 && sun(66, 0) == 0, "the village's sun");
    check(sun(98, 11) == 38 && sun(97, 11) == 20 && sun(93, 11) == 0 && sun(141, 3) == 38 && sun(140, 3) == 20 && sun(144, 3) == 0 && sun(147, 3) == 0, "the sun on snow and sand");
    check(sun(110, 6) == 38 && sun(111, 6) == 20 && sun(119, 6) == 0 && sun(39, 2) == 38 && sun(38, 2) == 20 && sun(35, 2) == 0 && sun(161, 5) == 38 && sun(167, 5) == 0, "the sun in the Jungle, the Forest and the Volcano");
    check(name(247, 30) == "the Great Forest" && name(255, 30) == "a cave" && name(257, 31) == "night" && name(264, 31) == "a cave", "the Great Forest");
    check(sun(47, 17) == 34 && sun(45, 17) == 18 && sun(50, 17) == 0 && sun(108, 21) == 34 && sun(107, 21) == 18 && sun(106, 21) == 18 && sun(102, 21) == 0 && sun(1, 20) == 0 && sun(16, 18) == 0 && sun(261, 31) == 0, "the moon");
    int suns = 0;
    // The soft shadows: in every place, never past what the shader takes, and as the file says.
    for (int map = 0; map < 32; ++map)
        for (int stage = 0; stage < 267; ++stage) {
            const PlaceLight &row = place_light(stage, map);
            check(row.shade >= 50 && row.shade <= 100, "a place without its soft shadows");
            check(light_with(row, {true, 2.0f, 1.0f, 1.0f, 2.0f}).shade <= 1.5f, "soft shadows too dark");
            check(light_with(row, {true, 1.0f, 1.0f, 1.0f, 0.0f}).shade == 0.0f, "soft shadows that stay on");
            check(row.fires >= 40 && row.fires <= 130, "a place whose fires give no light");
            // None in the Swamp, nor in a cave or a house; by night the moon's, never as strong.
            suns += row.sun > 0.0f ? 1 : 0;
            check(row.sun >= 0.0f && row.sun <= 60.0f && (row.sun == 0.0f || (map != 4 && (!by_night(map) || row.sun <= 34.0f) && std::string(row.name).find("cave") == std::string::npos && row.name != std::string("a house") && row.name != std::string("the Guild Hall"))), "a sun where there is none");
            check(light_with(row, {true, 2.0f, 1.0f, 1.0f, 1.0f, 1.0f, 2.0f}).sun <= 0.9f && light_with(row, {true, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f}).sun == 0.0f && light_with(row, {}).sun == 0.0f, "a sun that stays on, or black shadows");
            check(light_with(row, {true, 2.0f, 1.0f, 1.0f, 1.0f, 2.0f}).fires <= 1.8f, "fires that burn the picture white");
            check(light_with(row, {true, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f}).fires == 0.0f && light_with(row, {}).fires == 0.0f, "fires that stay on");
        }
    check(suns == 38 && sun(145, 3) == 38, "areas with a sun");
    // Which way they fall: by day as the game lights people, by night away from the moon one sees, and never too long.
    const std::array<float, 3> light{0.0f, 1.0f, 1.0f}, moon{0.647f, 0.187f, 0.739f}, high{0.1f, 0.99f, 0.1f}, below{0.7f, -0.2f, 0.7f}, flat{1.0f, 0.1f, 0.0f};
    std::array<float, 3> from{};
    check(shadow_from(3, light, &moon, from) && from == light && shadow_from(17, light, nullptr, from) && from == light, "by the game's light");
    check(shadow_from(17, light, &moon, from) && std::fabs(from[0] / from[2] - moon[0] / moon[2]) < 1e-3f && std::fabs(from[1] / std::hypot(from[0], from[2]) - 0.84f) < 1e-3f, "away from the moon");
    check(shadow_from(17, light, &high, from) && std::fabs(from[1] / std::hypot(from[0], from[2]) - 7.0f) < 1e-2f && shadow_from(17, light, &below, from) && from[1] > 0.5f && shadow_from(21, light, &moon, from) && from == light, "a high moon, and one below the edge");
    check(!shadow_from(3, flat, nullptr, from) && !shadow_from(17, {0.0f, 0.0f, 0.0f}, nullptr, from) && by_night(17) && by_night(21) && by_night(31) && !by_night(16) && !by_night(30) && !by_night(0), "a light too low, and which maps are night");
    check(lighting_read("shadows = 0.5\n").shadows == 0.5f && lighting_read("shadows = 9\n").shadows == 2.0f && lighting_read("lighting = cinematic\n").shadows == 1.0f, "shadows");
    check(lighting_read(lighting_text({true, 1.0f, 1.0f, 1.0f, 0.25f})).shadows == 0.25f, "shadows read as written");
    check(lighting_read("sun = 0.5\n").sun == 0.5f && lighting_read("lighting = cinematic\n").sun == 1.0f && lighting_read(lighting_text({true, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.25f})).sun == 0.25f, "the sun");
    check(lighting_read("fires = 0.5\n").fires == 0.5f && lighting_read("lighting = cinematic\n").fires == 1.0f && lighting_read(lighting_text({true, 1.0f, 1.0f, 1.0f, 1.0f, 0.25f})).fires == 0.25f, "fires");
    // Snow must not turn to milk.
    check(place_light(139, 0).glow <= 5 && place_light(98, 11).glow <= 5 && place_light(97, 11).glow <= 5, "too much glow on snow");
    const PlaceLight off = light_with(place_light(139, 0), {});
    check(off.light == 0 && off.shadow == 0 && off.contrast == 0 && off.colour == 0 && off.corners == 0 && off.glow == 0 && off.shade == 0, "original is not nothing");
    check(!lighting_read("").cinematic && lighting_read("Lighting = Cinematic ; yes\nstrength=0.5\n").cinematic, "the file");
    check(lighting_read("strength = 0.5\n").strength == 0.5f && lighting_read("strength = 9\n").strength == 2.0f && lighting_read("strength = -1\n").strength == 0.0f, "strength");
    check(lighting_read("strength = lots\n").strength == 1.0f && lighting_read("strength =\n").strength == 1.0f && lighting_read("strength = nan\n").strength == 1.0f, "a slip of the pen");
    check(!lighting_read("lighting = cinematc\n").cinematic && lighting_read("lighting = cinematc\n", {true}).cinematic, "a word it does not know");
    const LightingChoice kept = lighting_read(lighting_text({true, 1.5f, 0.25f, 0.75f}));
    check(kept.cinematic && kept.strength == 1.5f && kept.corners == 0.25f && kept.glow == 0.75f, "read as written");
    std::printf("lighting: %s\n", g_bad == 0 ? "all passed" : "FAILED");
    return g_bad == 0 ? 0 : 1;
}
