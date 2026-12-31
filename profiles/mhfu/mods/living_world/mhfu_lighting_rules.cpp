// Which place has which light, and the settings file (mhfu_lighting.hpp), without the game.

#include "mhfu_lighting.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <sstream>

namespace mhfu {
namespace {

// The same numbers as in tools/test/look_sheet.js, which tries them on pictures.
//                               light shadow contrast pivot colour glow, from, warm corners shade fires
constexpr PlaceLight kPokke{"Pokke", 5, -7, 8, 0.65f, 8, 4, 0.85f, 0, 10, 90, 45};
constexpr PlaceLight kFarm{"Pokke Farm", 5, -7, 8, 0.65f, 8, 4, 0.85f, 0, 10, 90, 45};
constexpr PlaceLight kHouse{"a house", 6, 2, 6, 0.35f, 3, 40, 0.75f, 0, 10, 100, 80};
constexpr PlaceLight kHall{"the Guild Hall", 8, 3, 8, 0.35f, 5, 60, 0.75f, 0, 12, 100, 60};
constexpr PlaceLight kSnowy{"the Snowy Mountains", 2, -7, 8, 0.60f, 6, 4, 0.85f, 0, 10, 90, 60};
constexpr PlaceLight kPeak{"the peak", -1, -4, 5, 0.70f, 0, 3, 0.85f, 0, 8, 90, 60};
constexpr PlaceLight kSnowCave{"a cave in the snow", -4, -6, 6, 0.30f, 0, 25, 0.80f, 0, 10, 90, 120};
constexpr PlaceLight kDesert{"the Desert", 8, 2, 10, 0.40f, 5, 15, 0.85f, 0, 8, 100, 50};
constexpr PlaceLight kJungle{"the Jungle", 4, -2, 8, 0.40f, 8, 15, 0.85f, 0, 8, 100, 80};
constexpr PlaceLight kSwamp{"the Swamp", 0, -3, 8, 0.45f, -4, 15, 0.85f, 0, 8, 100, 90};
constexpr PlaceLight kVolcano{"the Volcano", 8, 3, 8, 0.30f, 5, 60, 0.65f, 0.6f, 8, 100, 110};
constexpr PlaceLight kForest{"the Forest and Hills", 5, -2, 8, 0.40f, 7, 15, 0.85f, 0, 8, 100, 80};
constexpr PlaceLight kGreat{"the Great Forest", 6, 0, 6, 0.40f, 6, 15, 0.85f, 0, 8, 100, 80};   // dark by itself, under its leaves
constexpr PlaceLight kNight{"night", -3, -4, 3, 0.15f, 0, 30, 0.80f, 0, 4, 80, 130};
constexpr PlaceLight kCave{"a cave", -2, -4, 5, 0.30f, 0, 25, 0.80f, 0, 10, 90, 120};
constexpr PlaceLight kOther{"another place", 0, -2, 6, 0.40f, 2, 10, 0.85f, 0, 6, 80, 60};

bool among(int stage, std::initializer_list<int> list) { return std::find(list.begin(), list.end(), stage) != list.end(); }

std::string trimmed(const std::string &text) {
    std::string out;
    for (const char c : text)
        if (!std::isspace(static_cast<unsigned char>(c))) out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

const PlaceLight &row_of(int stage, int map) {
    switch (map) {
    case 0: return stage == 66 || stage == 13 ? kHouse : stage == 85 ? kHall : stage == 139 ? kPokke : stage == 46 ? kFarm : kOther;
    case 2: return kForest;
    case 3: return among(stage, {144, 147, 150}) ? kCave : kDesert;
    case 4: return among(stage, {154, 155, 159}) ? kCave : kSwamp;
    case 5: case 19: return kVolcano;
    case 6: return among(stage, {117, 118, 119}) ? kCave : kJungle;
    case 11: return among(stage, {92, 93, 94}) ? kSnowCave : among(stage, {96, 97, 100}) ? kPeak : kSnowy;
    case 17: return among(stage, {50, 53, 56}) ? kCave : kNight;
    case 18: return among(stage, {68, 69, 73}) ? kCave : kNight;
    case 20: return among(stage, {22, 23, 26}) ? kCave : kNight;
    case 21: return among(stage, {101, 102, 103}) ? kSnowCave : kNight;
    case 30: return among(stage, {254, 255}) ? kCave : kGreat;
    case 31: return among(stage, {264, 265}) ? kCave : kNight;
    default: return kOther;
    }
}

// How dark the shade of the sun is. Under an open sky, all of it; between cliffs and under
// clouds, where most of the ground lies in the shade or the light is soft, half. None in caves, under a roof of leaves (all of the Great Forest), in the Swamp's rain and the Volcano's smoke: there it only
// made all of it darker. (Each area seen with and without, 2026-12-27.) By night the moon's, a
// little weaker, where one sees it or the stars: the Desert and the Snowy Mountains. It pours in the
// Jungle and the Swamp lies in fog under clouds (2026-12-30).
float sun_of(int stage, int map) {
    constexpr float kOpen = 38, kHalf = 20, kMoon = 34, kMoonHalf = 18;
    switch (map) {
    case 0: return among(stage, {139, 46}) ? kOpen : 0;
    case 2: return among(stage, {33, 37, 39}) ? kOpen : among(stage, {32, 38}) ? kHalf : 0;
    case 3: return among(stage, {141, 142, 145}) ? kOpen : among(stage, {140, 143}) ? kHalf : 0;
    case 5: return stage == 161 ? kOpen : stage == 165 ? kHalf : 0;
    case 6: return among(stage, {110, 112, 113, 114, 115}) ? kOpen : among(stage, {111, 116}) ? kHalf : 0;
    case 11: return among(stage, {95, 98, 99}) ? kOpen : among(stage, {96, 97, 100}) ? kHalf : 0;
    case 17: return among(stage, {47, 48, 51}) ? kMoon : among(stage, {45, 49}) ? kMoonHalf : 0;
    case 21: return among(stage, {104, 108}) ? kMoon : among(stage, {105, 106, 107, 109}) ? kMoonHalf : 0;
    default: return 0;
    }
}

} // namespace

constexpr int kDesertByNight = 17;   // the one map with a moon to be seen and shadows by it
bool by_night(int map) { return (map >= 17 && map <= 21) || map == 31; }

bool shadow_from(int map, const std::array<float, 3> &light, const std::array<float, 3> *sky, std::array<float, 3> &from) {
    from = light;
    // In the Desert by night a moon is painted, and the game lights people from somewhere else, once more
    // than a quarter turn round. A shadow that falls across the moon's light is seen at once, so it goes by
    // the moon; but one as low as that would draw a hunter's shadow over half the place: never below 40
    // degrees. The Snowy Mountains have stars and no moon (their glare is where the day's sun was): the game's light.
    if (const float flat = sky != nullptr ? std::hypot((*sky)[0], (*sky)[2]) : 0.0f; map == kDesertByNight && flat > 0.05f) {
        constexpr float kLowest = 0.84f;   // the tangent
        from = {(*sky)[0] / flat, std::max(kLowest, (*sky)[1] / flat), (*sky)[2] / flat};
    }
    const float size = std::hypot(from[0], from[1], from[2]);
    return std::isfinite(size) && size > 0.01f && from[1] > 0.2f * size;
}

PlaceLight place_light(int stage, int map) {
    PlaceLight l = row_of(stage, map);
    l.sun = sun_of(stage, map);
    return l;
}

PlaceLight light_with(const PlaceLight &row, const LightingChoice &choice) {
    const float k = choice.cinematic ? choice.strength / 100.0f : 0.0f;
    return {row.name, row.light * k, row.shadow * k, row.contrast * k, row.pivot, row.colour * k, std::min(1.0f, row.glow * k * choice.glow), row.glow_from, row.glow_warm, row.corners * k * choice.corners, std::min(1.5f, row.shade * k * choice.shadows), std::min(1.8f, row.fires * k * choice.fires), std::min(0.9f, row.sun * k * choice.sun)};
}

LightingChoice lighting_read(const std::string &text, LightingChoice now) {
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        if (const std::size_t note = line.find_first_of(";#"); note != std::string::npos) line.resize(note);
        const std::size_t equals = line.find('=');
        if (equals == std::string::npos) continue;
        const std::string name = trimmed(line.substr(0, equals)), value = trimmed(line.substr(equals + 1));
        if (name == "lighting") {
            if (value == "cinematic") now.cinematic = true;
            else if (value == "original") now.cinematic = false;
        } else if (float *number = name == "strength" ? &now.strength : name == "corners" ? &now.corners : name == "glow" ? &now.glow : name == "shadows" ? &now.shadows : name == "fires" ? &now.fires : name == "sun" ? &now.sun : nullptr) {
            char *end = nullptr;
            const float n = std::strtof(value.c_str(), &end);
            // A slip of the pen: as before.
            if (!value.empty() && *end == '\0' && std::isfinite(n)) *number = std::clamp(n, 0.0f, 2.0f);
        }
    }
    return now;
}

std::string lighting_text(const LightingChoice &choice) {
    std::ostringstream out;
    out << "; The Living World's lighting. Change a line, then start the game again.\n"
           "; Delete this file to get the defaults back.\n\n"
        << "lighting = " << (choice.cinematic ? "cinematic" : "original") << "    ; original: the game's own look; cinematic: warmer light, cooler shadows, fires that glow, by place\n"
        << "strength = " << choice.strength << "    ; 0 to 2: how much of it\n"
        << "glow = " << choice.glow << "    ; 0 to 2: how much fires and bright light glow\n"
        << "shadows = " << choice.shadows << "    ; 0 to 2: how dark the soft shadows are where things touch\n"
        << "fires = " << choice.fires << "    ; 0 to 2: how much fires and lamps light what is near them\n"
        << "sun = " << choice.sun << "    ; 0 to 2: how dark the shadows of the sun and the moon are, where they shine\n"
        << "corners = " << choice.corners << "    ; 0 to 2: how dark the corners of the picture get\n";
    return out.str();
}

} // namespace mhfu
