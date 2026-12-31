#pragma once
// The Living World's lighting: colours, contrast and darker corners for the 3D
// scene, by place, by day and by night. On when the Living World is (since
// 2026-12-28); mods/living_world/lighting.ini can turn it off or change it (docs/DIAGNOSTICS.md has the switch
// for tests). The pass itself is the renderer's (ge_gpu_backend_set_picture_look).

#include <array>
#include <string>

namespace psprecomp { class Runtime; }

namespace mhfu {

// Percent; the pivot is the brightness that contrast leaves as it is, glow_from
// the one that the glow starts from, shade how much light the soft shadows take, glow_warm how much red counts as bright
// (lava is dark; a rug is not a lamp, so in the Volcano only), fires how much flames and
// lamps light what stands round them (100: as bright again, right beside one), sun how much
// darker the shade of the sun is (0: a place without one), by night the moon's. Where it stands the game says (shadow_from).
struct PlaceLight { const char *name; float light, shadow, contrast, pivot, colour, glow, glow_from, glow_warm, corners, shade, fires, sun = 0; };
struct LightingChoice {
    bool cinematic = false;
    float strength = 1.0f;   // 0 to 2
    float corners = 1.0f;    // 0 to 2, of the row's
    float glow = 1.0f;       // the same
    float shadows = 1.0f;    // the same: soft shadows where things touch
    float fires = 1.0f;      // the same: the light of fires and lamps on what is near them
    float sun = 1.0f;        // the same: the shadows of the sun and the moon
};

// ---- Rules, without the game (mhfu_lighting_rules.cpp) ----
// `map` is the game's map number (0 the village, 17 to 21 the maps by night).
PlaceLight place_light(int stage, int map);
bool by_night(int map);
// From where the shadows are thrown: `light` is where the game's first light on people comes from, `sky`
// where the glare of the place's sky is (null: not known), which in the Desert by night is its moon. False: from nowhere to speak of.
bool shadow_from(int map, const std::array<float, 3> &light, const std::array<float, 3> *sky, std::array<float, 3> &from);
PlaceLight light_with(const PlaceLight &row, const LightingChoice &choice);   // as parts of one, not percent
LightingChoice lighting_read(const std::string &text, LightingChoice before = {});
std::string lighting_text(const LightingChoice &choice);

// ---- In the game (mhfu_lighting.cpp) ----
void install_lighting(psprecomp::Runtime &runtime);

} // namespace mhfu
