// Mouse camera for MHFU: the mouse turns the camera around the hunter (with
// the modern controls, mhfu_controls.cpp, always in the field; with the PSP
// layout, while the right button is held).
//
// USA Freedom Unite (ULUS-10391). The camera update is the function at
// 0x08886E50; its argument is a parent object and the camera structure is
// that plus 0xA0. The update eases the yaw it draws with (+0x82) toward a
// target yaw (+0x80), both u16 with 65536 to a full turn; the D-pad turn
// steps the target. These facts are from the Pokee project's notes (MIT,
// see THIRD_PARTY.md, profiles/mhfu/host/camera/game_camera.cpp there); this
// file is our own code. The hook adds the mouse's turn to both yaws just
// before the game's update runs, so the game's own collision, recentre (L)
// and follow logic keep working.
//
// The village has no turnable camera of its own (the D-pad does nothing
// there), but its cameras are data the game reads every frame: the stage's
// follow cameras put the eye at an offset from the hunter. The village
// camera turns that offset round the hunter (heading from the mouse, height
// from mouse Y), so the game itself draws, culls and steers the stick from
// the turned view, as on a hunt (runs zt1 / zt1c, orbit runs 2026-12-20).
// Where something drawn is between the hunter and the eye (a house, the
// ground behind), the eye comes in in front of it, and eases back out when
// the way is clear (PSPRECOMP_MHFU_ORBIT_CLEAR=0 turns that off).
//
// The feel (2026-12-20, after a play test found the camera "weird" and asked
// for one like Black Desert, Final Fantasy XIV or The Witcher 3): in the
// village, the house and the hall the camera trails the hunter a little, swings
// in behind a running hunter after a moment (since 2026-12-25 only with the
// gamepad, unless keys.ini says otherwise), zooms with the wheel, and lets thin things (a post, a trunk) pass without pulling in
// (PSPRECOMP_MHFU_CAMERA_SMOOTH=0 and PSPRECOMP_MHFU_CAMERA_FOLLOW=0 turn the
// ease and lag, and the swing, off; PSPRECOMP_MHFU_CAMERA_ZOOM=f starts the
// zoom at f). The view eased after the mouse too until 2026-12-25, when the
// owner found it did not feel like a mouse: now it goes with it at once
// (mouse_smooth in keys.ini or PSPRECOMP_MHFU_MOUSE_SMOOTH=1 for the glide).
//
// On a hunt the game turns the view by itself in two cases, against the mouse
// (found 2026-12-25; a turn into a wall came back by most of its way):
//   - the way from the hunter to the eye's place is blocked: a flag (+0x89)
//     takes the target an eighth of the way back behind the hunter each update.
//     When he faces along the view, or has the weapon the game does it for, it
//     pulls the eye in before the wall instead (0x0888FCE4 says which, and
//     +0x8C goes on with it). With these controls it always does that.
//   - a follow state (+0x91, -1 for none) turns it behind him.
// +0x8D counts updates in which the player turns the view: the eye then goes to
// its place at once, as with the D-pad (PSPRECOMP_MHFU_CAMERA_HOLD=0: all as it was).
//
// Corners of 50 stages have a camera of their own (a fixed eye, or one on a
// rail): while he stands there the game draws from that one, which no mouse
// turns, and the hunt camera's update returns at once. On a hunt the stage's
// main camera, the one that turns, now stays in charge everywhere
// (PSPRECOMP_MHFU_CAMERA_ZONES=1: as the game has it). And an eye that a wall
// had brought in goes back out over a second, not in one picture
// (PSPRECOMP_MHFU_CAMERA_EASE_OUT=0: at once).
//
// Where a stage has no follow cameras the free camera turns the picture
// instead (PSPRECOMP_MHFU_VILLAGE_ORBIT=0 forces that, for control runs).
// MHFU sends the GE an identity view and bakes its camera
// into every world matrix, so as each world matrix arrives
// (ge_set_world_adjust) it is turned, in camera space, about the hunter: by
// the mouse's turn around the world's up axis, then by its tilt around the
// camera's own x axis. That draws the scene as if the camera had swung round
// the hunter. The hunter's place in camera space and the up axis come from
// the game's camera block ([0x089CBD04]: eye +0x20, look-at target +0x30, the
// hunter). Writing a new eye into that block did not move the picture: the
// game builds its matrices elsewhere. The keys move the
// hunter relative to the turned view (mhfu_controls.cpp turns the stick by
// the same angle). The game still culls with its own view, so a full turn may
// show gaps where it dropped objects behind its camera.

#include "mhfu_camera.hpp"
#include "mhfu_camera_walls.hpp"
#include "mhfu_field.hpp"
#include "mhfu_map_look.hpp"
#include "mhfu_stage_edit.hpp"

#include "mhfu_controls.hpp"
#include "mhfu_menu_mouse.hpp"
#include "mhfu_overlays.hpp"

#include "display_window.hpp"
#include "ge_gpu_backend.hpp"
#include "ge_renderer.hpp"
#include "mod_hooks.hpp"
#include "psp_host_shared.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include <vector>

namespace mhfu {
namespace {

constexpr std::uint32_t kCameraUpdate = 0x08886E50u;
constexpr std::uint32_t kCameraFromParent = 0xA0u;
constexpr std::uint32_t kYawTarget = 0x80u;
constexpr std::uint32_t kYawCurrent = 0x82u;
constexpr float kUnitsPerRadian = 65536.0f / (2.0f * 3.14159265358979f);
constexpr float kPi = 3.14159265358979f;
constexpr std::uint32_t kActiveCamera = 0x089CBD04u;
constexpr std::uint32_t kEye = 0x20u;
constexpr std::uint32_t kTarget = 0x30u;
// The free camera's height, as the angle of the eye above the hunter: from
// about level to nearly straight down.
constexpr float kMinElevation = -0.10f;
constexpr float kMaxElevation = 1.15f;

psprecomp::Runtime::RecompiledFunction g_original = nullptr;
psprecomp::Runtime *g_runtime = nullptr;
// Turn still to apply, in yaw units (fractions kept between frames).
float g_pending = 0.0f;
// Vblank of the last camera update; the mouse look is on while it is recent.
std::uint64_t g_last_update = 0u;
std::uint64_t g_vblank = 0u;

// Free camera (village, halls): turn and tilt added to the fixed view.
float g_free_yaw = 0.0f;
float g_free_pitch = 0.0f;
// Hunts: tilt added to the game's own camera height.
float g_hunt_pitch = 0.0f;
// The game's own elevation of its view, for the limits above.
std::atomic<float> g_game_elevation{0.3f};
// What the GE thread applies.
std::atomic<bool> g_view_on{false};
std::atomic<float> g_view_yaw{0.0f}, g_view_pitch{0.0f};
// The hunter in camera space and the world's up axis in camera space, from
// the camera block (the game's view looks down -z, as gluLookAt).
std::atomic<float> g_pivot_z{0.0f};
std::atomic<float> g_up_x{0.0f}, g_up_y{1.0f}, g_up_z{0.0f};

// Which way the picture turns for a rising yaw or pitch (checked by screenshots).
constexpr float kFreeYawSign = 1.0f;
constexpr float kFreePitchSign = 1.0f;

// The stage's follow cameras. The game's camera-zone state at 0x09999900
// (the same address in the village, the hunter's house and the Guild Hall:
// runs orb7 / hallcam / hallcam2) holds the camera record in use (+0) and
// the loaded stage's camera part (+0x1C): part 4 of the stage's pack, whose
// +0x1C points to the list, a count and then a pointer to the records'
// addresses. A record of type 0x102 (+0x04) follows the hunter: eye =
// hunter + (+0x20, +0x24, +0x28), look-at = hunter + (0, +0x48, 0); +0x18
// points to its zone (mhfu_stage_edit.cpp). Pokke's pack has two: the
// village (266.6, 380, 377.75; look-at 185) and the hunter's house inside
// (223.2, 170, 227.8; 120); the hall's one (98.8, 295, 460.7; 165). Turning
// the offset turns the game's view (run zt1).
bool in_ram(std::uint32_t address);
float load_float(psprecomp::GuestMemory &m, std::uint32_t address);
constexpr std::uint32_t kCameraZones = 0x09999900u;
constexpr std::uint32_t kCameraZonesPart = 0x1Cu;
constexpr std::uint32_t kCameraPartSpan = 0x10000u;  // the list and the records lie this close after the part
constexpr std::uint32_t kStageModel = 0x09D639E0u;    // the village's model slot (the editor's)
constexpr std::uint32_t kFollowType = 0x102u;
constexpr std::uint32_t kFollowOffset = 0x20u;
constexpr std::uint32_t kFollowLookHeight = 0x48u;
// The look-at offset: +0x44, +0x48 (the height above), +0x4C; x and z are 0
// in every record seen (village, house, hall). The camera's trail moves the
// look-at with the eye.
constexpr std::uint32_t kFollowLook = 0x44u;
// The Farm's and the Kitchen's follow cameras make the look point another way
// (+0x04 is 1, not 2): the offset at +0x38 through the hunter's matrix, of
// which only the height (+0x3C) is not 0. While the player has turned the view
// they are made the other kind, with that height as the offset; until then,
// and after, they are as the game has them.
constexpr std::uint32_t kLookMode = 0x4u, kMatrixLook = 0x38u, kAngleFactor = 0x50u;
constexpr std::uint32_t kPmoMagic = 0x006F6D70u, kPmoVersion = 0x00302E31u;  // "pmo", "1.0"
struct FollowCamera {
    std::uint32_t record = 0;
    float original[3] = {};  // the game's offset
    float written[3] = {};   // ours, last written (a different value means the game wrote it again)
    float look_height = 0.0f;
    float look_original[3] = {};  // the game's look-at offset
    float look_written[3] = {};
    bool matrix_look = false;     // the Farm's and the Kitchen's kind
    float look_saved[3] = {};     // what stood at +0x44 there
    float reach = 1.0f;  // how much of its distance the eye is out (less where something is in the way)
};
std::vector<FollowCamera> g_follow;
// At the Farm and in the Kitchen: whether the player has turned, tilted or
// zoomed the view since coming there (then the camera is his until he goes),
// and how many updates the eye still comes in softly at something in the way.
bool g_own_view = false;
float g_zoom = 1.0f, g_zoom_target = 1.0f;   // the wheel's: the view's distance as it is, and as it is asked for
float g_zoom_brought = 1.0f;   // the wheel's, as he came there: from Pokke, not a wish for another view here
int g_soft_in = 0;
bool own_view_stage() { return std::any_of(g_follow.begin(), g_follow.end(), [](const FollowCamera &c) { return c.matrix_look; }); }
bool follows(std::uint32_t record) { return std::any_of(g_follow.begin(), g_follow.end(), [record](const FollowCamera &c) { return c.record == record; }); }
// PSPRECOMP_MHFU_FARM_ORBIT=0: there the picture is turned, not the camera, as
// before 2026-12-26 (the control).
bool farm_orbit_allowed() {
    static const bool on = [] { const char *e = std::getenv("PSPRECOMP_MHFU_FARM_ORBIT"); return !(e != nullptr && *e == '0'); }();
    return on;
}
// Which way the orbit turns the eye for a rising free yaw: a falling free
// yaw (the mouse moving left) must turn the view left, as the picture turn
// does. With +1 the eye's heading (atan2(x, z) of the offset) fell with the
// yaw and the view turned right (runs orb1 / orb1c at vblank 4320: the
// picture turn slid the scene right, the orbit slid it left).
constexpr float kOrbitYawSign = -1.0f;

bool orbit_allowed() {
    static const bool on = [] {
        const char *e = std::getenv("PSPRECOMP_MHFU_VILLAGE_ORBIT");
        return !(e != nullptr && e[0] == '0');
    }();
    return on;
}

// PSPRECOMP_MHFU_ORBIT_CLEAR=0: the orbit eye stays out at its distance even
// inside a house (the control for the pull-in).
bool orbit_clear_allowed() {
    static const bool on = [] {
        const char *e = std::getenv("PSPRECOMP_MHFU_ORBIT_CLEAR");
        return !(e != nullptr && e[0] == '0');
    }();
    return on;
}

// PSPRECOMP_MHFU_CAMERA_SMOOTH=0: the camera sits on the hunter, without trail
// or glide (as before 2026-12-20; the control for the feel).
bool smooth_allowed() {
    static const bool on = [] {
        const char *e = std::getenv("PSPRECOMP_MHFU_CAMERA_SMOOTH");
        return !(e != nullptr && e[0] == '0');
    }();
    return on;
}

// Whether the view glides after the mouse; it goes with it unless asked for (keys.ini).
bool turn_eased() { return smooth_allowed() && modern_controls_mouse_smooth(); }

// PSPRECOMP_MHFU_CAMERA_FOLLOW=0: no swing in behind a running hunter.
bool follow_allowed() {
    static const bool on = [] {
        const char *e = std::getenv("PSPRECOMP_MHFU_CAMERA_FOLLOW");
        return !(e != nullptr && e[0] == '0') && smooth_allowed();
    }();
    return on;
}

// The feel's numbers (per vblank, 60 a second).
constexpr float kTurnEase = 0.2f;      // the shown turn closes this much of the gap to the mouse's (about 0.1 s)
constexpr float kTrailEase = 0.12f;    // the camera's place closes this much of the gap to the hunter's
constexpr float kTrailJump = 400.0f;   // further than this (a door, a new place) it is there at once
constexpr float kZoomMin = 0.45f, kZoomMax = 1.6f, kZoomStep = 0.9f, kZoomEase = 0.15f;
constexpr std::uint64_t kFollowAfter = 75u;   // vblanks without the mouse before the swing starts
constexpr float kFollowRate = 0.011f;  // radians a vblank the hunter moves (every other one: about 19 degrees a second)
constexpr float kFollowWithin = 1.4f;  // only for a run up to this far off the view (about 80 degrees)

// Puts the game's offset back in a record where ours still stands (if the
// game or a new stage has written there since, it is left alone).
void restore_follow_camera(psprecomp::GuestMemory &m, FollowCamera &c) {
    if (!m.contains(c.record + kFollowOffset, 12u)) return;
    float now[3];
    for (int k = 0; k < 3; ++k) now[k] = load_float(m, c.record + kFollowOffset + 4u * k);
    if (std::memcmp(now, c.written, sizeof now) != 0) return;
    for (int k = 0; k < 3; ++k) m.aot_store32(c.record + kFollowOffset + 4u * k, std::bit_cast<std::uint32_t>(c.original[k]));
    std::memcpy(c.written, c.original, sizeof c.original);
    float look[3];
    for (int k = 0; k < 3; ++k) look[k] = load_float(m, c.record + kFollowLook + 4u * k);
    if (std::memcmp(look, c.look_written, sizeof look) != 0) return;
    const float *game = c.matrix_look ? c.look_saved : c.look_original;
    for (int k = 0; k < 3; ++k) m.aot_store32(c.record + kFollowLook + 4u * k, std::bit_cast<std::uint32_t>(game[k]));
    std::memcpy(c.look_written, game, sizeof c.look_written);
    if (c.matrix_look && m.aot_load8(c.record + kLookMode) == 2u) m.aot_store8(c.record + kLookMode, 1u);
}

// Kind 3 (follows), its look point an offset in x, y and z (+3 is 2) made by
// the hunter's matrix (+4 is 1), straight above him.
bool looks_by_matrix(psprecomp::GuestMemory &m, std::uint32_t r) {
    return farm_orbit_allowed() && (m.aot_load32(r) >> 16u) == 0x203u && m.aot_load32(r + kLookMode) == 0x101u &&
           load_float(m, r + kMatrixLook) == 0.0f && load_float(m, r + kMatrixLook + 8u) == 0.0f;
}

// The follow cameras of the stage loaded now, each with the game's own
// offset (read again whenever the game has written it since, as on a load).
// A camera that is no longer in the list gets the game's offset back first:
// the hunter's house uses the village pack's second camera, and with
// nothing put back it kept the village's turn (run hallcam: 9 degrees off).
bool find_follow_cameras(psprecomp::GuestMemory &m) {
    std::vector<std::uint32_t> found;
    const std::uint32_t part = m.aot_load32(kCameraZones + kCameraZonesPart);
    auto inside = [part](std::uint32_t a, std::uint32_t n) { return a >= part && a + n <= part + kCameraPartSpan; };
    if (in_ram(part) && in_ram(part + kCameraPartSpan)) {
        const std::uint32_t list = m.aot_load32(part + 0x1Cu);
        if (inside(list, 8u)) {
            const std::uint32_t count = m.aot_load32(list), array = m.aot_load32(list + 4u);
            if (count > 0u && count <= 32u && inside(array, 4u * count))
                for (std::uint32_t k = 0; k < count; ++k) {
                    const std::uint32_t r = m.aot_load32(array + 4u * k);
                    if (inside(r, kAngleFactor + 4u) && (r & 3u) == 0u && (m.aot_load32(r + 4u) == kFollowType || looks_by_matrix(m, r))) found.push_back(r);
                }
        }
    }
    for (FollowCamera &c : g_follow)
        if (std::find(found.begin(), found.end(), c.record) == found.end()) restore_follow_camera(m, c);
    std::vector<FollowCamera> next;
    for (const std::uint32_t r : found) {
        float now[3];
        for (int k = 0; k < 3; ++k) now[k] = load_float(m, r + kFollowOffset + 4u * k);
        FollowCamera c;
        const auto it = std::find_if(g_follow.begin(), g_follow.end(), [r](const FollowCamera &f) { return f.record == r; });
        if (it != g_follow.end() && std::memcmp(now, it->written, sizeof now) == 0) {
            c = *it;
        } else {
            c.record = r;
            std::memcpy(c.original, now, sizeof now);
            std::memcpy(c.written, now, sizeof now);
            for (int k = 0; k < 3; ++k) c.look_original[k] = load_float(m, r + kFollowLook + 4u * k);
            std::memcpy(c.look_written, c.look_original, sizeof c.look_original);
            if (looks_by_matrix(m, r)) {
                c.matrix_look = true;
                std::memcpy(c.look_saved, c.look_original, sizeof c.look_saved);
                for (int k = 0; k < 3; ++k) c.look_original[k] = load_float(m, r + kMatrixLook + 4u * k);
                g_own_view = false;   // just loaded
                g_zoom_brought = g_zoom_target;
                std::fprintf(stderr, "[camera] vblank %llu: follow camera 0x%08X looks by the hunter's matrix, height %.0f\n",
                             static_cast<unsigned long long>(g_vblank), r, c.look_original[1]);
            }
            c.look_height = c.look_original[1];
        }
        next.push_back(c);
    }
    g_follow = std::move(next);
    return !g_follow.empty();
}

// The follow camera in use (the zone state's record), or the first.
const FollowCamera *active_follow(psprecomp::GuestMemory &m) {
    if (g_follow.empty()) return nullptr;
    const std::uint32_t r = m.aot_load32(kCameraZones);
    for (const FollowCamera &c : g_follow)
        if (c.record == r) return &c;
    return &g_follow[0];
}

// The drawn model of the stage whose camera part is loaded: the PMO in the
// same pack (the pack is a u32 part count, then offset/size pairs; part 0,
// at +0x40, is the PMO; part 4 is the camera part), found by stepping back
// from the camera part to the pack whose part 4 it is. The stage's model
// slot moves with the stage (0x09D639E0 in the village, 0x09D63960 in the
// house, 0x09D63AE0 in the hall), the pack does not need it. Where the
// editor has put its own village model in, that one (copies, new ground).
constexpr std::uint32_t kPackSearch = 0x00800000u;
std::uint32_t stage_model(psprecomp::GuestMemory &m) {
    if (const std::uint32_t ours = stage_edit_model(); ours != 0u) return ours;
    static std::uint32_t for_part = 0, model = 0;
    const std::uint32_t part = m.aot_load32(kCameraZones + kCameraZonesPart);
    if (part == for_part) return model;
    for_part = part;
    model = 0;
    if (!in_ram(part) || (part & 3u) != 0u) return 0;
    const std::uint32_t lowest = part - std::min(part - 0x08800000u, kPackSearch);
    for (std::uint32_t pack = part - 0x40u; pack >= lowest && pack < part; pack -= 4u) {
        if (m.aot_load32(pack + 0x40u) != kPmoMagic || m.aot_load32(pack + 4u) != 0x40u) continue;
        const std::uint32_t parts = m.aot_load32(pack);
        if (parts >= 5u && parts <= 64u && pack + m.aot_load32(pack + 4u + 8u * 4u) == part) {
            model = pack + 0x40u;
            break;
        }
    }
    std::fprintf(stderr, "[camera] camera part 0x%08X: stage model 0x%08X\n", part, model);
    return model;
}

// What the orbit eye must not go into: the drawn stage. Its PMO (the
// record's +0: the game's own file, or the editor's rebuild with its copies
// and new ground) as triangles, filed in kBlockCell x/z cells. Only what can
// be seen stops the eye: the collision walls also hold the invisible ones at
// the village's edges, and the houses stick out past theirs (run orb5: at
// the hunter's door, swung round, the eye was in front of every wall and
// still inside the house's eaves, its mesh 7).
// PMO 1.0: +0x10 scale x, y, z; +0x1C the mesh count (16 bits); +0x20 the
// mesh headers (0x18 bytes: +0x14 its group count, +0x16 its first group);
// +0x24 the group headers (0x10 bytes: +4 the group's stream, from the mesh
// data at +0x34). A stream is GE commands from ORIGIN to RET; VADDR and
// IADDR count from the stream; positions are s16 times the scale over 32768
// (as mhfu_stage_edit.cpp reads them).
constexpr float kBlockCell = 1000.0f;
constexpr std::uint32_t kMaxBlockTriangles = 400000u;
struct StageBlocks {
    std::uint32_t pmo = 0;
    std::uint32_t part = 0;   // the camera part it was read for: the hall's model loads where the village's was (0x096B26F0)
    unsigned generation = ~0u;
    std::size_t walls = 0;    // of the houses' backs (map_look_walls), read with it
    unsigned retry = 0;       // camera updates until a failed read is tried again
    std::vector<float> tris;  // 9 floats a triangle
    std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> cells;
    std::vector<std::uint32_t> wide;  // across more than 16 cells (backdrops): tested every time
};
StageBlocks g_blocks;

std::uint64_t block_cell(int cx, int cz) {
    return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(cx)) << 32) | static_cast<std::uint32_t>(cz);
}

// A VTYPE's vertex size and where the position is in it (false: not s16
// positions, or morphs, or through mode).
bool vertex_layout(std::uint32_t vtype, std::uint32_t &stride, std::uint32_t &position, std::uint32_t &index_size) {
    static const std::uint32_t size[4] = {0, 1, 2, 4};
    const std::uint32_t uv = vtype & 3u, colour = (vtype >> 2) & 7u, normal = (vtype >> 5) & 3u, pos = (vtype >> 7) & 3u,
                        weight = (vtype >> 9) & 3u, index = (vtype >> 11) & 3u, weights = ((vtype >> 14) & 7u) + 1u,
                        morph = (vtype >> 18) & 7u;
    if (pos != 2u || morph != 0u || (vtype >> 23) & 1u) return false;
    std::uint32_t o = 0, align = 1;
    auto place = [&](std::uint32_t n) {
        o = (o + n - 1u) & ~(n - 1u);
        align = std::max(align, n);
    };
    if (weight != 0u) { place(size[weight]); o += size[weight] * weights; }
    if (uv != 0u) { place(size[uv]); o += size[uv] * 2u; }
    if (colour != 0u) {
        const std::uint32_t c = colour == 7u ? 4u : 2u;
        place(c);
        o += c;
    }
    if (normal != 0u) { place(size[normal]); o += size[normal] * 3u; }
    place(2u);
    position = o;
    o += 6u;
    stride = (o + align - 1u) & ~(align - 1u);
    index_size = size[index];
    return true;
}

// Every triangle the PMO at pmo draws (triangles, strips and fans).
bool read_stage_triangles(psprecomp::GuestMemory &m, std::uint32_t pmo, std::vector<float> &out) {
    auto ok = [&](std::uint32_t a, std::uint32_t n) { return m.contains(a, n); };
    if (!ok(pmo, 0x40u) || m.aot_load32(pmo) != kPmoMagic || m.aot_load32(pmo + 4u) != kPmoVersion) return false;
    const float scale[3] = {load_float(m, pmo + 0x10u) / 32768.0f, load_float(m, pmo + 0x14u) / 32768.0f, load_float(m, pmo + 0x18u) / 32768.0f};
    const std::uint32_t meshes = m.aot_load16(pmo + 0x1Cu), mesh_hdr = pmo + m.aot_load32(pmo + 0x20u),
                        group_hdr = pmo + m.aot_load32(pmo + 0x24u), mesh_data = pmo + m.aot_load32(pmo + 0x34u);
    if (meshes == 0u || meshes > 1024u || !ok(mesh_hdr, meshes * 0x18u)) return false;
    std::vector<float> v;
    for (std::uint32_t k = 0; k < meshes; ++k) {
        const std::uint32_t h = mesh_hdr + k * 0x18u, count = m.aot_load16(h + 0x14u), first = m.aot_load16(h + 0x16u);
        for (std::uint32_t g = first; g < first + count; ++g) {
            if (!ok(group_hdr + g * 0x10u, 0x10u)) return false;
            const std::uint32_t block = mesh_data + m.aot_load32(group_hdr + g * 0x10u + 4u);
            if (!ok(block, 4u) || m.aot_load32(block) != 0x14000000u) continue;  // ORIGIN first
            std::uint32_t vaddr = 0, iaddr = 0, stride = 0, position = 0, index_size = 0;
            bool format = false;
            for (std::uint32_t p = block + 4u, guard = 0; guard < 65536u && ok(p, 4u); p += 4u, ++guard) {
                const std::uint32_t w = m.aot_load32(p), cmd = w >> 24, arg = w & 0xFFFFFFu;
                if (cmd == 0x0Bu || cmd == 0x08u || cmd == 0x09u || cmd == 0x0Au) break;  // RET (jumps and calls: not in scenery)
                if (cmd == 0x01u) vaddr = arg;
                else if (cmd == 0x02u) iaddr = arg;
                else if (cmd == 0x12u) format = vertex_layout(arg, stride, position, index_size);
                else if (cmd == 0x04u) {
                    const std::uint32_t n = arg & 0xFFFFu, type = (arg >> 16) & 7u;
                    if (!format) break;
                    v.clear();
                    for (std::uint32_t i = 0; i < n; ++i) {
                        std::uint32_t index = i;
                        if (index_size == 1u) index = m.aot_load8(block + iaddr + i);
                        else if (index_size == 2u) index = m.aot_load16(block + iaddr + i * 2u);
                        else if (index_size == 4u) index = m.aot_load32(block + iaddr + i * 4u);
                        const std::uint32_t at = block + vaddr + index * stride + position;
                        if (!ok(at, 6u)) return false;
                        v.push_back(static_cast<std::int16_t>(m.aot_load16(at)) * scale[0]);
                        v.push_back(static_cast<std::int16_t>(m.aot_load16(at + 2u)) * scale[1]);
                        v.push_back(static_cast<std::int16_t>(m.aot_load16(at + 4u)) * scale[2]);
                    }
                    if (index_size != 0u) iaddr += n * index_size;
                    else vaddr += n * stride;
                    auto tri = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c) {
                        for (const std::uint32_t i : {a, b, c}) out.insert(out.end(), v.begin() + i * 3u, v.begin() + i * 3u + 3u);
                    };
                    if (type == 3u)
                        for (std::uint32_t i = 0; i + 2u < n; i += 3u) tri(i, i + 1u, i + 2u);
                    else if (type == 4u)
                        for (std::uint32_t i = 0; i + 2u < n; ++i) tri(i, i + 1u, i + 2u);
                    else if (type == 5u)
                        for (std::uint32_t i = 1; i + 1u < n; ++i) tri(0u, i, i + 1u);
                    if (out.size() / 9u > kMaxBlockTriangles) return false;
                }
            }
        }
    }
    return true;
}

// The drawn stage, read again when the model changes (a new stage, or the
// editor's rebuild).
const StageBlocks &stage_blocks(psprecomp::GuestMemory &m) {
    StageBlocks &s = g_blocks;
    const std::uint32_t pmo = stage_model(m), part = m.aot_load32(kCameraZones + kCameraZonesPart);
    const unsigned generation = stage_edit_model_generation();
    const std::vector<float> &walls = map_look_walls();
    if (pmo == s.pmo && part == s.part && generation == s.generation && walls.size() == s.walls && (s.retry == 0u || --s.retry != 0u)) return s;
    s.pmo = pmo;
    s.part = part;
    s.generation = generation;
    s.walls = walls.size();
    s.tris.clear();
    s.cells.clear();
    s.wide.clear();
    if (!read_stage_triangles(m, pmo, s.tris)) {
        s.tris.clear();
        s.retry = 30u;
        return s;
    }
    s.tris.insert(s.tris.end(), walls.begin(), walls.end());
    s.retry = 0u;
    for (std::uint32_t i = 0; i < s.tris.size() / 9u; ++i) {
        const float *t = &s.tris[i * 9u];
        const int x0 = static_cast<int>(std::floor(std::min({t[0], t[3], t[6]}) / kBlockCell)),
                  x1 = static_cast<int>(std::floor(std::max({t[0], t[3], t[6]}) / kBlockCell));
        const int z0 = static_cast<int>(std::floor(std::min({t[2], t[5], t[8]}) / kBlockCell)),
                  z1 = static_cast<int>(std::floor(std::max({t[2], t[5], t[8]}) / kBlockCell));
        if (x1 - x0 > 16 || z1 - z0 > 16) {
            s.wide.push_back(i);
            continue;
        }
        for (int cx = x0; cx <= x1; ++cx)
            for (int cz = z0; cz <= z1; ++cz) s.cells[block_cell(cx, cz)].push_back(i);
    }
    static std::size_t said = ~std::size_t{0};
    static std::uint32_t said_part = 0;  // once per stage and size: the editor rebuilds ten times a second
    if (s.tris.size() != said || part != said_part)
        std::fprintf(stderr, "[camera] stage model 0x%08X: %zu triangles in %zu cells, %zu wide\n", pmo, s.tris.size() / 9u,
                     s.cells.size(), s.wide.size());
    said = s.tris.size();
    said_part = part;
    return s;
}

// The first drawn triangle the segment from a to b passes through, as a
// fraction of it (1: nothing in the way). Moller-Trumbore, both faces.
float clear_fraction(psprecomp::GuestMemory &m, const float a[3], const float b[3]) {
    const StageBlocks &s = stage_blocks(m);
    float best = 1.0f;
    const float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    auto test = [&](std::uint32_t i) {
        const float *v = &s.tris[i * 9u];
        const float e1[3] = {v[3] - v[0], v[4] - v[1], v[5] - v[2]}, e2[3] = {v[6] - v[0], v[7] - v[1], v[8] - v[2]};
        const float q[3] = {d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0]};
        const float det = e1[0] * q[0] + e1[1] * q[1] + e1[2] * q[2];
        if (std::fabs(det) < 1e-6f) return;
        const float inv = 1.0f / det;
        const float sv[3] = {a[0] - v[0], a[1] - v[1], a[2] - v[2]};
        const float u = (sv[0] * q[0] + sv[1] * q[1] + sv[2] * q[2]) * inv;
        if (u < 0.0f || u > 1.0f) return;
        const float r[3] = {sv[1] * e1[2] - sv[2] * e1[1], sv[2] * e1[0] - sv[0] * e1[2], sv[0] * e1[1] - sv[1] * e1[0]};
        const float w = (d[0] * r[0] + d[1] * r[1] + d[2] * r[2]) * inv;
        if (w < 0.0f || u + w > 1.0f) return;
        const float t = (e2[0] * r[0] + e2[1] * r[1] + e2[2] * r[2]) * inv;
        if (t > 0.0f && t < best) best = t;
    };
    const int x0 = static_cast<int>(std::floor(std::min(a[0], b[0]) / kBlockCell)), x1 = static_cast<int>(std::floor(std::max(a[0], b[0]) / kBlockCell));
    const int z0 = static_cast<int>(std::floor(std::min(a[2], b[2]) / kBlockCell)), z1 = static_cast<int>(std::floor(std::max(a[2], b[2]) / kBlockCell));
    for (int cx = x0; cx <= x1; ++cx)
        for (int cz = z0; cz <= z1; ++cz)
            if (const auto it = s.cells.find(block_cell(cx, cz)); it != s.cells.end())
                for (const std::uint32_t i : it->second) test(i);
    for (const std::uint32_t i : s.wide) test(i);
    return best;
}

// Elevation of a follow camera's eye above its look-at point, as the game made it.
float follow_elevation(const FollowCamera &c) {
    return std::atan2(c.original[1] - c.look_height, std::hypot(c.original[0], c.original[2]));
}

// The aim (see camera_update_hook): the correction added to the look-at
// offset of the camera in use, the trail last written, and the eye's last
// heading and the side it last turned to (+1, -1; 0 not yet).
float g_look_fix[3] = {};
float g_trail_used[3] = {};
float g_aim_heading = 0.0f;
bool g_aim_have = false;
int g_aim_side = 0;
// The game's dead zone, measured: its look heading stayed 6.37 degrees short
// of the hunter's after a turn either way (runs ct7c, ct7d).
constexpr float kDeadZone = 0.1112f;
// PSPRECOMP_MHFU_CAMERA_AIM=0 leaves the game's aim (the control).
bool aim_allowed() {
    static const bool on = [] { const char *v = std::getenv("PSPRECOMP_MHFU_CAMERA_AIM"); return v == nullptr || std::string(v) != "0"; }();
    return on;
}

// Whether the town's camera is on its way from another one's place (15 to 31
// updates): object 2's byte +0x9C.
bool glides(psprecomp::GuestMemory &m, std::uint32_t block) { return m.aot_load8(block + 0x48Cu) != 0u; }
bool hunter_position(psprecomp::GuestMemory &m, float out[3]);

// Each follow camera's eye, turned round the hunter from its own heading by
// the turn; each keeps its own distance, and its own height plus the tilt.
// Where something drawn is between the hunter and the eye of the camera in
// use, that eye comes in in front of it at once, and eases back out once the
// way is clear (run orb4: swung behind the hunter's house, the eye was
// inside it).
void orbit_follow_cameras(psprecomp::GuestMemory &m, float turn, float tilt, float zoom, const float trail[3]) {
    if (g_follow.empty()) return;
    const std::uint32_t in_use = m.aot_load32(kCameraZones);
    // The game's look-at point (last frame's), for the camera in use.
    const std::uint32_t block = m.aot_load32(kActiveCamera);
    const bool have_target = in_ram(block);
    float target[3] = {have_target ? load_float(m, block + kTarget) : 0.0f, have_target ? load_float(m, block + kTarget + 4u) : 0.0f,
                       have_target ? load_float(m, block + kTarget + 8u) : 0.0f};
    constexpr float kClearance = 40.0f, kNearest = 0.15f, kEaseOut = 0.08f, kRaySide = 28.0f;
    for (FollowCamera &c : g_follow) {
        if (c.matrix_look && !g_own_view) {   // the game's own view, all of it
            restore_follow_camera(m, c);
            c.reach = 1.0f;
            stage_blocks(m);   // read now, not at the mouse's first move
            continue;
        }
        // On the way from another camera's place the game's look point is
        // between the two.
        if (float at[3]; have_target && c.record == in_use && glides(m, block) && hunter_position(m, at))
            for (int k = 0; k < 3; ++k) target[k] = at[k] + c.look_original[k] + trail[k];
        const float vx = c.original[0], vy = c.original[1] - c.look_height, vz = c.original[2];
        const float distance = std::sqrt(vx * vx + vy * vy + vz * vz) * zoom;
        if (distance < 1.0f) continue;
        const float heading = std::atan2(c.original[0], c.original[2]) + kOrbitYawSign * turn;
        const float elevation = std::clamp(follow_elevation(c) + tilt, kMinElevation, kMaxElevation);
        const float full[3] = {distance * std::cos(elevation) * std::sin(heading), distance * std::sin(elevation),
                               distance * std::cos(elevation) * std::cos(heading)};
        float reach = 1.0f;
        if (have_target && c.record == in_use && orbit_clear_allowed()) {
            // Three rays, to the eye and to points beside it: the middle
            // fraction of the three, so a post or a trunk that crosses one of
            // them does not pull the eye in, while a wall or a house does.
            const float flat = std::max(1.0f, std::hypot(full[0], full[2]));
            const float side[2] = {full[2] / flat * kRaySide, -full[0] / flat * kRaySide};
            float hits[3];
            for (int r = 0; r < 3; ++r) {
                const float k = static_cast<float>(r - 1);
                const float to[3] = {target[0] + full[0] + k * side[0], target[1] + full[1], target[2] + full[2] + k * side[1]};
                hits[r] = clear_fraction(m, target, to);
            }
            const float centre = hits[1];   // the old single ray (the control)
            std::sort(hits, hits + 3);
            const float hit = smooth_allowed() ? hits[1] : centre;
            if (hit < 1.0f) reach = std::max(kNearest, hit - kClearance / distance);
        }
        const bool soft = c.matrix_look && g_soft_in > 0 && reach < c.reach;   // the first move of the mouse is no jump
        c.reach = soft ? c.reach + (reach - c.reach) * 0.25f : reach < c.reach ? reach : c.reach + (reach - c.reach) * (smooth_allowed() ? kEaseOut : 0.12f);
        // The trail: the camera's own place lags the hunter's, both its eye
        // and its look-at, so starts and stops ease in and out.
        const float out[3] = {full[0] * c.reach + trail[0], full[1] * c.reach + c.look_height + trail[1], full[2] * c.reach + trail[2]};
        for (int k = 0; k < 3; ++k) m.aot_store32(c.record + kFollowOffset + 4u * k, std::bit_cast<std::uint32_t>(out[k]));
        std::memcpy(c.written, out, sizeof out);
        // The camera in use: its look point put kDeadZone ahead of the
        // hunter, on the side the eye is turning, so the game's dead zone
        // drags its look heading onto the hunter at each update and never
        // has to cross the zone when the turn changes side.
        const bool fix = c.record == in_use && aim_allowed();
        float lead[2] = {0.0f, 0.0f};
        if (fix) {
            if (g_aim_have) {
                const float d = std::remainder(heading - g_aim_heading, 2.0f * kPi);
                if (std::fabs(d) > 1e-5f) g_aim_side = d > 0.0f ? 1 : -1;
            }
            g_aim_heading = heading;
            g_aim_have = true;
            if (g_aim_side != 0) {
                // from the eye to the look point, turned by the zone
                const float vx = c.look_original[0] - full[0] * c.reach, vz = c.look_original[2] - full[2] * c.reach;
                const float zone = c.matrix_look ? kDeadZone * load_float(m, c.record + kAngleFactor) / 1.065f : kDeadZone;   // it goes with the angle seen
                const float a = zone * static_cast<float>(g_aim_side), ca = std::cos(a), sa = std::sin(a);
                lead[0] = vx * ca + vz * sa - vx;
                lead[1] = vz * ca - vx * sa - vz;
            }
        }
        const float look[3] = {c.look_original[0] + trail[0] + (fix ? lead[0] + g_look_fix[0] : 0.0f), c.look_original[1] + trail[1],
                               c.look_original[2] + trail[2] + (fix ? lead[1] + g_look_fix[2] : 0.0f)};
        for (int k = 0; k < 3; ++k) m.aot_store32(c.record + kFollowLook + 4u * k, std::bit_cast<std::uint32_t>(look[k]));
        std::memcpy(c.look_written, look, sizeof look);
        if (c.matrix_look) m.aot_store8(c.record + kLookMode, 2u);
    }
    if (g_soft_in > 0) --g_soft_in;
}

// The game's offsets back (the orbit switched off while the stage is loaded).
void restore_follow_cameras(psprecomp::GuestMemory &m) {
    for (FollowCamera &c : g_follow) restore_follow_camera(m, c);
}

// Set by the vblank, used by the camera update (the guest thread both).
bool g_orbit_wanted = false;
bool g_orbit_on = false;
float g_orbit_elevation = 0.0f;   // the camera in use's own elevation (for the tilt's limits)
std::uint32_t g_zone_record = 0;  // the camera record in use last update
// The shown turn and tilt (g_free_yaw and g_free_pitch, which follow the
// mouse; behind them only with mouse_smooth), the zoom, and the camera's trailing place.
float g_shown_yaw = 0.0f, g_shown_pitch = 0.0f;
bool g_trail_on = false;
float g_trail_at[3] = {};
float g_hunter_at[3] = {};
bool g_hunter_known = false;
std::uint64_t g_mouse_still = 0u;   // vblanks since the mouse last moved
constexpr std::uint32_t kHunterPointer = 0x08A62D7Cu;   // -> the player's hunter: position +0x80, max HP +0x45E

// The player's hunter's position, if there is one.
bool hunter_position(psprecomp::GuestMemory &m, float out[3]) {
    const std::uint32_t h = m.aot_load32(kHunterPointer);
    if (!in_ram(h)) return false;
    const auto hp = static_cast<std::int16_t>(m.aot_load16(h + 0x45Eu));
    if (hp < 50 || hp > 200) return false;
    for (int k = 0; k < 3; ++k) out[k] = load_float(m, h + 0x80u + 4u * k);
    return std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]);
}

// MHFU marks the selected menu item with a green bar: about (20, 135, 65)
// on the START menu and lists, (15, 100, 15) on Yes/No buttons (screenshots
// free_cam2, interact_f2). Village grass is a yellower green with much more
// red (64..96), so it does not count.
// A list that waits behind a question keeps its bar, which is not the answer.
bool menu_highlight(int r, int g, int b) { return !menu_mouse_list_waits() && g >= 85 && r < 60 && g - r >= 60 && g - b >= 30; }

// The chosen answer of a question, "[Yes] - No": red letters, (255, 65, 80).
// PSPRECOMP_MHFU_MENU_ANSWER=0: not looked for, as before 2026-12-24 (a control).
bool menu_answer(int r, int g, int b) {
    static const bool on = [] { const char *e = std::getenv("PSPRECOMP_MHFU_MENU_ANSWER"); return e == nullptr || *e != '0'; }();
    return on && r >= 215 && g >= 40 && g < 100 && b >= 50 && b < 120;
}

bool in_ram(std::uint32_t address) { return address >= 0x08800000u && address < 0x0A000000u; }

float load_float(psprecomp::GuestMemory &m, std::uint32_t address) {
    return std::bit_cast<float>(m.aot_load32(address));
}

// ---- A test's own views ----
// PSPRECOMP_MHFU_VIEWS=<file>: lines "from ex ey ez tx ty tz": from that vblank
// the picture is taken from that eye towards that point (both as in a photo's
// text), whatever the hunter does; "from" alone ends it. "from follow far down
// yaw turn" hangs over a party's fight (field_middle) and goes with it: so far
// off, looking down so many degrees, from that side, turning so many a second.
// "from with far down yaw turn n" does so with the n-th hunter alone (from 0).
// "from lead far down side" goes ahead of a party under way and looks back at
// it: the same, but so many degrees off the way they go (0: from the front).
// "from face far down side turn" stands behind the hunters and looks at their
// monster past them: so far behind, so many degrees to a side. "from head far
// down side turn" stands before the monster, so many degrees off the way it
// looks (0: on the side without hunters). "from drink far
// down side" cuts to whoever drinks a potion from then on, their monster behind
// them, and back when they are done. "from round up step every" stands over the
// hunter's head and looks round the horizon, so many degrees up, a step further
// every so many vblanks: a place's whole sky. Only what is drawn
// changes: the game goes on with its own camera. Who that does not see is
// drawn all the same (seen_hook, queue_hook).
struct TestView { std::uint64_t from = 0u; bool on = false, follow = false, face = false, head = false, drink = false, lead = false, round = false; int one = -1; float eye[3]{}, to[3]{}; };   // follow: eye is far, down, yaw; to[0] the turn
const std::vector<TestView> &test_views() {
    static const std::vector<TestView> views = [] {
        std::vector<TestView> out;
        const char *path = std::getenv("PSPRECOMP_MHFU_VIEWS");
        if (path == nullptr) return out;
        std::ifstream file(path);
        for (std::string text; std::getline(file, text);) {
            std::istringstream in(text);
            TestView v;
            if (!(in >> v.from)) continue;
            const std::streampos numbers = in.tellg();
            if (std::string word; in >> word && (word == "follow" || word == "face" || word == "head" || word == "drink" || word == "with" || word == "lead")) {
                v.drink = word == "drink";
                v.lead = word == "lead";
                v.face = word == "face";
                v.head = word == "head";
                v.on = v.follow = static_cast<bool>(in >> v.eye[0] >> v.eye[1] >> v.eye[2]) && (v.drink || v.lead || in >> v.to[0]) && (word != "with" || in >> v.one);
                out.push_back(v);
                continue;
            }
            in.clear();
            in.seekg(numbers);
            if (std::string word; in >> word && word == "round") {
                v.on = v.round = static_cast<bool>(in >> v.eye[0] >> v.eye[1] >> v.eye[2]) && v.eye[2] >= 1.0f;
                out.push_back(v);
                continue;
            }
            in.clear();
            in.seekg(numbers);
            v.on = static_cast<bool>(in >> v.eye[0] >> v.eye[1] >> v.eye[2] >> v.to[0] >> v.to[1] >> v.to[2]);
            out.push_back(v);
        }
        return out;
    }();
    return views;
}
// Rows: right, up, back; and the eye.
struct Axes { float a[3][3], eye[3]; };
Axes axes_of(const float eye[3], const float to[3]) {
    Axes r{};
    float back[3] = {eye[0] - to[0], eye[1] - to[1], eye[2] - to[2]};
    const float l = std::max(1e-3f, std::sqrt(back[0] * back[0] + back[1] * back[1] + back[2] * back[2]));
    for (float &v : back) v /= l;
    const float flat = std::max(1e-4f, std::hypot(back[0], back[2]));
    const float right[3] = {back[2] / flat, 0.0f, -back[0] / flat};
    const float up[3] = {back[1] * right[2] - back[2] * right[1], back[2] * right[0] - back[0] * right[2], back[0] * right[1] - back[1] * right[0]};
    std::copy_n(right, 3, r.a[0]);
    std::copy_n(up, 3, r.a[1]);
    std::copy_n(back, 3, r.a[2]);
    std::copy_n(eye, 3, r.eye);
    return r;
}
// Over a fight: the middle and the distance are springs, so that a leap or a
// charge does not shake the picture.
void follow_fight(const psprecomp::GuestMemory &m, const TestView &v, float eye[3], float to[3]) {
    static float now[5]{}, speed[5]{};   // x, y, z of the middle, how far they spread, and the way down
    static bool begun = false;
    static std::uint64_t since = 0u;
    static int who = 0;   // "with": the one it follows
    static float goes = 0.0f;   // "lead": which way they do
    static bool gone = false;
    if (since != v.from) { since = v.from; begun = gone = false; who = 0; }
    constexpr float kDegree = 0.0174532925f;
    if (const float way = std::atan2(speed[0], speed[2]); v.lead && begun && std::hypot(speed[0], speed[2]) > (gone ? 60.0f : 5.0f)) {
        goes = gone ? goes + std::remainder(way - goes, 6.2831853f) / 90.0f : way;   // half of a turn in a second
        gone = true;
    }
    const float yaw = v.lead ? goes + v.eye[2] * kDegree : (v.eye[2] + v.to[0] * static_cast<float>(g_vblank - v.from) / 60.0f) * kDegree;
    const auto look = [&](const float mid[3], float spread, float down) {
        const float far = v.eye[0] + std::clamp(spread - 250.0f, 0.0f, 700.0f) * 1.1f;
        to[0] = mid[0]; to[1] = mid[1] + 90.0f; to[2] = mid[2];
        eye[0] = to[0] + std::sin(yaw) * std::cos(down * kDegree) * far;
        eye[1] = to[1] + std::sin(down * kDegree) * far;
        eye[2] = to[2] + std::cos(yaw) * std::cos(down * kDegree) * far;
    };
    float at[5]{};
    if (v.one >= 0 ? field_one(v.one, who, at) : field_middle(m, at, at[3])) {
        if (!begun || std::hypot(at[0] - now[0], at[2] - now[2]) > 3000.0f) { std::copy_n(at, 4, now); now[4] = v.eye[1]; std::fill_n(speed, 5, 0.0f); }
        begun = true;
        // Behind a wall or in one: from further above, over it.
        for (at[4] = v.eye[1]; at[4] < 78.0f; at[4] += 6.0f)
            if (look(now, now[3], at[4]); !field_blocked(to, eye)) break;
        constexpr float kStep = 1.0f / 60.0f;
        for (int k = 0; k < 5; ++k) {
            const float pull = k == 3 ? 1.8f : 3.0f;
            speed[k] += (pull * pull * (at[k] - now[k]) - 2.0f * pull * speed[k]) * kStep;
            now[k] += speed[k] * kStep;
        }
    }
    look(now, now[3], now[4]);
}
// Behind the hunters, low, with their monster over them: both ends are springs,
// and so is the way from it to them, which turns no faster than they walk round it.
void face_fight(const psprecomp::GuestMemory &m, const TestView &v, float eye[3], float to[3]) {
    static float now[9]{}, speed[9]{};   // the monster, the hunters, the way (x, z), the way down
    static bool begun = false;
    static std::uint64_t since = 0u;
    if (since != v.from) { since = v.from; begun = false; }
    constexpr float kDegree = 0.0174532925f;
    const float side = (v.eye[2] + v.to[0] * static_cast<float>(g_vblank - v.from) / 60.0f) * kDegree;
    const auto look = [&](const float s[9], float down) {
        const float yaw = std::atan2(s[6], s[7]) + side, apart = std::hypot(s[3] - s[0], s[5] - s[2]);
        const float far = v.eye[0] + std::min(apart, 900.0f);   // from the monster: past them, so far
        to[0] = std::lerp(s[0], s[3], 0.35f); to[1] = std::lerp(s[1], s[4], 0.35f) + 130.0f; to[2] = std::lerp(s[2], s[5], 0.35f);
        eye[0] = s[0] + std::sin(yaw) * std::cos(down * kDegree) * far;
        eye[1] = std::lerp(s[1], s[4], 0.7f) + 60.0f + std::sin(down * kDegree) * far;
        eye[2] = s[2] + std::cos(yaw) * std::cos(down * kDegree) * far;
    };
    float at[9]{};
    if (field_sides(m, at, at + 3)) {
        const float dx = at[3] - at[0], dz = at[5] - at[2], d = std::hypot(dx, dz);
        if (!begun || std::hypot(at[0] - now[0], at[2] - now[2]) > 3000.0f) {
            std::copy_n(at, 6, now);
            now[6] = d > 1.0f ? dx / d : 0.0f; now[7] = d > 1.0f ? dz / d : 1.0f; now[8] = v.eye[1];
            std::fill_n(speed, 9, 0.0f);
        }
        begun = true;
        const bool clear = d > 160.0f;   // all about it: the side they were on stays
        at[6] = clear ? dx / d : now[6];
        at[7] = clear ? dz / d : now[7];
        for (at[8] = v.eye[1]; at[8] < 60.0f; at[8] += 5.0f)
            if (look(now, at[8]); !field_blocked(to, eye)) break;
        constexpr float kStep = 1.0f / 60.0f;
        for (int k = 0; k < 9; ++k) {
            const float pull = k < 3 ? 5.0f : k < 6 ? 2.5f : k < 8 ? 1.3f : 3.0f;
            speed[k] += (pull * pull * (at[k] - now[k]) - 2.0f * pull * speed[k]) * kStep;
            now[k] += speed[k] * kStep;
        }
    }
    look(now, now[8]);
}
// Before the monster, a little to one side of the way it looks and at its
// height, the hunters about it: it turns as the monster does, only softer, and
// goes higher where something of the place or a hunter is in the way.
void face_head(const psprecomp::GuestMemory &m, const TestView &v, float eye[3], float to[3]) {
    static float now[6]{}, speed[6]{};   // the monster, the way to the eye (x, z), the way down
    static bool begun = false;
    static float sign = 1.0f;
    static std::uint64_t since = 0u;
    if (since != v.from) { since = v.from; begun = false; }
    constexpr float kDegree = 0.0174532925f;
    const float side = std::fabs(v.eye[2]) * kDegree, turn = v.to[0] * static_cast<float>(g_vblank - v.from) / 60.0f * kDegree;
    const auto look = [&](const float s[6], float down) {
        const float yaw = std::atan2(s[3], s[4]) + turn;
        const float on = v.eye[0] * 0.22f;   // (a big one's head is far before its middle)
        to[0] = s[0] + std::sin(yaw) * on; to[1] = s[1] + 150.0f; to[2] = s[2] + std::cos(yaw) * on;
        eye[0] = s[0] + std::sin(yaw) * std::cos(down * kDegree) * v.eye[0];
        eye[1] = s[1] + 110.0f + std::sin(down * kDegree) * v.eye[0];
        eye[2] = s[2] + std::cos(yaw) * std::cos(down * kDegree) * v.eye[0];
    };
    float at[6]{}, hunters[3], facing = 0.0f;
    if (field_sides(m, at, hunters, &facing)) {
        const bool cut = !begun || std::hypot(at[0] - now[0], at[2] - now[2]) > 3000.0f;
        if (cut) sign = std::remainder(std::atan2(hunters[0] - at[0], hunters[2] - at[2]) - facing, 6.2831853f) > 0.0f ? -1.0f : 1.0f;
        at[3] = std::sin(facing + sign * side); at[4] = std::cos(facing + sign * side);
        if (cut) { std::copy_n(at, 5, now); now[5] = v.eye[1]; std::fill_n(speed, 6, 0.0f); }
        begun = true;
        for (at[5] = v.eye[1]; at[5] < 50.0f; at[5] += 5.0f)
            if (look(now, at[5]); !field_blocked(to, eye) && field_nearest(eye) > 230.0f) break;
        constexpr float kStep = 1.0f / 60.0f;
        for (int k = 0; k < 6; ++k) {
            const float pull = k < 3 ? 4.0f : k < 5 ? 1.6f : 3.0f;
            speed[k] += (pull * pull * (at[k] - now[k]) - 2.0f * pull * speed[k]) * kStep;
            now[k] += speed[k] * kStep;
        }
    }
    look(now, now[5]);
}
// Over to one who drinks, the monster behind them, and back: a glide, no cut. The place is chosen when they
// begin and stays until a while after; false: nobody drinks.
bool drink_view(const psprecomp::GuestMemory &m, const TestView &v, float eye[3], float to[3]) {
    static int whose = 0, stays = 0;
    static float there = 0.0f;   // 0: the fight's view, 1: theirs
    static float eye_at[3]{}, to_at[3]{};
    float hunter[3], monster[3];
    const int who = field_drinker(m, hunter, monster);
    if (who != 0 && who != whose && there == 0.0f) {
        whose = who;
        constexpr float kDegree = 0.0174532925f;
        const float yaw = std::atan2(hunter[0] - monster[0], hunter[2] - monster[2]) + v.eye[2] * kDegree;
        to_at[0] = hunter[0]; to_at[1] = hunter[1] + 95.0f; to_at[2] = hunter[2];
        for (float down = v.eye[1]; down < 80.0f; down += 5.0f) {
            eye_at[0] = to_at[0] + std::sin(yaw) * std::cos(down * kDegree) * v.eye[0];
            eye_at[1] = to_at[1] + std::sin(down * kDegree) * v.eye[0];
            eye_at[2] = to_at[2] + std::cos(yaw) * std::cos(down * kDegree) * v.eye[0];
            if (!field_blocked(to_at, eye_at)) break;
        }
        std::fprintf(stderr, "[camera] vblank %llu: the film turns to hunter %d, who drinks\n", static_cast<unsigned long long>(g_vblank), who);
    }
    if (who != 0 && who == whose) stays = 50;
    else if (stays > 0) --stays;
    there = std::clamp(there + (stays > 0 ? 1.0f : -1.0f) / 55.0f, 0.0f, 1.0f);
    if (there == 0.0f) { whose = 0; return false; }
    const float part = there * there * (3.0f - 2.0f * there);
    for (int k = 0; k < 3; ++k) {
        eye[k] += (eye_at[k] - eye[k]) * part;
        to[k] += (to_at[k] - to[k]) * part;
    }
    return true;
}
// From the hunter's head round the horizon.
void round_view(psprecomp::GuestMemory &m, const TestView &v, float eye[3], float to[3]) {
    float at[3];
    if (!hunter_position(m, at)) return;
    constexpr float kDegree = 0.0174532925f;
    const auto turns = static_cast<std::uint64_t>(static_cast<double>(g_vblank - v.from) / v.eye[2]);
    const float yaw = std::fmod(static_cast<float>(turns) * v.eye[1], 360.0f);
    if (static std::uint64_t said = ~0ull; said != turns) {
        said = turns;
        std::fprintf(stderr, "[camera] vblank %llu: looks round, %.0f degrees, from (%.0f %.0f %.0f)\n", static_cast<unsigned long long>(g_vblank), static_cast<double>(yaw), static_cast<double>(at[0]), static_cast<double>(at[1]), static_cast<double>(at[2]));
    }
    eye[0] = at[0]; eye[1] = at[1] + 230.0f; eye[2] = at[2];
    to[0] = eye[0] + std::sin(yaw * kDegree) * 1000.0f;
    to[1] = eye[1] + std::tan(std::clamp(v.eye[0], -89.0f, 89.0f) * kDegree) * 1000.0f;
    to[2] = eye[2] + std::cos(yaw * kDegree) * 1000.0f;
}
std::mutex g_test_lock;
bool g_test_on = false;
Axes g_test_game{}, g_test_own{};   // the game's view, and ours
void test_view_vblank(psprecomp::GuestMemory &m) {
    if (test_views().empty()) return;
    const TestView *now = nullptr;
    const TestView *drink = nullptr;
    for (const TestView &v : test_views()) if (g_vblank >= v.from) (v.drink ? drink : now) = &v;
    const std::uint32_t block = m.aot_load32(kActiveCamera);
    const std::lock_guard<std::mutex> hold(g_test_lock);
    g_test_on = now != nullptr && now->on && in_ram(block);
    if (!g_test_on) return;
    float eye[3], to[3];
    for (std::uint32_t k = 0; k < 3u; ++k) {
        eye[k] = load_float(m, block + kEye + 4u * k);
        to[k] = load_float(m, block + kTarget + 4u * k);
    }
    g_test_game = axes_of(eye, to);
    if (now->round) round_view(m, *now, eye, to);
    else if (now->head) face_head(m, *now, eye, to);
    else if (now->face) face_fight(m, *now, eye, to);
    else if (now->follow) follow_fight(m, *now, eye, to);
    else { std::copy_n(now->eye, 3, eye); std::copy_n(now->to, 3, to); }
    if (drink != nullptr) drink_view(m, *drink, eye, to);
    g_test_own = axes_of(eye, to);
}
void adjust_for_test(std::array<float, 12> &w) {
    const std::lock_guard<std::mutex> hold(g_test_lock);
    if (!g_test_on) return;
    // Out of the game's camera into the world, and into ours.
    float turn[3][3], moved[3];
    for (int row = 0; row < 3; ++row) {
        moved[row] = 0.0f;
        for (int k = 0; k < 3; ++k) moved[row] += g_test_own.a[row][k] * (g_test_game.eye[k] - g_test_own.eye[k]);
        for (int col = 0; col < 3; ++col) {
            turn[row][col] = 0.0f;
            for (int k = 0; k < 3; ++k) turn[row][col] += g_test_own.a[row][k] * g_test_game.a[col][k];
        }
    }
    const std::array<float, 12> from = w;
    for (std::size_t c = 0; c < 4u; ++c)
        for (std::size_t row = 0; row < 3u; ++row)
            w[c * 3u + row] = turn[row][0] * from[c * 3u] + turn[row][1] * from[c * 3u + 1u] + turn[row][2] * from[c * 3u + 2u] + (c == 3u ? moved[row] : 0.0f);
}

// The game leaves out whom its own camera does not see, whoever is far
// behind it, and the pieces of a map that are (a piece of ground in the Desert:
// what stood on it then stood over the far sand of the backdrop, LEARNINGS 2026-12-29); a test view may look right at them (a monster was gone and its
// shadow walked on). With a test view all are seen, and their depth, which
// also sorts them, is the test view's.
constexpr std::uint32_t kIsSeen = 0x088160E8u, kIsAhead = 0x08816060u, kQueues = 0x0884CBD8u;   // (camera, middle, radius) both; (list, kind, thing, place)
constexpr std::uint32_t kDepthRow = 0xB88u;   // of the camera's view matrix: x, y, z, 1, each 0x10 on
psprecomp::Runtime::RecompiledFunction g_is_seen = nullptr, g_is_ahead = nullptr, g_queues = nullptr;
void seen_hook(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    if (float eye[3]; !camera_test_view(eye)) return g_is_seen(runtime, ctx);
    ctx.gpr[2] = 1u;
    ctx.pc = ctx.gpr[31];
}
void ahead_hook(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    if (float eye[3]; !camera_test_view(eye)) return g_is_ahead(runtime, ctx);
    ctx.gpr[2] = 1u;
    ctx.pc = ctx.gpr[31];
}
void queue_hook(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    psprecomp::GuestMemory &m = runtime.memory();
    const std::uint32_t camera = m.load32(kActiveCamera);
    float eye[3], to[3];
    if (!camera_test_view(eye, to) || !in_ram(camera)) return g_queues(runtime, ctx);
    const Axes own = axes_of(eye, to);
    const float row[4] = {own.a[2][0], own.a[2][1], own.a[2][2], -(own.a[2][0] * eye[0] + own.a[2][1] * eye[1] + own.a[2][2] * eye[2])};
    std::uint32_t was[4];
    for (std::uint32_t k = 0u; k < 4u; ++k) {
        was[k] = m.load32(camera + kDepthRow + 0x10u * k);
        m.store32(camera + kDepthRow + 0x10u * k, std::bit_cast<std::uint32_t>(row[k]));
    }
    g_queues(runtime, ctx);   // (calls nothing: it is through when this returns)
    for (std::uint32_t k = 0u; k < 4u; ++k) m.store32(camera + kDepthRow + 0x10u * k, was[k]);
}

// A GE world matrix is 4x3, column-major: entry c * 3 + r is row r, column c
// of the rotation, and 9..11 the translation. Here it maps a model straight
// to camera space. The new matrix is A * W, A = turn about the hunter.
// PSPRECOMP_MHFU_HIDE_PLAYER=1 (for films of the places and their people): he
// and his weapon are not drawn. The game goes on with him as ever.
bool hides_player() {
    static const bool on = [] { const char *e = std::getenv("PSPRECOMP_MHFU_HIDE_PLAYER"); return e != nullptr && *e == '1'; }();
    return on;
}
// What the GE applies to one picture. Settled when the game sends that picture's
// list to be drawn, so all of it is turned alike.
struct DrawnTurn {
    bool hides = false;         // the player is not drawn, and his feet are here in the picture's space
    float feet[3]{};
    bool on = false;
    float yaw = 0.0f, pitch = 0.0f, pivot_z = 0.0f;
    float up[3] = {0.0f, 1.0f, 0.0f};
    float yaw_pivot_z = 0.0f;   // the turn's own: the hunter, where the look point is past him
    float wider = 1.0f;         // how much more of the place is seen, up and down, than the game meant
};
// About the up axis (Rodrigues), then the tilt about x.
void turn_world(std::array<float, 12> &w, const DrawnTurn &d) {
    if (!d.on || (d.yaw == 0.0f && d.pitch == 0.0f)) return;
    const auto turn = [&w](const float rot[3][3], float pivot_z) {
        const float pivot[3] = {0.0f, 0.0f, pivot_z};
        float r[3][3], tr[3];
        for (int row = 0; row < 3; ++row) {
            for (int col = 0; col < 3; ++col) r[row][col] = w[col * 3 + row];
            tr[row] = w[9 + row] - pivot[row];
        }
        for (int row = 0; row < 3; ++row) {
            for (int col = 0; col < 3; ++col)
                w[col * 3 + row] = rot[row][0] * r[0][col] + rot[row][1] * r[1][col] + rot[row][2] * r[2][col];
            w[9 + row] = rot[row][0] * tr[0] + rot[row][1] * tr[1] + rot[row][2] * tr[2] + pivot[row];
        }
    };
    if (d.yaw != 0.0f) {
        const float ax = d.up[0], ay = d.up[1], az = d.up[2];
        const float c = std::cos(d.yaw), s = std::sin(d.yaw), k = 1.0f - c;
        const float u[3][3] = {{c + ax * ax * k, ax * ay * k - az * s, ax * az * k + ay * s},
                               {ay * ax * k + az * s, c + ay * ay * k, ay * az * k - ax * s},
                               {az * ax * k - ay * s, az * ay * k + ax * s, c + az * az * k}};
        turn(u, d.yaw_pivot_z);
    }
    if (d.pitch != 0.0f) {
        const float cp = std::cos(d.pitch), sp = std::sin(d.pitch);
        const float x[3][3] = {{1.0f, 0.0f, 0.0f}, {0.0f, cp, -sp}, {0.0f, sp, cp}};
        turn(x, d.pivot_z);
    }
}
// As it stands now.
DrawnTurn turn_now() {
    DrawnTurn d;
    d.on = g_view_on.load(std::memory_order_relaxed);
    // With it off, what is left there is from the last place it was on.
    d.yaw = d.on ? g_view_yaw.load(std::memory_order_relaxed) : 0.0f;
    d.pitch = d.on ? g_view_pitch.load(std::memory_order_relaxed) : 0.0f;
    d.pivot_z = d.yaw_pivot_z = g_pivot_z.load(std::memory_order_relaxed);
    d.up[0] = g_up_x.load(std::memory_order_relaxed);
    d.up[1] = g_up_y.load(std::memory_order_relaxed);
    d.up[2] = g_up_z.load(std::memory_order_relaxed);
    return d;
}
// The turn of the picture being drawn: two places, the one in use named by
// g_sent_at, so that a list still being drawn is not turned by the next one's.
DrawnTurn g_sent[2];
std::atomic<int> g_sent_at{-1};   // -1: the game has sent none yet
float g_late_yaw = 0.0f, g_late_pitch = 0.0f;   // in the picture last sent

// A sheet before the eye that goes with it (the Swamp's mist by night, two of them): the game puts it
// at the eye itself, never turned, and just large enough for its own view. A body is at the eye as
// well, its bones have the place; but its matrix has size 1, a sheet's its model's (in the thousands).
bool sheet_before_the_eye(const std::array<float, 12> &w) {
    return w[0] > 100.0f && w[4] > 100.0f && w[8] > 100.0f && std::fabs(w[1]) + std::fabs(w[2]) + std::fabs(w[3]) + std::fabs(w[5]) + std::fabs(w[6]) + std::fabs(w[7]) < 0.01f &&
           std::fabs(w[9]) + std::fabs(w[10]) + std::fabs(w[11]) < 0.1f;
}
constexpr float kOwnShape = 480.0f / 272.0f;   // of the game's own view: across to up

void adjust_world(std::array<float, 12> &w, const std::array<float, 16> &projection) {
    // Only perspective draws (the 3D scene); flat overlays keep their place.
    if (projection[15] != 0.0f) return;
    const int at = g_sent_at.load(std::memory_order_acquire);
    // It stays before the eye when the view is turned on, and grows with the view (camera_fov, a wide screen).
    static const bool sheets = [] { const char *e = std::getenv("PSPRECOMP_MHFU_SHEETS"); return !(e != nullptr && *e == '0'); }();
    if (sheets && sheet_before_the_eye(w)) {
        const float up = at >= 0 ? g_sent[at].wider : 1.0f;
        const float across = projection[0] > 0.0f ? std::max(1.0f, projection[5] / projection[0] / kOwnShape) : 1.0f;
        w[0] *= up * across;
        w[4] *= up;
        static const bool log = std::getenv("PSPRECOMP_MHFU_CAMERA_LOG") != nullptr;
        if (static float said = 1.0f; log && std::fabs(up * across - said) > 0.05f)
            said = up * across, std::fprintf(stderr, "[camera] a sheet before the eye, %.2f as wide and %.2f as high\n", static_cast<double>(up * across), static_cast<double>(up));
        return;
    }
    // His round shadow is drawn apart from him, about his feet (or on the ground
    // under them; seen up to 31 aside): out of sight with it. Whoever else is in
    // that circle stays: a body's matrix has size 1, a shadow's its model's (in the hundreds).
    if (at >= 0 && g_sent[at].hides) {
        const DrawnTurn &d = g_sent[at];
        const float v[3] = {w[9] - d.feet[0], w[10] - d.feet[1], w[11] - d.feet[2]};
        const float above = v[1] * d.up[1] + v[2] * d.up[2], aside = v[0] * v[0] + v[1] * v[1] + v[2] * v[2] - above * above;
        const bool body = w[0] * w[0] + w[1] * w[1] + w[2] * w[2] < 100.0f;
        if (!body && aside < 40.0f * 40.0f && above > -400.0f && above < 60.0f) {
            for (std::size_t k = 1u; k < 3u; ++k) w[9u + k] -= 100000.0f * d.up[k];
        }
    }
    if (!test_views().empty()) adjust_for_test(w);
    turn_world(w, at >= 0 ? g_sent[at] : turn_now());
}

// The hunt's view is the mouse's (or the stick's), not the game's.
bool view_held() {
    static const bool on = [] { const char *e = std::getenv("PSPRECOMP_MHFU_CAMERA_HOLD"); return !(e != nullptr && *e == '0'); }();
    return on && modern_controls_enabled();
}
constexpr std::uint32_t kPullsIn = 0x0888FCE4u;   // (parent): whether a blocked eye is pulled in
constexpr std::uint32_t kBlocked = 0x89u, kPulledIn = 0x8Cu, kPlayerTurns = 0x8Du, kFollows = 0x91u, kFollowsIn = 0x92u, kRecentres = 0x8Eu, kCameraButtons = 0x84u;
psprecomp::Runtime::RecompiledFunction g_pulls_in = nullptr;
void pulls_in_hook(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    if (!view_held()) {
        g_pulls_in(runtime, ctx);
        return;
    }
    ctx.gpr[2] = 1u;
    ctx.pc = ctx.gpr[31];
}
// With a wall close behind him the pulled-in eye is in the hunter's back, and a
// view that stays where the mouse left it stays there (the game's own turned
// away from the wall). So it goes up over his shoulders instead, the more the
// closer the wall is. This is the call after the game has copied the eye it
// worked out (parent + 0xA0) to where it is used (parent): only that one is
// lifted, its next update goes on from its own.
constexpr std::uint32_t kEyeCopied = 0x0888D1BCu;   // (parent): the shake to add
psprecomp::Runtime::RecompiledFunction g_eye_copied = nullptr;
bool g_lifts_eye = false;   // on a hunt: the village's own views are left alone
float g_lifted = 0.0f;      // 0..1 of the way up
void lift_eye(psprecomp::GuestMemory &m, std::uint32_t parent) {
    constexpr float kClose = 240.0f, kUp = 190.0f, kFlat = 60.0f, kAhead = 110.0f, kShare = 0.3f;
    float &shown = g_lifted;
    const std::uint32_t camera = parent + kCameraFromParent;
    float eye[3], look[3], at[3], wanted[3];
    for (std::uint32_t k = 0u; k < 3u; ++k) {
        eye[k] = load_float(m, parent + 4u * k);
        look[k] = load_float(m, parent + 0x10u + 4u * k);   // a pulled-in eye looks past him
        at[k] = load_float(m, camera + 0x50u + 4u * k);       // the hunter's shoulders
        wanted[k] = load_float(m, camera + 0x40u + 4u * k);   // where it would be without walls
        if (!std::isfinite(eye[k]) || !std::isfinite(look[k]) || !std::isfinite(at[k]) || !std::isfinite(wanted[k])) return;
    }
    const float away = std::sqrt((eye[0] - at[0]) * (eye[0] - at[0]) + (eye[1] - at[1]) * (eye[1] - at[1]) + (eye[2] - at[2]) * (eye[2] - at[2]));
    const float meant = std::sqrt((wanted[0] - at[0]) * (wanted[0] - at[0]) + (wanted[1] - at[1]) * (wanted[1] - at[1]) + (wanted[2] - at[2]) * (wanted[2] - at[2]));
    if (meant < 1.0f) return;
    // Its lowest camera height has the eye at 198 without a wall. An aim's view
    // is the game's: the mouse turns the hunter then, and could not raise it.
    const float reach = std::min(kClose, meant * 0.9f);
    const bool aims = modern_controls_aim_held() && modern_controls_ranged_drawn();
    const float close = aims ? 0.0f : std::clamp(1.0f - away / reach, 0.0f, 1.0f);
    shown += (close - shown) * kShare;
    if (shown < 0.01f) return;
    const float x = wanted[0] - at[0], z = wanted[2] - at[2], far = std::hypot(x, z), flat = std::hypot(eye[0] - at[0], eye[2] - at[2]);
    if (far < 1.0f) return;
    if (flat < kFlat) {
        eye[0] += (at[0] + x / far * kFlat - eye[0]) * shown;
        eye[2] += (at[2] + z / far * kFlat - eye[2]) * shown;
    }
    eye[1] += kUp * shown;
    const float ahead[3] = {at[0] - x / far * kAhead, at[1], at[2] - z / far * kAhead};
    for (std::uint32_t k = 0u; k < 3u; ++k) {
        look[k] += (ahead[k] - look[k]) * shown;
        m.store32(parent + 4u * k, std::bit_cast<std::uint32_t>(eye[k]));
        m.store32(parent + 0x10u + 4u * k, std::bit_cast<std::uint32_t>(look[k]));
    }
    if (static const bool log = std::getenv("PSPRECOMP_MHFU_CAMERA_LOG") != nullptr; log && g_vblank % 10u < 2u)
        std::fprintf(stderr, "[camera] vblank %llu: the eye is %.0f from him and goes up %.0f\n", static_cast<unsigned long long>(g_vblank), away, kUp * shown);
}
// The game brings the eye in before a wall and puts it back the moment the way
// is clear: past each post and corner the picture jumps in and out. In stays at
// once (or the wall would be between them); out it goes by a share of what is
// left. Along the line from his shoulders to the game's own eye, so never
// further out than the game found clear.
bool g_comes_out = false;
float g_shown_reach = 0.0f;
// And in before it has to (mhfu_camera_walls.hpp), by the area's own walls: the
// mesh the game's test uses, without the triangles its cameras go through.
// PSPRECOMP_MHFU_CAMERA_SOFT_WALLS=0: at the wall, all at once.
bool soft_walls_allowed() {
    static const bool on = [] { const char *e = std::getenv("PSPRECOMP_MHFU_CAMERA_SOFT_WALLS"); return !(e != nullptr && *e == '0'); }();
    return on;
}
SoftWalls g_soft_walls;
struct HuntWalls {
    std::uint32_t block = 0u, size = 0u, mask = 0u;
    std::vector<WallTriangle> list;
} g_hunt_walls;
const std::vector<WallTriangle> &hunt_walls(psprecomp::GuestMemory &m) {
    constexpr std::uint32_t kWallMesh = 0x09D19A90u, kMagic = 0x53544948u, kTriangle = 56u;   // "HITS"
    HuntWalls &h = g_hunt_walls;
    const std::uint32_t block = m.load32(kWallMesh), game = m.load32(0x089CC558u);
    if (!in_ram(block) || m.load32(block - 8u) != kMagic) {
        h = {};
        return h.list;
    }
    const std::uint32_t size = m.load32(block - 4u), mask = 0x8009u | (in_ram(game) && (m.load32(game + 0x6AF14u) & 2u) != 0u ? 0x4000u : 0u);
    if (block == h.block && size == h.size && mask == h.mask) return h.list;
    h = {block, size, mask, {}};
    const std::uint32_t first = m.load32(block + 0x1Cu), end = block - 8u + size;
    if (!in_ram(first) || !in_ram(end) || first >= end || (end - first) / kTriangle > 20000u) return h.list;
    for (std::uint32_t t = first; t + kTriangle <= end; t += kTriangle) {
        if ((m.load16(t + 2u) & mask) != 0u) continue;
        WallTriangle w;
        for (std::uint32_t k = 0u; k < 9u; ++k) w.corner[k / 3u][k % 3u] = load_float(m, t + 4u + 4u * k);
        for (std::uint32_t k = 0u; k < 3u; ++k) w.normal[k] = load_float(m, t + 0x28u + 4u * k);
        h.list.push_back(w);
    }
    std::fprintf(stderr, "[camera] vblank %llu: %zu walls round here\n", static_cast<unsigned long long>(g_vblank), h.list.size());
    return h.list;
}
void ease_out(psprecomp::GuestMemory &m, std::uint32_t parent) {
    static const bool on = [] { const char *e = std::getenv("PSPRECOMP_MHFU_CAMERA_EASE_OUT"); return !(e != nullptr && *e == '0'); }();
    if (!on) return;
    constexpr float kShare = 0.08f, kBlockedAt = 0.97f, kThere = 4.0f;
    const std::uint32_t camera = parent + kCameraFromParent;
    float at[3], out[3], wanted[3], away = 0.0f, meant = 0.0f;
    for (std::uint32_t k = 0u; k < 3u; ++k) {
        at[k] = load_float(m, camera + 0x50u + 4u * k);
        out[k] = load_float(m, parent + 4u * k) - at[k];
        wanted[k] = load_float(m, camera + 0x40u + 4u * k);
        const float want = wanted[k] - at[k];
        away += out[k] * out[k];
        meant += want * want;
    }
    away = std::sqrt(away);
    meant = std::sqrt(meant);
    if (!std::isfinite(away) || !std::isfinite(meant) || away < 1.0f) {
        g_comes_out = false;
        g_soft_walls.restart();
        return;
    }
    // Not for an aim: the mouse turns the hunter then, and the view is the game's.
    if (soft_walls_allowed() && !(modern_controls_aim_held() && modern_controls_ranged_drawn())) {
        const float reach = g_soft_walls.step(hunt_walls(m), at, wanted, away);
        g_comes_out = g_soft_walls.nearer();
        g_shown_reach = reach;
        if (static const bool log = std::getenv("PSPRECOMP_MHFU_CAMERA_LOG") != nullptr; log)
            std::fprintf(stderr, "[camera] vblank=%llu walls: the game %.0f, ahead %.0f, shown %.0f of %.0f\n", static_cast<unsigned long long>(g_vblank), away, g_soft_walls.limit(), reach, meant);
        if (g_comes_out) for (std::uint32_t k = 0u; k < 3u; ++k)
            m.store32(parent + 4u * k, std::bit_cast<std::uint32_t>(at[k] + out[k] * reach / away));
        return;
    }
    g_soft_walls.restart();
    const bool blocked = away < meant * kBlockedAt;
    if (!g_comes_out && !blocked) return;
    if (!g_comes_out || away <= g_shown_reach) g_shown_reach = away;
    else g_shown_reach += (away - g_shown_reach) * kShare;
    g_comes_out = blocked || away - g_shown_reach > kThere;
    if (!g_comes_out || g_shown_reach >= away) return;
    for (std::uint32_t k = 0u; k < 3u; ++k)
        m.store32(parent + 4u * k, std::bit_cast<std::uint32_t>(at[k] + out[k] * g_shown_reach / away));
}
void eye_copied_hook(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    if (g_lifts_eye && view_held() && !g_orbit_on && ctx.gpr[4] >= 0x08800000u && ctx.gpr[4] < 0x0A000000u) {
        ease_out(runtime.memory(), ctx.gpr[4]);
        lift_eye(runtime.memory(), ctx.gpr[4]);
    }
    g_eye_copied(runtime, ctx);
}
constexpr std::uint32_t kDrawnCamera = 0xA8Du, kStageCameras = 0xAACu, kRecordInUse = 0xA90u, kMainRecord = 0x28u, kRecordKind = 0x2u;
// The hunter the cameras follow, 0 if there is none: its group and state (his
// weapon away: group 0) are +0x298 and +0x299. (Not what kHunterPointer leads
// to: that has zeros there.)
std::uint32_t followed_hunter(const psprecomp::GuestMemory &m) {
    const std::uint32_t cameras = m.load32(kActiveCamera), hunter = in_ram(cameras) ? m.load32(cameras + 0xA84u) : 0u;
    return in_ram(hunter) ? hunter : 0u;
}
// The states in which the game recentres a pulled-in view (0x088DA324).
bool recentres_pulled_in(const psprecomp::GuestMemory &m) {
    const std::uint32_t hunter = followed_hunter(m);
    if (hunter == 0u) return true;
    const std::uint32_t kind = m.load8(hunter + 0x298u), motion = m.load8(hunter + 0x299u);
    return kind == 0u && ((motion >= 0x27u && motion <= 0x2Bu) || motion == 0x77u || motion == 0x78u);
}

// The states of a sprint (R held and the stamina going): 0x1F, 0x20 from a
// monster near, 0x46 from that. Other groups use the same numbers.
bool sprints(const psprecomp::GuestMemory &m) {
    const std::uint32_t hunter = followed_hunter(m);
    if (hunter == 0u || m.load8(hunter + 0x298u) != 0u) return false;
    const std::uint32_t state = m.load8(hunter + 0x299u);
    return state == 0x1Fu || state == 0x20u || state == 0x46u;
}

// How far the camera stands on a hunt. The camera takes its place from a table
// of the stage's, an entry for each of the player's five heights: +4 the eye's
// height, +8 how far behind him, +0x10 the look point's height. Those are scaled
// about the look point (so he stays where he is in the picture) while the game
// works its cameras out, and put back before it builds the view. So its wall
// tests, and the start and end of an aim, are for the place where the eye goes.
// Only the stage's own table (kind 0): the one in the program is copied to new
// ones (0x08814BE0).
constexpr float kNearestHunt = 0.5f, kFarthestHunt = 1.4f, kSprintBack = 1.08f;
float g_hunt_zoom = 1.0f, g_hunt_zoom_target = 1.0f, g_sprint_back = 1.0f;
struct ScaledWord { std::uint32_t at, was, now; };
std::array<ScaledWord, 10> g_scaled{};
std::size_t g_scaled_count = 0u;
float hunt_distance() { return std::clamp(g_hunt_zoom * g_sprint_back, kNearestHunt, kFarthestHunt * kSprintBack); }
// How low the mouse tilts the view: from farther off no lower over the ground.
float lowest_elevation() { return g_lifts_eye && !g_orbit_on ? kMinElevation / std::max(1.0f, hunt_distance()) : kMinElevation; }
void restore_levels(psprecomp::GuestMemory &m) {
    for (std::size_t k = 0u; k < g_scaled_count; ++k)
        if (m.load32(g_scaled[k].at) == g_scaled[k].now) m.store32(g_scaled[k].at, g_scaled[k].was);
    g_scaled_count = 0u;
}
void scale_levels(psprecomp::GuestMemory &m) {
    const float f = hunt_distance();
    if (std::fabs(f - 1.0f) < 0.001f) return;
    const std::uint32_t cameras = m.load32(kActiveCamera), record = in_ram(cameras) ? m.load32(cameras + kRecordInUse) : 0u;
    if (!in_ram(record) || !in_ram(record + 0xE0u) || m.load8(record + kRecordKind) != 0u) return;
    std::array<ScaledWord, 10> words{};
    for (std::uint32_t level = 0u; level < 5u; ++level) {
        const std::uint32_t e = record + 0x40u + 0x20u * level;
        const float height = load_float(m, e + 4u), away = load_float(m, e + 8u), look = load_float(m, e + 0x10u);
        if (!(away > 1.0f && away < 5000.0f) || !(std::fabs(height) < 5000.0f) || !(std::fabs(look) < 5000.0f)) return;   // not such a table
        words[2u * level] = {e + 4u, m.load32(e + 4u), std::bit_cast<std::uint32_t>(look + (height - look) * f)};
        words[2u * level + 1u] = {e + 8u, m.load32(e + 8u), std::bit_cast<std::uint32_t>(away * f)};
    }
    for (const ScaledWord &w : words) m.store32(w.at, w.now);
    g_scaled = words;
    g_scaled_count = words.size();
}

// Which of the stage's cameras is in use, by where he stands. With its byte
// 0xB14 set the game answers "the main one" itself, but clears that byte
// at each update; this gives the same answer.
constexpr std::uint32_t kPicksCamera = 0x08815024u;   // (cameras): 1 when he is in a zone; the record goes to +0xA90
psprecomp::Runtime::RecompiledFunction g_picks_camera = nullptr;
// Once the player has turned the view at the Farm, the camera that follows
// him stays with him everywhere there. The game asks whether he has left the
// place of the camera in use (kLeft), and if so picks anew: a camera that
// follows is never left, any other always, and the nearest that follows is
// picked. The game takes the eye there itself.
constexpr std::uint32_t kKeepsCamera = 0x08815108u;   // (cameras, record, 1 to enter or 2 to stay): 0 if he is in its place
psprecomp::Runtime::RecompiledFunction g_keeps_camera = nullptr;
bool keeps_own_view(psprecomp::GuestMemory &m, std::uint32_t cameras) {
    return g_own_view && in_ram(cameras) && in_ram(m.load32(cameras + kStageCameras)) && own_view_stage() &&
           m.load32(kCameraZones + kCameraZonesPart) == m.load32(cameras + kStageCameras) && g_vblank - g_last_update < 12u;
}
void keeps_camera_hook(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    if (ctx.gpr[6] == 2u && keeps_own_view(runtime.memory(), ctx.gpr[4])) {
        ctx.gpr[2] = follows(ctx.gpr[5]) ? 0u : 2u;
        ctx.pc = ctx.gpr[31];
        return;
    }
    g_keeps_camera(runtime, ctx);
}
void picks_camera_hook(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    static const bool zones = [] { const char *e = std::getenv("PSPRECOMP_MHFU_CAMERA_ZONES"); return e != nullptr && *e == '1'; }();
    const std::uint32_t cameras = ctx.gpr[4];
    if (!zones && view_held() && in_ram(cameras) && std::strstr(resident_overlay(0), "game_task") != nullptr) {
        psprecomp::GuestMemory &m = runtime.memory();
        const std::uint32_t part = m.load32(cameras + kStageCameras);
        const std::uint32_t main = in_ram(part) ? m.load32(part + kMainRecord) : 0u;
        if (in_ram(main) && m.load8(main + kRecordKind) == 0u) {   // 0: the camera that turns
            m.store32(cameras + kRecordInUse, main);
            ctx.gpr[2] = 0u;
            ctx.pc = ctx.gpr[31];
            return;
        }
    }
    if (keeps_own_view(runtime.memory(), cameras)) {
        psprecomp::GuestMemory &m = runtime.memory();
        std::uint32_t nearest = 0u;
        float at[3], least = 0.0f;
        const bool known = hunter_position(m, at);
        for (const FollowCamera &c : g_follow) {
            const std::uint32_t place = m.load32(c.record + 0x18u);   // its corner
            const float away = known && in_ram(place) ? std::hypot(load_float(m, place + 0x20u) - at[0], load_float(m, place + 0x28u) - at[2]) : 1.0e9f;
            if (nearest == 0u || away < least) { nearest = c.record; least = away; }
        }
        m.store32(cameras + kRecordInUse, nearest);
        ctx.gpr[2] = 1u;
        ctx.pc = ctx.gpr[31];
        return;
    }
    g_picks_camera(runtime, ctx);
}

// How wide the view is. A hunt's camera sees 50 degrees up and down (the
// village's 58), which on a PC's screen is close and narrow. Where the game has
// copied the camera in use to the block it draws from, the angle there is made
// wider before the projection and the planes it leaves objects out by are
// built from it. The game writes that angle anew each update. An aim keeps the
// game's (its crosshair is flat on the screen), and so do scenes.
constexpr std::uint32_t kBuildsView = 0x08815384u;   // (cameras)
constexpr std::uint32_t kSceneCamera = 0xDC4u;       // one signed byte, -1 for none
psprecomp::Runtime::RecompiledFunction g_builds_view = nullptr;
float g_fov_more = 0.0f, g_fov_drawn = 0.0f;   // radians: what is added now, and with it
std::uint64_t g_fov_at = 0u;
float g_fov_seen[6] = {};   // eye and look point of the update before
bool g_was_scene = false, g_scene_goes_on = false;
void builds_view_hook(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    const std::uint32_t cameras = ctx.gpr[4];
    restore_levels(runtime.memory());   // all the cameras are worked out
    if (in_ram(cameras)) {
        psprecomp::GuestMemory &m = runtime.memory();
        const float own = load_float(m, cameras + 0x0Cu), wanted = modern_controls_camera_fov() * 0.0174532925f;
        const bool scene = static_cast<std::int8_t>(m.load8(cameras + kSceneCamera)) >= 0;
        const bool hunt = view_held() && std::strstr(resident_overlay(0), "game_task") != nullptr;
        const float more = hunt && !scene && std::isfinite(own) && m.load8(cameras + kDrawnCamera) == 0u ? std::max(0.0f, wanted - own) : 0.0f;
        // At once in a new area and for a scene, else over a few updates.
        // Scripted scenes (camera 5) that set no start of their own go on from the
        // hunter's view, where a cut would be a jump of the zoom: those ease too.
        float seen[6];
        for (std::uint32_t k = 0u; k < 6u; ++k) seen[k] = load_float(m, cameras + (k < 3u ? 0xB40u + 4u * k : 0xB50u + 4u * (k - 3u)));
        if (!scene) g_scene_goes_on = false;
        else if (!g_was_scene) {
            float moved = 0.0f;
            for (int k = 0; k < 6; ++k) moved = std::max(moved, std::fabs(seen[k] - g_fov_seen[k]));
            g_scene_goes_on = m.load8(cameras + kSceneCamera) == 5u && moved < 2.0f;
            static const bool log = std::getenv("PSPRECOMP_MHFU_CAMERA_LOG") != nullptr;
            if (log) std::fprintf(stderr, "[camera] vblank %llu: scene camera %u begins %.1f from the view before: %s\n", static_cast<unsigned long long>(g_vblank), m.load8(cameras + kSceneCamera), moved, g_scene_goes_on ? "goes on from it" : "a cut");
        }
        g_was_scene = scene;
        std::copy(seen, seen + 6, g_fov_seen);
        const bool cut = (scene && !g_scene_goes_on) || !hunt || g_vblank - g_fov_at > 12u;
        g_fov_at = g_vblank;
        g_fov_more = cut || std::fabs(more - g_fov_more) < 0.002f ? more : g_fov_more + (more - g_fov_more) * 0.2f;
        g_fov_drawn = own + g_fov_more;
        if (g_fov_more > 0.0f) m.store32(cameras + 0x0Cu, std::bit_cast<std::uint32_t>(g_fov_drawn));
    }
    g_builds_view(runtime, ctx);
}
// Seven places in the overlays (effects drawn at a place of their own) build a
// projection with the hunt's 50 degrees written in the code: the same view as
// the rest, so the same angle.
constexpr std::uint32_t kProjection = 0x088144B4u;   // (out; angle, aspect, near, far)
psprecomp::Runtime::RecompiledFunction g_projection = nullptr;
void projection_hook(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    constexpr std::uint32_t kFifty = 0x3F5F66F4u;
    if (g_fov_more > 0.0f && std::bit_cast<std::uint32_t>(ctx.fpr[12]) == kFifty && g_vblank - g_fov_at < 12u) {
        static const bool log = std::getenv("PSPRECOMP_MHFU_CAMERA_LOG") != nullptr;
        static std::uint32_t seen[8] = {};
        if (log)
            for (std::uint32_t &s : seen) {
                if (s == ctx.gpr[31]) break;
                if (s != 0u) continue;
                s = ctx.gpr[31];
                std::fprintf(stderr, "[camera] vblank %llu: a projection of its own at 0x%08X\n", static_cast<unsigned long long>(g_vblank), s);
                break;
            }
        ctx.fpr[12] = g_fov_drawn;
    }
    g_projection(runtime, ctx);
}

// The mouse, up to the moment a picture is drawn. The game reads it, works out
// its frame, builds the list, and sends that to be drawn two vblanks later: by
// then the mouse has moved on, and the view runs after the hand. So the picture
// is turned, as it is drawn, by what the mouse did since. The game's next picture
// has that turn in it, so nothing is turned twice
// (PSPRECOMP_MHFU_CAMERA_LATE=0: drawn as the game built it).
constexpr std::uint32_t kSendsList = 0x08859728u;
psprecomp::Runtime::RecompiledFunction g_sends_list = nullptr;
constexpr float kMostLateYaw = 0.17f, kMostLatePitch = 0.09f;   // 10 and 5 degrees
constexpr float kMostTurnedYaw = 0.26f, kMostTurnedPitch = 0.14f;   // with what is added where it is drawn, and between

// Pictures between the game's (smooth_camera in keys.ini). The host draws the
// picture on screen once more, half way to the next, with its scene turned on
// by the mouse since; and the game's own pictures are turned on once more, from
// the send to when they are recorded. So each has the mouse as it is then, and
// a turn has 60 steps a second. Bodies keep the game's 30.
// PSPRECOMP_MHFU_BETWEEN=0 or 1, over the ini; without the frame limiter
// (tests) only with 1. 2: every picture once more just as it was (a check that
// drawing it again gives the same).
//
// What the mouse has turned the view by in all, in the picture's senses. Only
// the mouse's own: the swing behind a runner and the tilt's ease stay at 30.
double g_live_yaw = 0.0, g_live_pitch = 0.0;
struct TurnedPicture {
    bool known = false;
    DrawnTurn turn;                  // as it was last drawn
    double yaw = 0.0, pitch = 0.0;   // how much of the above is in it
    float late_yaw = 0.0f, late_pitch = 0.0f;   // of that, since its list's camera
    float given_yaw = 0.0f, given_pitch = 0.0f;   // the village camera's turn in its list
    std::uint64_t count = 0u;
};
TurnedPicture g_sent_picture, g_shown_picture;
std::uint64_t g_shown_at = 0u;       // the vblank of the game's last picture
bool g_editor_has_mouse = false;     // the village editor drags a piece with it
// How far a picture is turned from its list's camera, of `wanted`. No more than
// what stands beside the view allows; and the game's own picture leaves room for
// the one between that follows (`step`: the turn in a vblank), so that a flick is
// cut to even steps.
float turn_held(float wanted, float at_send, float step, float most, bool between) {
    const float room = between ? most : std::max(std::fabs(at_send), most - std::fabs(step));
    return std::clamp(wanted, -room, room);
}
float g_step_yaw = 0.0f, g_step_pitch = 0.0f;
bool g_between_on = false;
float g_orbit_given_yaw = 0.0f, g_orbit_given_pitch = 0.0f;   // the turn in the village camera's last update
bool late_allowed() {
    static const bool on = [] { const char *e = std::getenv("PSPRECOMP_MHFU_CAMERA_LATE"); return !(e != nullptr && *e == '0'); }();
    return on && view_held();
}

// What stands between the camera and the hunter is drawn see-through
// (fade_in_way in keys.ini; PSPRECOMP_MHFU_FADE=0). The host leaves out samples
// of it in an ellipse round him (GeViewFade); here are his place in the picture
// and when: while the view is the player's. Not in scenes, aims and menus, nor
// in the village's own view, whose places were made for it.
vcs::GeViewFade g_sent_fade;
float g_fade_strength = 0.0f;
std::uint32_t g_marked = 0u, g_not_marked = 0u;   // marks written since the last log line, and that could not be
void fade_for_picture(psprecomp::GuestMemory &m, std::uint32_t cameras, const float eye[3], const float forward[3], bool scene, const DrawnTurn &d) {
    constexpr float kMost = 0.85f, kMiddle = 85.0f;
    const std::uint32_t kind = m.load8(cameras + kDrawnCamera), record = m.load32(cameras + kRecordInUse);
    const bool hunt = g_lifts_eye && !g_orbit_on && kind == 0u;
    const bool town = g_orbit_on && kind == 2u && in_ram(record) && m.load8(record + kRecordKind) == 3u && !(own_view_stage() && !g_own_view) &&
        (std::fabs(g_shown_yaw) >= 0.01f || std::fabs(g_shown_pitch) >= 0.01f || std::fabs(g_zoom - 1.0f) >= 0.02f);
    float at[3], test[3];
    const bool known = hunter_position(m, at);
    if (scene || !known || hides_player() || !modern_controls_fade_in_way() || modern_controls_menu_open()) g_fade_strength = 0.0f;
    else g_fade_strength += ((!modern_controls_aiming() && (hunt || town || camera_test_view(test)) ? kMost : 0.0f) - g_fade_strength) * 0.25f;
    g_sent_fade = {};
    if (!known || g_fade_strength < 0.02f) return;
    const float flat = std::max(1e-4f, std::hypot(forward[0], forward[2]));
    const float right[3] = {-forward[2] / flat, 0.0f, forward[0] / flat}, back[3] = {-forward[0], -forward[1], -forward[2]};
    const float up[3] = {back[1] * right[2] - back[2] * right[1], back[2] * right[0] - back[0] * right[2], back[0] * right[1] - back[1] * right[0]};
    std::array<float, 12> w{};   // his feet's place in the picture's space, as the game's matrices have one
    for (std::size_t c = 0u; c < 3u; ++c) {
        w[c * 3u] = right[c];
        w[c * 3u + 1u] = up[c];
        w[c * 3u + 2u] = back[c];
        w[9] += right[c] * (at[c] - eye[c]);
        w[10] += up[c] * (at[c] - eye[c]);
        w[11] += back[c] * (at[c] - eye[c]);
    }
    if (!test_views().empty()) adjust_for_test(w);
    turn_world(w, d);
    vcs::GeViewFade fade;
    for (std::size_t k = 0u; k < 3u; ++k) {
        fade.up[k] = w[3u + k];
        fade.centre[k] = w[9u + k] + kMiddle * w[3u + k];
        fade.ground += w[3u + k] * w[9u + k];
    }
    fade.half_width = 115.0f;
    fade.half_height = 150.0f;
    fade.before = 100.0f;
    // Not with the eye nearly on him.
    fade.strength = g_fade_strength * std::clamp((-fade.centre[2] - 200.0f) / 100.0f, 0.0f, 1.0f);
    g_sent_fade = fade;
    static const std::uint64_t log = [] { const char *e = std::getenv("PSPRECOMP_MHFU_CAMERA_LOG"); return e != nullptr ? std::strtoull(e, nullptr, 10) : 0ull; }();
    // (Pictures may all fall on odd vblanks: not "% log == 0".)
    static std::uint64_t logged = 0u;
    if (log > 1u && g_vblank / log != logged && (logged = g_vblank / log, true))
        std::fprintf(stderr, "[camera] vblank=%llu fades: strength %.2f, he is %.0f away at (%.0f, %.0f); %u marks, %u not\n", static_cast<unsigned long long>(g_vblank), fade.strength, -fade.centre[2], fade.centre[0], fade.centre[1], g_marked, g_not_marked), g_marked = g_not_marked = 0u;
}
bool picture_fade(vcs::GeViewFade &fade) {   // (a picture without a new list: as the last)
    fade = g_sent_fade;
    return fade.strength > 0.0f && g_vblank - g_last_update <= 6u && !modern_controls_menu_open();
}
// The player's hunter, weapon and all, is never drawn see-through: his draws are
// marked in the list (another hunter in the way does fade). Whatever the class, a character's draw (method +0xC of its
// table) has two calls round its body and weapon: 0x08860EC0 (its lights; a1 is
// the character) and 0x08860C54. He is the one the camera follows.
constexpr std::uint32_t kListCursor = 0x089CC120u, kDrawBegins = 0x08860EC0u, kDrawEnds = 0x08860C54u;
bool is_the_players(psprecomp::GuestMemory &m, std::uint32_t who) {
    return in_ram(who) && (who == followed_hunter(m) || who == m.load32(kHunterPointer));
}
bool g_mark_open = false;
void writes_mark(psprecomp::GuestMemory &m, std::uint32_t mark) {
    const std::uint32_t at = m.load32(kListCursor);   // (often in the mod's own memory: mhfu_draw_room.cpp)
    const bool can = at != 0u && (at & 3u) == 0u && m.contains(at, 4u);
    ++(can ? g_marked : g_not_marked);
    if (!can) return;
    m.store32(at, vcs::kGeDrawMark | mark);
    m.store32(kListCursor, at + 4u);
    g_mark_open = mark != 0u;
}
bool begins_character(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx, vcs::mod::HookPhase phase) {
    if (phase != vcs::mod::HookPhase::before || (!modern_controls_fade_in_way() && !hides_player())) return false;
    psprecomp::GuestMemory &m = runtime.memory();
    const std::uint32_t who = ctx.gpr[5], table = in_ram(who) ? m.load32(who) : 0u, draws = in_ram(table) ? m.load32(table + 0xCu) : 0u;
    static const bool log = std::getenv("PSPRECOMP_MHFU_CAMERA_LOG") != nullptr;
    static std::vector<std::uint32_t> seen;
    if (log && std::find(seen.begin(), seen.end(), table) == seen.end()) {
        seen.push_back(table);
        std::fprintf(stderr, "[camera] vblank %llu: a character 0x%08X of the class 0x%08X, drawn by 0x%08X%s\n", static_cast<unsigned long long>(g_vblank), who, table, draws, is_the_players(m, who) ? ", the player's" : "");
    }
    if (is_the_players(m, who)) writes_mark(m, hides_player() ? vcs::kGeDrawLeftOut : 1u);
    return false;
}
bool ends_character(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &, vcs::mod::HookPhase phase) {
    if (phase == vcs::mod::HookPhase::before && g_mark_open) writes_mark(runtime.memory(), 0u);
    return false;
}

void sends_list_hook(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    TurnedPicture sent;
    DrawnTurn d = turn_now();
    g_late_yaw = g_late_pitch = 0.0f;
    psprecomp::GuestMemory &m = runtime.memory();
    const std::uint32_t cameras = m.load32(kActiveCamera);
    if (g_fov_more > 0.0f && g_vblank - g_fov_at < 12u) d.wider = std::tan(g_fov_drawn * 0.5f) / std::tan((g_fov_drawn - g_fov_more) * 0.5f);
    if (in_ram(cameras) && g_vblank - g_last_update <= 4u) {
        // The camera this list was built with.
        float eye[3], look[3], at[3], f[3], length = 0.0f;
        for (std::uint32_t k = 0u; k < 3u; ++k) {
            eye[k] = load_float(m, cameras + 0xB40u + 4u * k);
            look[k] = load_float(m, cameras + 0xB50u + 4u * k);
            f[k] = look[k] - eye[k];
            length += f[k] * f[k];
        }
        length = std::sqrt(length);
        if (std::isfinite(length) && length > 1.0f) {
            for (float &v : f) v /= length;
            const std::uint32_t kind = m.load8(cameras + kDrawnCamera);
            const bool scene = static_cast<std::int8_t>(m.load8(cameras + kSceneCamera)) >= 0;
            if (late_allowed() && !scene && !turn_eased()) {
                // Drawn camera 2 is also the town's fixed and rail ones: not those.
                const std::uint32_t record = m.load32(cameras + kRecordInUse);
                if (g_orbit_on && kind == 2u && in_ram(record) && m.load8(record + kRecordKind) == 3u) {
                    g_late_yaw = kFreeYawSign * std::remainder(g_shown_yaw - g_orbit_given_yaw, 2.0f * kPi);
                    g_late_pitch = kFreePitchSign * (g_shown_pitch - g_orbit_given_pitch);
                } else if (g_lifts_eye && !g_orbit_on && kind == 0u) {
                    g_late_yaw = -kFreeYawSign * g_pending / kUnitsPerRadian;   // the tilt is the picture's own already
                }
                // What stands outside the view the list was built for is not in it. So
                // in a flick no more than this; the game's next picture has the rest.
                const float yaw = g_late_yaw, pitch = g_late_pitch;
                g_late_yaw = std::clamp(g_late_yaw, -kMostLateYaw, kMostLateYaw);
                g_late_pitch = std::clamp(g_late_pitch, -kMostLatePitch, kMostLatePitch);
                sent.known = (g_orbit_on && kind == 2u && in_ram(record) && m.load8(record + kRecordKind) == 3u) || (g_lifts_eye && !g_orbit_on && kind == 0u);
                sent.yaw = g_live_yaw - (yaw - g_late_yaw);
                sent.pitch = g_live_pitch - (pitch - g_late_pitch);
            }
            d.up[0] = 0.0f;
            d.up[1] = std::hypot(f[0], f[2]);
            d.up[2] = -f[1];
            d.pivot_z = d.yaw_pivot_z = -length;
            if (hunter_position(m, at)) {
                const float ahead = (at[0] - eye[0]) * f[0] + (at[2] - eye[2]) * f[2], flat = std::max(0.05f, f[0] * f[0] + f[2] * f[2]);
                d.yaw_pivot_z = -std::clamp(ahead / flat, 20.0f, length);
                if (hides_player()) {
                    const float to[3] = {at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]}, wide = std::max(1e-4f, d.up[1]);
                    d.hides = true;
                    d.feet[0] = (to[2] * f[0] - to[0] * f[2]) / wide;
                    d.feet[2] = -(to[0] * f[0] + to[1] * f[1] + to[2] * f[2]);
                    d.feet[1] = (to[1] - d.feet[2] * d.up[2]) / wide;   // (his height is up.feet)
                }
            }
            if (std::fabs(g_late_yaw) > 1.0e-4f || std::fabs(g_late_pitch) > 1.0e-4f) {
                d.on = true;
                d.yaw += g_late_yaw;
                d.pitch += g_late_pitch;
            }
            fade_for_picture(m, cameras, eye, f, scene, d);
        }
    }
    const int next = g_sent_at.load(std::memory_order_relaxed) == 0 ? 1 : 0;
    g_sent[next] = d;
    g_sent_at.store(next, std::memory_order_release);
    sent.turn = d;
    sent.late_yaw = g_late_yaw;
    sent.late_pitch = g_late_pitch;
    sent.given_yaw = g_orbit_given_yaw;
    sent.given_pitch = g_orbit_given_pitch;
    sent.count = g_sent_picture.count + 1u;
    g_sent_picture = sent;
    static const bool log = std::getenv("PSPRECOMP_MHFU_CAMERA_LOG") != nullptr;
    if (log && (g_late_yaw != 0.0f || g_late_pitch != 0.0f))
        std::fprintf(stderr, "[camera] vblank=%llu sent: turned on by %.4f, tilt %.4f, about %.0f of %.0f\n", static_cast<unsigned long long>(g_vblank), g_late_yaw, g_late_pitch, -d.yaw_pivot_z, -d.pivot_z);
    g_sends_list(runtime, ctx);
}

// The turn as a matrix in view space (column-major), and what takes a picture
// drawn with one to another.
std::array<float, 16> turn_matrix(const DrawnTurn &d) {
    std::array<float, 12> w{1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    turn_world(w, d);
    return {w[0], w[1], w[2], 0, w[3], w[4], w[5], 0, w[6], w[7], w[8], 0, w[9], w[10], w[11], 1};
}
std::array<float, 16> turn_from_to(const DrawnTurn &from, const DrawnTurn &to) {
    const std::array<float, 16> a = turn_matrix(from), b = turn_matrix(to);
    std::array<float, 16> back{}, out{};   // back: a undone (a rotation and a move)
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            back[c * 4 + r] = a[r * 4 + c];
            back[12 + r] -= a[r * 4 + c] * a[12 + c];
        }
    }
    back[15] = 1.0f;
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r)
            for (int k = 0; k < 4; ++k) out[c * 4 + r] += b[k * 4 + r] * back[c * 4 + k];
    return out;
}
// How far a mouse's pitch tilts the view, within its bounds.
float tilt_by(float pitch) {
    const float game = g_orbit_on ? g_orbit_elevation : g_game_elevation.load(std::memory_order_relaxed);
    const float low = lowest_elevation(), now = std::clamp(g_orbit_on ? g_free_pitch : g_hunt_pitch, low - game, kMaxElevation - game);
    return std::clamp(now + pitch, low - game, kMaxElevation - game) - now;
}
bool between_allowed() {
    static const int forced = [] { const char *e = std::getenv("PSPRECOMP_MHFU_BETWEEN"); return e == nullptr || *e == 0 ? -1 : *e == '0' ? 0 : *e == '2' ? 2 : 1; }();   // (2 is the check: also with a test's own views, nothing turns)
    if (!late_allowed() || !vcs::display_window_enabled() || (!test_views().empty() && forced != 2)) return false;
    return forced >= 0 ? forced >= 1 : modern_controls_smooth_camera() && vcs::host_frame_limiter_on();
}
// Called by the host right before it records a picture (the guest's thread).
bool picture_turn(bool between, std::array<float, 16> &out) {
    TurnedPicture &p = g_shown_picture;
    if (!between) {
        const std::uint64_t before = p.count;
        p = g_sent_picture;
        if (p.count == before) p.known = false;   // drawn without a send: not known how
        g_shown_at = g_vblank;
    }
    static const bool as_it_was = [] { const char *e = std::getenv("PSPRECOMP_MHFU_BETWEEN"); return e != nullptr && *e == '2'; }();
    if (as_it_was) {
        out = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        return between;
    }
    if (!p.known || !camera_wants_picture_between()) return false;
    float yaw = 0.0f, pitch = 0.0f;
    vcs::display_window_peek_look(yaw, pitch, modern_controls_mouse_speed());
    float more_yaw = static_cast<float>(g_live_yaw - p.yaw) - kFreeYawSign * yaw;
    float more_pitch = static_cast<float>(g_live_pitch - p.pitch) + (pitch != 0.0f ? kFreePitchSign * tilt_by(pitch) : 0.0f);
    if (!between) {   // half of what came since the game's last one
        static double was_yaw = 0.0, was_pitch = 0.0;
        const double now_yaw = p.yaw + more_yaw, now_pitch = p.pitch + more_pitch;
        g_step_yaw = std::clamp(static_cast<float>(now_yaw - was_yaw) * 0.5f, -kMostTurnedYaw * 0.5f, kMostTurnedYaw * 0.5f);
        g_step_pitch = std::clamp(static_cast<float>(now_pitch - was_pitch) * 0.5f, -kMostTurnedPitch * 0.5f, kMostTurnedPitch * 0.5f);
        was_yaw = now_yaw;
        was_pitch = now_pitch;
    }
    more_yaw = turn_held(p.late_yaw + more_yaw, p.late_yaw, g_step_yaw, kMostTurnedYaw, between) - p.late_yaw;
    more_pitch = turn_held(p.late_pitch + more_pitch, p.late_pitch, g_step_pitch, kMostTurnedPitch, between) - p.late_pitch;
    static const bool log = std::getenv("PSPRECOMP_MHFU_CAMERA_LOG") != nullptr;
    if (log && (p.yaw != 0.0 || more_yaw != 0.0f))
        std::fprintf(stderr, "[camera] vblank=%llu %s: turned on by %.4f, tilt %.4f; in all %.4f\n", static_cast<unsigned long long>(g_vblank), between ? "between" : "drawn on", more_yaw, more_pitch, p.yaw + more_yaw);
    if (std::fabs(more_yaw) < 1.0e-4f && std::fabs(more_pitch) < 1.0e-4f) return false;
    DrawnTurn to = p.turn;
    if (!to.on) to.yaw = to.pitch = 0.0f;
    to.on = true;
    to.yaw += more_yaw;
    to.pitch += more_pitch;
    out = turn_from_to(p.turn, to);
    p.turn = to;
    p.yaw += more_yaw;
    p.pitch += more_pitch;
    p.late_yaw += more_yaw;
    p.late_pitch += more_pitch;
    return true;
}

constexpr std::uint32_t kRecentre = 0x0888E494u;   // (parent): whether L asks for the view behind him, and does it
psprecomp::Runtime::RecompiledFunction g_recentre = nullptr;
bool g_waits_for_aim = false;
void recentre_hook(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    if (!g_waits_for_aim || !view_held()) {
        g_recentre(runtime, ctx);
        return;
    }
    ctx.gpr[2] = 0u;
    ctx.pc = ctx.gpr[31];
}

// The start of an aim. The hunter turns to where the camera looks over a few
// frames (the adapter's turn_aim), but the game swings the view behind his old
// heading at the press and then follows him round: away and back. The view
// waits for him instead. Each update, before the game's; `yaw` is the turn just
// given, `gap` that there were no updates for a while (a load).
constexpr std::uint32_t kCameraFollows = 0x089CBD04u;   // its +0xA84: the hunter the camera follows
void wait_for_aim(psprecomp::GuestMemory &m, std::uint32_t camera, std::int32_t yaw, bool gap) {
    static std::uint16_t view = 0u;   // as it was left before the press
    static bool was_held = false;
    static int updates = 0;
    bool &waiting = g_waits_for_aim;
    const bool held = modern_controls_aim_held();
    if (gap) {
        was_held = held;
        waiting = false;
    }
    if (held && !was_held) {
        waiting = modern_controls_ranged_drawn() && modern_controls_aim_to_view();
        updates = 0;
    }
    was_held = held;
    if (!held || !waiting) {
        waiting = false;
        view = m.load16(camera + kYawCurrent);
        return;
    }
    view = static_cast<std::uint16_t>(view + yaw);
    const std::uint32_t followed = m.load32(kCameraFollows);
    const std::uint32_t hunter = followed >= 0x08800000u && followed < 0x0A000000u ? m.load32(followed + 0xA84u) : 0u;
    constexpr int kLongest = 30;
    if (hunter < 0x08800000u || hunter >= 0x0A000000u || ++updates > kLongest) {
        waiting = false;
        return;
    }
    const auto off = static_cast<std::int16_t>((m.load16(hunter + 0x1F4u) ^ 0x8000u) - view);
    if (off > -1100 && off < 1100) waiting = false;   // he is there (turn_aim leaves up to 1000)
    m.store16(camera + kYawTarget, view);
    m.store16(camera + kYawCurrent, view);
    // Not following him yet: it begins when this count, taken down an update, is out (0x0888FBD4).
    m.store8(camera + kFollows, 0xFFu);
    m.store8(camera + kFollowsIn, 3u);
}

// The camera comes to him from another one's place (a rail, a fixed one): the
// view keeps the heading and the tilt it has on the screen.
void keep_heading(psprecomp::GuestMemory &m, std::uint32_t record) {
    const std::uint32_t block = m.aot_load32(kActiveCamera);
    const auto c = std::find_if(g_follow.begin(), g_follow.end(), [record](const FollowCamera &f) { return f.record == record; });
    if (!in_ram(block) || c == g_follow.end()) return;
    const float x = load_float(m, block + 0xB40u) - load_float(m, block + 0xB50u), y = load_float(m, block + 0xB44u) - load_float(m, block + 0xB54u),
                z = load_float(m, block + 0xB48u) - load_float(m, block + 0xB58u);
    if (!(std::hypot(x, z) > 1.0f)) return;
    const float more = kOrbitYawSign * (std::atan2(x, z) - std::atan2(c->original[0], c->original[2])), up = std::atan2(y, std::hypot(x, z)) - follow_elevation(*c);
    g_free_yaw = std::remainder(g_free_yaw + more, 2.0f * kPi);
    g_shown_yaw = std::remainder(g_shown_yaw + more, 2.0f * kPi);
    g_free_pitch += up;
    g_shown_pitch += up;
}
void camera_update_hook(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    const bool gap = g_vblank - g_last_update > 12u;
    g_last_update = g_vblank;
    restore_levels(runtime.memory());
    if (gap) {   // another area, or out of the scope
        g_sprint_back = 1.0f;
        g_lifted = 0.0f;
        g_comes_out = false;
        g_soft_walls.restart();
        g_hunt_walls = {};
    }
    const std::uint32_t camera = ctx.gpr[4] + kCameraFromParent;
    // The turn still to apply goes in over a few updates (an eased turn), all
    // at once without the ease or when little is left.
    const float share = turn_eased() && std::fabs(g_pending) > 24.0f ? g_pending * 0.35f : g_pending;
    const float whole = std::trunc(share);
    if (whole != 0.0f && camera >= 0x08800000u && camera < 0x0A000000u) {
        psprecomp::GuestMemory &m = runtime.memory();
        const auto step = static_cast<std::int32_t>(whole);
        m.aot_store16(camera + kYawTarget, static_cast<std::uint16_t>(m.aot_load16(camera + kYawTarget) + step));
        m.aot_store16(camera + kYawCurrent, static_cast<std::uint16_t>(m.aot_load16(camera + kYawCurrent) + step));
        g_pending -= whole;
    }
    if (float yaw = 0.0f; field_watch(yaw) && camera >= 0x08800000u && camera < 0x0A000000u) {   // a test's (mhfu_field.cpp)
        const auto units = static_cast<std::uint16_t>(static_cast<std::int32_t>(yaw * kUnitsPerRadian));
        runtime.memory().aot_store16(camera + kYawTarget, units);
        runtime.memory().aot_store16(camera + kYawCurrent, units);
    }
    {
        psprecomp::GuestMemory &m = runtime.memory();
        // A new camera (another stage, the house, the hall): the free
        // camera starts again from the game's view, as a hunt's does in a
        // new area.
        if (const std::uint32_t zone = m.aot_load32(kCameraZones); zone != g_zone_record) {
            if (g_own_view && follows(zone)) keep_heading(m, zone);
            else if (g_zone_record != 0u) g_free_yaw = g_free_pitch = g_shown_yaw = g_shown_pitch = 0.0f;
            g_zone_record = zone;
            g_trail_on = false;
            g_look_fix[0] = g_look_fix[2] = 0.0f;
            g_aim_have = false;
            g_aim_side = 0;
        }
        const bool found = g_orbit_wanted && orbit_allowed() && find_follow_cameras(m), own_stage = found && own_view_stage();
        if (!own_stage) g_own_view = false;
        else if (!g_own_view && (std::fabs(g_free_yaw) >= 0.01f || std::fabs(g_free_pitch) >= 0.01f || std::fabs(g_zoom_target - g_zoom_brought) >= 0.02f)) {
            g_own_view = true;
            g_soft_in = 20;
            g_trail_on = false;
            std::fprintf(stderr, "[camera] vblank %llu: the view is the player's now\n", static_cast<unsigned long long>(g_vblank));
        }
        // The Farm has places with a camera on a rail or a fixed one: there the
        // picture is turned until the camera has come to him (keeps_camera_hook).
        if (found && (!own_stage || follows(m.aot_load32(kCameraZones)))) {
            g_orbit_on = true;
            g_orbit_elevation = follow_elevation(*active_follow(m));
            // The camera's place trails the hunter's (smooth only).
            float trail[3] = {0.0f, 0.0f, 0.0f};
            float at[3];
            if (smooth_allowed() && !(own_stage && !g_own_view) && hunter_position(m, at)) {
                const float jump = std::hypot(at[0] - g_trail_at[0], at[2] - g_trail_at[2]);
                if (!g_trail_on || jump > kTrailJump || std::fabs(at[1] - g_trail_at[1]) > kTrailJump) std::memcpy(g_trail_at, at, sizeof at);
                g_trail_on = true;
                for (int k = 0; k < 3; ++k) trail[k] = g_trail_at[k] - at[k];
            } else {
                g_trail_on = false;
            }
            std::memcpy(g_trail_used, trail, sizeof trail);
            orbit_follow_cameras(m, smooth_allowed() ? g_shown_yaw : g_free_yaw, smooth_allowed() ? g_shown_pitch : g_free_pitch,
                                 g_zoom, trail);
            g_orbit_given_yaw = smooth_allowed() ? g_shown_yaw : g_free_yaw;
            g_orbit_given_pitch = smooth_allowed() ? g_shown_pitch : g_free_pitch;
        } else {
            if (g_orbit_on) restore_follow_cameras(m);
            g_orbit_on = false;
        }
    }
    const bool held = view_held() && !g_orbit_on && camera >= 0x08800000u && camera < 0x0A000000u;
    std::uint16_t target = 0u;
    if (held) {
        psprecomp::GuestMemory &m = runtime.memory();
        // Pulled in: the game then looks from his shoulders to the wanted place.
        // Without it, it looks from the last eye first, and at the end of a wall
        // one picture was drawn from behind it. (It takes this back itself where
        // nothing is in the way, 0x08887F18, and keeps the eye out of monsters.)
        const bool blocked = m.load8(camera + kBlocked) != 0u || m.load8(camera + kPulledIn) != 0u;
        m.store8(camera + kBlocked, 0u);
        m.store8(camera + kPulledIn, (blocked || soft_walls_allowed()) && !recentres_pulled_in(m) ? 1u : 0u);
        if (whole != 0.0f) m.store8(camera + kPlayerTurns, 8u);
        // Its following (kFollows) is an aim's only, and stays: the mouse turns the hunter then.
        wait_for_aim(m, camera, static_cast<std::int32_t>(whole), gap);
        target = m.load16(camera + kYawTarget);
        if (g_lifts_eye) scale_levels(m);
    }
    // It comes back at the first hook inside it, long before it is done.
    g_original(runtime, ctx);
    if (held) {
        psprecomp::GuestMemory &m = runtime.memory();
        static const bool diag = std::getenv("PSPRECOMP_INPUT_DIAG") != nullptr;
        const auto turned = static_cast<std::int16_t>(m.load16(camera + kYawTarget) - target);
        if (diag && turned != 0 && (m.load16(camera + kCameraButtons) & 0xA0u) == 0u && m.load8(camera + kRecentres) == 0u)
            std::fprintf(stderr, "[camera] vblank %llu: the game turned the view by %d\n", static_cast<unsigned long long>(g_vblank), turned);
    } else if (static const bool diag = std::getenv("PSPRECOMP_INPUT_DIAG") != nullptr; diag && !g_orbit_on && camera >= 0x08800000u && camera < 0x0A000000u && runtime.memory().load8(camera + kBlocked) != 0u)
        std::fprintf(stderr, "[camera] vblank %llu: the game turns the view back from a wall\n", static_cast<unsigned long long>(g_vblank));
    // The aim. The game's follow camera keeps its look heading until the
    // hunter is more than 6.4 degrees off it, and then drags it along (a dead
    // zone): the game never turns the eye, so it never shows there, but
    // turned by the orbit the look-at stopped at the zone's edge on the side
    // the turn came from: the hunter 51 units (about 80 pixels) to one side
    // for as long as the turn lasted, and swung 100 units across the picture
    // when the turn changed side (runs ct5a, ct7c, ct7d: a turn either way,
    // the look heading 6.4 degrees short of the hunter's). The heading is a
    // local of 0x08888B98, worked out each update from state not found; the
    // look-at written back to the camera block after the update changed
    // nothing (run ct6 the same as ct6a, frame for frame), and correcting the
    // look-at offset by what the game made lagged the zone when a turn
    // changed side (run ct8b: the hunter 44 units off, then back). So the
    // orbit leads the look point by the zone (orbit_follow_cameras), which
    // puts the game's heading on the hunter at each update (run ct9: four
    // turns, either way, the hunter within 12 units of the middle, the
    // trail's; 63 in ct9a), and what the game made is read back after each
    // update for what the lead leaves.
    // PSPRECOMP_MHFU_CAMERA_AIM=0 leaves the game's aim (the control).
    // What the lead leaves (another zone or camera): a quarter a step (a whole
    // one overshot each update, run ct8: the hunter shook 30 units).
    constexpr float gain = 0.25f;
    if (aim_allowed() && g_orbit_on) {
        psprecomp::GuestMemory &m = runtime.memory();
        const std::uint32_t block = m.aot_load32(kActiveCamera);
        const FollowCamera *c = active_follow(m);
        float at[3];
        if (c != nullptr && c->record == m.aot_load32(kCameraZones) && !(c->matrix_look && !g_own_view) && in_ram(block) && !glides(m, block) && hunter_position(m, at)) {
            for (int k = 0; k < 3; k += 2) {   // across the ground: the height is right
                const float want = at[k] + c->look_original[k] + g_trail_used[k];   // the hunter, as the game should aim
                const float got = load_float(m, block + kTarget + 4u * k);
                if (std::isfinite(got)) g_look_fix[k] = std::clamp(g_look_fix[k] + (want - got) * gain, -200.0f, 200.0f);
            }
        }
    } else {
        g_look_fix[0] = g_look_fix[2] = 0.0f;
    }
    // The hunter (the look-at target) and the game's own view height, for
    // the free camera.
    psprecomp::GuestMemory &m = runtime.memory();
    if (const std::uint32_t block = m.aot_load32(kActiveCamera); in_ram(block)) {
        const float tx = load_float(m, block + kTarget), ty = load_float(m, block + kTarget + 4u),
                    tz = load_float(m, block + kTarget + 8u);
        const float dx = load_float(m, block + kEye) - tx, dy = load_float(m, block + kEye + 4u) - ty,
                    dz = load_float(m, block + kEye + 8u) - tz;
        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (const float flat = std::sqrt(dx * dx + dz * dz); flat > 1.0f && distance > 1.0f) {
            g_game_elevation.store(std::atan2(dy, flat), std::memory_order_relaxed);
            // Camera axes as gluLookAt: forward f = (target - eye) / |...|,
            // side s = f x up / |...|, up' = s x f; camera-space rows s, up', -f.
            const float f[3] = {-dx / distance, -dy / distance, -dz / distance};
            float sx = -f[2], sz = f[0];  // f x (0,1,0) = (-f.z, 0, f.x)
            const float sl = std::sqrt(sx * sx + sz * sz);
            sx /= sl;
            sz /= sl;
            const float uy = sz * f[0] - sx * f[2];  // (s x f).y
            // The world's up (0,1,0) in camera space: (s.y, up'.y, -f.y).
            g_up_x.store(0.0f, std::memory_order_relaxed);
            g_up_y.store(uy, std::memory_order_relaxed);
            g_up_z.store(-f[1], std::memory_order_relaxed);
            g_pivot_z.store(-distance, std::memory_order_relaxed);
        }
    }
    // =1: each 60 vblanks; =N: each N.
    static const std::uint64_t log = [] {
        const char *e = std::getenv("PSPRECOMP_MHFU_CAMERA_LOG");
        const std::uint64_t n = e != nullptr ? std::strtoull(e, nullptr, 10) : 0u;
        return e == nullptr ? 0u : n > 1u ? n : 60u;
    }();
    static std::uint64_t logged = 0u;
    if (log != 0u && g_vblank / log != logged && (logged = g_vblank / log, true) && camera >= 0x08800000u && camera < 0x0A000000u) {
        std::fprintf(stderr, "[camera] vblank=%llu obj=0x%08X yaw target %u current %u; free yaw %.2f pitch %.2f tilt %.2f\n",
                     static_cast<unsigned long long>(g_vblank), ctx.gpr[4], m.aot_load16(camera + kYawTarget),
                     m.aot_load16(camera + kYawCurrent), g_free_yaw, g_free_pitch, g_hunt_pitch);
        // What is drawn (of the update before): the yaw above says nothing about it.
        if (const std::uint32_t c = m.load32(kActiveCamera); in_ram(c)) {
            const float x = load_float(m, c + 0xB40u), y = load_float(m, c + 0xB44u), z = load_float(m, c + 0xB48u);
            const float dx = x - load_float(m, c + 0xB50u), dz = z - load_float(m, c + 0xB58u);
            const std::uint32_t record = m.load32(c + kRecordInUse), hunter = followed_hunter(m);
            std::fprintf(stderr, "[camera] vblank=%llu drawn: camera %u, record 0x%08X kind %u, eye (%.0f, %.0f, %.0f), heading %u, reach %.0f, fov %.1f\n",
                         static_cast<unsigned long long>(g_vblank), m.load8(c + kDrawnCamera), record,
                         in_ram(record) ? m.load8(record + kRecordKind) : 255u, x, y, z,
                         static_cast<unsigned>(static_cast<std::uint16_t>(static_cast<std::int32_t>(std::atan2(dx, dz) * kUnitsPerRadian))),
                         std::hypot(dx, dz), load_float(m, c + 0x0Cu) * 57.29578f);
            std::fprintf(stderr, "[camera] vblank=%llu stands: distance %.3f, sprint %.3f, level %u, high %.0f; his state %u %02X\n", static_cast<unsigned long long>(g_vblank),
                         g_lifts_eye ? hunt_distance() : 1.0f, g_sprint_back, m.load8(c + 0x14u), y - load_float(m, c + 0xB54u),
                         hunter != 0u ? m.load8(hunter + 0x298u) : 255u, hunter != 0u ? m.load8(hunter + 0x299u) : 255u);
        }
    }
}

}  // namespace

void install_mouse_camera(psprecomp::Runtime &runtime) {
    if (const char *off = std::getenv("PSPRECOMP_MHFU_MOUSE_CAMERA"); off != nullptr && *off == '0') return;
    g_runtime = &runtime;
    g_original = runtime.function_at(kCameraUpdate);
    if (g_original == nullptr) {
        std::fprintf(stderr, "[mhfu] camera update 0x%08X not found; no mouse camera\n", kCameraUpdate);
        return;
    }
    runtime.register_function(kCameraUpdate, &camera_update_hook, "mhfu_camera_update_hook");
    // Callers in the same generated unit must leave it to reach the hook.
    runtime.set_guest_hook(kCameraUpdate, true);
    g_pulls_in = runtime.function_at(kPullsIn);
    if (g_pulls_in != nullptr) {
        runtime.register_function(kPullsIn, &pulls_in_hook, "mhfu_camera_pulls_in_hook");
        runtime.set_guest_hook(kPullsIn, true);
    }
    g_eye_copied = runtime.function_at(kEyeCopied);
    if (g_eye_copied != nullptr) {
        runtime.register_function(kEyeCopied, &eye_copied_hook, "mhfu_camera_eye_hook");
        runtime.set_guest_hook(kEyeCopied, true);
    }
    g_keeps_camera = runtime.function_at(kKeepsCamera);
    if (g_keeps_camera != nullptr) {
        runtime.register_function(kKeepsCamera, &keeps_camera_hook, "mhfu_camera_keeps_hook");
        runtime.set_guest_hook(kKeepsCamera, true);
    }
    g_picks_camera = runtime.function_at(kPicksCamera);
    if (g_picks_camera != nullptr) {
        runtime.register_function(kPicksCamera, &picks_camera_hook, "mhfu_camera_picks_hook");
        runtime.set_guest_hook(kPicksCamera, true);
    }
    g_builds_view = runtime.function_at(kBuildsView);
    g_projection = runtime.function_at(kProjection);
    if (g_builds_view != nullptr && g_projection != nullptr) {
        runtime.register_function(kBuildsView, &builds_view_hook, "mhfu_camera_view_hook");
        runtime.set_guest_hook(kBuildsView, true);
        runtime.register_function(kProjection, &projection_hook, "mhfu_camera_projection_hook");
        runtime.set_guest_hook(kProjection, true);
    }
    g_sends_list = runtime.function_at(kSendsList);
    if (g_sends_list != nullptr) {
        runtime.register_function(kSendsList, &sends_list_hook, "mhfu_camera_sends_hook");
        runtime.set_guest_hook(kSendsList, true);
    }
    g_recentre = runtime.function_at(kRecentre);
    if (g_recentre != nullptr) {
        runtime.register_function(kRecentre, &recentre_hook, "mhfu_camera_recentre_hook");
        runtime.set_guest_hook(kRecentre, true);
    }
    if (!test_views().empty()) {
        g_is_seen = runtime.function_at(kIsSeen);
        g_is_ahead = runtime.function_at(kIsAhead);
        g_queues = runtime.function_at(kQueues);
        if (g_is_seen != nullptr && g_is_ahead != nullptr && g_queues != nullptr) {
            runtime.register_function(kIsSeen, &seen_hook, "mhfu_camera_seen_hook");
            runtime.set_guest_hook(kIsSeen, true);
            runtime.register_function(kIsAhead, &ahead_hook, "mhfu_camera_ahead_hook");
            runtime.set_guest_hook(kIsAhead, true);
            runtime.register_function(kQueues, &queue_hook, "mhfu_camera_queues_hook");
            runtime.set_guest_hook(kQueues, true);
        }
    }
    vcs::ge_set_world_adjust(&adjust_world);
    if (runtime.function_at(kDrawBegins) != nullptr && runtime.function_at(kDrawEnds) != nullptr) {
        vcs::mod::install_mod_hooks(runtime);
        vcs::mod::set_native_hook(runtime, kDrawBegins, &begins_character);
        vcs::mod::set_native_hook(runtime, kDrawEnds, &ends_character);
    }
    vcs::ge_gpu_backend_set_picture_fade(&picture_fade);
    // Point-and-click menus that mhfu_menu_mouse.cpp does not know: the shared
    // navigator finds the green bar and
    // steps the D-pad to the item under the pointer (click = also confirm).
    vcs::host_set_menu_highlight(&menu_highlight, &menu_answer);
}

void mouse_camera_vblank() {
    if (g_original == nullptr || g_runtime == nullptr) return;
    ++g_vblank;
    test_view_vblank(g_runtime->memory());
    if (const bool between = between_allowed(); between != g_between_on) {
        g_between_on = between;
        vcs::ge_gpu_backend_set_picture_turn(between ? &picture_turn : nullptr);
    }
    // On while the game's camera is running (hunts; the village too).
    const bool active = g_vblank - g_last_update < 10u;
    // With the modern controls the mouse is grabbed in the field and always
    // turns the camera (right click guards); without them, right-drag turns it.
    vcs::display_window_set_mouse_look(active && !modern_controls_enabled());
    float yaw = 0.0f, pitch = 0.0f;
    vcs::display_window_take_look(yaw, pitch, modern_controls_mouse_speed());
    // PSPRECOMP_LOOK_FILE=<path>: "yaw pitch [until [from]]" radians added
    // every vblank (as in Coded Arms), for testing without a real mouse; with
    // "until", only up to that vblank, and with "from", only from that one.
    // Re-read every 6 vblanks.
    static const char *look_file = std::getenv("PSPRECOMP_LOOK_FILE");
    if (look_file != nullptr) {
        // One such line per segment.
        struct LookLine { float yaw = 0.0f, pitch = 0.0f; std::uint64_t until = 0u, from = 0u; };
        static std::vector<LookLine> lines;
        if (g_vblank % 6u == 0u) {
            std::ifstream file(look_file);
            lines.clear();
            for (std::string text; std::getline(file, text);) {
                LookLine l;
                std::istringstream in(text);
                if (in >> l.yaw >> l.pitch) {
                    in >> l.until >> l.from;
                    lines.push_back(l);
                }
            }
        }
        for (const LookLine &l : lines)
            if ((l.until == 0u || g_vblank <= l.until) && g_vblank >= l.from) {
                yaw += l.yaw;
                pitch += l.pitch;
            }
    }
    // The village editor drags pieces with the mouse while a button is held.
    g_editor_has_mouse = stage_edit_take_mouse(yaw, pitch);
    if (g_editor_has_mouse) yaw = pitch = 0.0f;
    // On a hunt the game's own camera turns; elsewhere (village, halls) the
    // free camera above.
    const bool hunt = std::strstr(resident_overlay(0), "game_task") != nullptr;
    // The village camera never turns (it keeps one heading and slides with
    // the hunter; turning its yaw, as on a hunt, changes nothing drawn: runs
    // vcal_0 / vcal_a, vt_ctl / vt_m1 / vt_m2), so off a hunt the picture is
    // turned and the stick re-aimed (W follows the view: runs dir_0 / dir_p /
    // dir_n / dir_run, by the hunter's world position).
    const bool free_camera = active && !hunt && modern_controls_enabled();
    // Off a hunt the stage's follow cameras are turned instead where it has
    // them (the camera update hook does it, and says whether it could).
    g_orbit_wanted = free_camera;
    const bool orbit = free_camera && g_orbit_on;
    // On hunts the game turns the camera, and the picture is only tilted
    // (smooth up/down instead of the game's fixed heights).
    const bool hunt_tilt = active && hunt && modern_controls_enabled();
    g_lifts_eye = hunt;
    g_view_on.store((free_camera && !orbit) || hunt_tilt, std::memory_order_relaxed);
    // A menu or dialogue over the field frees the pointer; the view stays.
    const bool menu = modern_controls_menu_open();
    // One line per change, so a play log shows which camera was in charge.
    {
        static int last = -1;
        const int now = (active ? 1 : 0) | (hunt ? 2 : 0) | (free_camera ? 4 : 0) | (menu ? 8 : 0) | (orbit ? 16 : 0);
        if (now != last) {
            last = now;
            std::fprintf(stderr, "[camera] vblank %llu: %s%s%s%s\n", static_cast<unsigned long long>(g_vblank),
                         active ? "field" : "no field", hunt ? ", hunt" : "",
                         orbit ? ", village orbit" : free_camera ? ", free camera" : "", menu ? ", menu open" : "");
        }
    }
    // With the modern layout no mouse Y goes to the game's tilt steps.
    modern_controls_vblank(active, hunt && !menu && !hunt_tilt ? pitch : 0.0f);
    // The mouse on menus (modern layout only: the PSP layout never frees the
    // pointer for menus, so a click in the field would read as one).
    vcs::host_run_click_navigator(!modern_controls_enabled() || (active && !menu));
    // With the orbit the game steers the stick by its own (turned) view.
    modern_controls_set_view_turn(free_camera && !orbit ? (smooth_allowed() ? g_shown_yaw : g_free_yaw) : 0.0f);
    // The wheel zooms where the orbit is on (no item bar in the village, the
    // house or the hall); elsewhere it stays the item bar's.
    const int notches = modern_controls_take_wheel();
    modern_controls_set_wheel_zoom(orbit && !menu);
    {
        static const float start = [] {
            const char *e = std::getenv("PSPRECOMP_MHFU_CAMERA_ZOOM");
            return e != nullptr && *e != 0 ? std::clamp(static_cast<float>(std::atof(e)), kZoomMin, kZoomMax) : 1.0f;
        }();
        static bool started = false;
        if (!started) { g_zoom = g_zoom_target = start; started = true; }
        if (orbit && notches != 0) {
            g_zoom_target = std::clamp(g_zoom_target * std::pow(kZoomStep, static_cast<float>(notches)), kZoomMin, kZoomMax);
            std::fprintf(stderr, "[camera] vblank %llu: zoom %.2f\n", static_cast<unsigned long long>(g_vblank), g_zoom_target);
        }
        g_zoom += (g_zoom_target - g_zoom) * (smooth_allowed() ? kZoomEase : 1.0f);
    }
    // On a hunt with the zoom's key held. Kept from area to area and quest to
    // quest while the game runs; it starts from the ini's.
    {
        static bool started = false;
        if (!started) { g_hunt_zoom = g_hunt_zoom_target = modern_controls_camera_distance(); started = true; }
        if (hunt && active && !menu && notches != 0) {
            g_hunt_zoom_target = std::clamp(g_hunt_zoom_target * std::pow(kZoomStep, static_cast<float>(notches)), kNearestHunt, kFarthestHunt);
            std::fprintf(stderr, "[camera] vblank %llu: hunt distance %.2f\n", static_cast<unsigned long long>(g_vblank), g_hunt_zoom_target);
        }
        g_hunt_zoom += (g_hunt_zoom_target - g_hunt_zoom) * (smooth_allowed() ? kZoomEase : 1.0f);
        const bool back = hunt && active && modern_controls_camera_sprint() && sprints(g_runtime->memory());
        g_sprint_back += ((back ? kSprintBack : 1.0f) - g_sprint_back) * (back ? 0.04f : 0.03f);
        if (!back && g_sprint_back < 1.0005f) g_sprint_back = 1.0f;
    }
    // The camera's place closes on the hunter's (the hook applies it).
    {
        float at[3];
        psprecomp::GuestMemory &mem = g_runtime->memory();
        const bool known = hunter_position(mem, at);
        if (known && g_trail_on) for (int k = 0; k < 3; ++k) g_trail_at[k] += (at[k] - g_trail_at[k]) * kTrailEase;
        // The swing in behind a running hunter: after a moment without the
        // mouse, the turn closes on the one that puts the eye behind the way
        // the hunter runs, gently, and only while that is roughly ahead.
        if (known && g_hunter_known && orbit && follow_allowed() && !(own_view_stage() && !g_own_view) && modern_controls_camera_swing() && !menu && g_mouse_still > kFollowAfter) {
            const float vx = at[0] - g_hunter_at[0], vz = at[2] - g_hunter_at[2], speed = std::hypot(vx, vz);
            if (const FollowCamera *c = active_follow(mem); c != nullptr && speed > 0.8f && speed < 40.0f) {
                const float base = std::atan2(c->original[0], c->original[2]);
                const float behind = std::atan2(vx, vz) + kPi;
                const float want = kOrbitYawSign * (behind - base);
                const float gap = std::remainder(want - g_free_yaw, 2.0f * kPi);
                if (std::fabs(gap) < kFollowWithin) {
                    const float ramp = std::min(1.0f, static_cast<float>(g_mouse_still - kFollowAfter) / 60.0f);
                    // Less the more the run is across the view: none for a
                    // sidestep (it would turn the sidestep, and the hunter
                    // would run round in a circle; run cs1, D held).
                    const float across = std::max(0.0f, std::cos(gap));
                    const float rate = kFollowRate * ramp * across * std::min(1.0f, std::fabs(gap) / 0.5f);
                    g_free_yaw = std::remainder(g_free_yaw + std::clamp(gap, -rate, rate), 2.0f * kPi);
                }
            }
        }
        if (known) std::memcpy(g_hunter_at, at, sizeof at);
        g_hunter_known = known;
    }
    if (!active || menu) {
        g_pending = 0.0f;
        g_mouse_still = 0u;
        return;
    }
    g_mouse_still = std::fabs(yaw) + std::fabs(pitch) > 1e-5f ? 0u : g_mouse_still + 1u;
    // For tests: how far the view still is from where the mouse left it, once
    // the game has had a frame of its own to take the last of it.
    static const bool diag = std::getenv("PSPRECOMP_INPUT_DIAG") != nullptr;
    if (diag && g_mouse_still >= 3u) {
        const float behind = free_camera ? std::fabs(std::remainder(g_free_yaw - g_shown_yaw, 2.0f * kPi)) + std::fabs(g_free_pitch - g_shown_pitch)
                                         : std::fabs(g_pending) / kUnitsPerRadian;
        if (behind > 0.01f)
            std::fprintf(stderr, "[camera] vblank %llu: the view is %.3f behind the mouse\n", static_cast<unsigned long long>(g_vblank), behind);
        else if (g_mouse_still == 3u)
            std::fprintf(stderr, "[camera] vblank %llu: the view is with the mouse\n", static_cast<unsigned long long>(g_vblank));
    }
    if (free_camera) {
        // The same senses as the hunt camera: the view follows the mouse, and
        // moving the mouse down raises the camera.
        // take_look's yaw rises as the mouse moves left; a falling free yaw
        // turns the view left (run free_cam14).
        g_free_yaw = std::remainder(g_free_yaw - yaw, 2.0f * kPi);
        // The shown turn and tilt ease after the mouse's (a heavier, smoother
        // camera); without the ease they are the mouse's at once.
        const auto ease = [&] {
            const float k = turn_eased() ? kTurnEase : 1.0f;
            g_shown_yaw = std::remainder(g_shown_yaw + std::remainder(g_free_yaw - g_shown_yaw, 2.0f * kPi) * k, 2.0f * kPi);
            g_shown_pitch += (g_free_pitch - g_shown_pitch) * k;
        };
        if (orbit) {
            // The tilt as a change of the main follow camera's own height.
            const float game = g_orbit_elevation;
            g_live_yaw -= kFreeYawSign * yaw;
            if (pitch != 0.0f) g_live_pitch += kFreePitchSign * tilt_by(pitch);
            g_free_pitch = std::clamp(g_free_pitch + pitch, kMinElevation - game, kMaxElevation - game);
            ease();
            return;
        }
        const float game = g_game_elevation.load(std::memory_order_relaxed);
        g_free_pitch = std::clamp(g_free_pitch + pitch, kMinElevation - game, kMaxElevation - game);
        ease();
        g_view_yaw.store(kFreeYawSign * g_shown_yaw, std::memory_order_relaxed);
        g_view_pitch.store(kFreePitchSign * g_shown_pitch, std::memory_order_relaxed);
        modern_controls_set_view_turn(g_shown_yaw);
        return;
    }
    // take_look's yaw rises as the mouse moves left, and a rising MHFU yaw
    // turns the view left (checked in run mlook2), so the view follows the
    // mouse.
    // Aiming a bow or bowgun: the mouse turns the aim (the adapter)
    // and the camera holds; the tilt eases back to level so the game's flat
    // crosshair stays over what it aims at.
    const bool aiming = modern_controls_aiming();
    if (aiming) modern_controls_add_aim(yaw, pitch);
    if (!aiming) {
        g_pending += yaw * kUnitsPerRadian;
        g_live_yaw -= kFreeYawSign * yaw;
        if (hunt_tilt && pitch != 0.0f) g_live_pitch += kFreePitchSign * tilt_by(pitch);
    }
    if (hunt_tilt) {
        // Only the mouse changes the tilt. Where the game's own view is steeper
        // (the eye over him at a wall) what is shown is held in bounds, and the
        // tilt is back as it was when the wall is behind.
        const float game = g_game_elevation.load(std::memory_order_relaxed);
        const auto in_bounds = [&](float tilt) { return std::clamp(tilt, lowest_elevation() - game, kMaxElevation - game); };
        if (!aiming && pitch != 0.0f) g_hunt_pitch = in_bounds(in_bounds(g_hunt_pitch) + pitch);
        const float tilt = in_bounds(g_hunt_pitch);
        static float shown = 0.0f, level = 0.0f;   // level: how far an aim has it off the mouse's tilt; eases in and out
        level += ((aiming ? -tilt : 0.0f) - level) * 0.2f;
        if (turn_eased()) {
            shown += ((aiming ? 0.0f : tilt) - shown) * 0.2f;
            level = shown - tilt;
        } else shown = tilt + level;
        g_view_yaw.store(0.0f, std::memory_order_relaxed);
        g_view_pitch.store(kFreePitchSign * shown, std::memory_order_relaxed);
    }
    // Vertical: MHFU's camera tilts only between fixed presets (D-pad up and
    // down); the modern controls turn mouse Y into those steps.
}

bool camera_test_view(float eye[3], float *target) {
    if (test_views().empty()) return false;
    const std::lock_guard<std::mutex> hold(g_test_lock);
    if (g_test_on) std::copy_n(g_test_own.eye, 3, eye);
    if (g_test_on && target != nullptr) for (int k = 0; k < 3; ++k) target[k] = g_test_own.eye[k] - g_test_own.a[2][k] * 1000.0f;
    return g_test_on;
}

TownView town_view(const float eye[3]) {
    if (float test[3]; camera_test_view(test)) return TownView::Turned;
    if (g_runtime == nullptr || !g_orbit_on) return TownView::Other;
    psprecomp::GuestMemory &m = g_runtime->memory();
    const FollowCamera *c = active_follow(m);
    float at[3];
    if (c == nullptr || !hunter_position(m, at)) return TownView::Other;
    float off = 0.0f;
    for (int k = 0; k < 3; ++k) off += (at[k] + c->written[k] - eye[k]) * (at[k] + c->written[k] - eye[k]);
    if (off >= 150.0f * 150.0f) return TownView::Other;
    const bool turned = std::fabs(g_shown_yaw) >= 0.01f || std::fabs(g_shown_pitch) >= 0.01f || std::fabs(g_zoom - 1.0f) >= 0.02f;
    return turned ? TownView::Turned : TownView::Game;
}

// The camera read there is the one before the list's: as far behind it again as
// the list's is behind the send. Drawing it adds as much once more, and a bit.
float camera_late_turn() {
    const float late = std::fabs(g_late_yaw);
    return late + (g_between_on ? std::min(kMostTurnedYaw, 2.3f * late) : late);
}

bool camera_wants_picture_between() {
    return g_between_on && !g_editor_has_mouse && g_vblank - g_last_update <= 6u && !modern_controls_menu_open() && !modern_controls_aiming() && !turn_eased();
}

bool camera_to_picture(const psprecomp::GuestMemory &m, float x, float y, float z, float &px, float &py) {
    const std::uint32_t block = m.load32(0x089CBD04u);   // the active camera
    if (!in_ram(block)) return false;
    const auto f = [&](std::uint32_t at) { return std::bit_cast<float>(m.load32(block + at)); };
    const float eye[3] = {f(0x20u), f(0x24u), f(0x28u)}, to[3] = {f(0x30u), f(0x34u), f(0x38u)}, fov = f(0x0Cu);   // the whole angle, up and down, in radians (+0 is another, in degrees)
    float back[3] = {eye[0] - to[0], eye[1] - to[1], eye[2] - to[2]};
    const float l = std::sqrt(back[0] * back[0] + back[1] * back[1] + back[2] * back[2]);
    if (!(l > 1.0f) || !(fov > 0.05f && fov < 3.0f)) return false;
    for (float &v : back) v /= l;
    const float flat = std::max(1e-4f, std::hypot(back[0], back[2]));
    const float right[3] = {back[2] / flat, 0.0f, -back[0] / flat};
    const float up[3] = {back[1] * right[2] - back[2] * right[1], back[2] * right[0] - back[0] * right[2], back[0] * right[1] - back[1] * right[0]};
    std::array<float, 12> w{};
    const float d[3] = {x - eye[0], y - eye[1], z - eye[2]};
    for (int c = 0; c < 3; ++c) {
        w[static_cast<std::size_t>(c * 3)] = right[c];
        w[static_cast<std::size_t>(c * 3 + 1)] = up[c];
        w[static_cast<std::size_t>(c * 3 + 2)] = back[c];
        w[9] += right[c] * d[c];
        w[10] += up[c] * d[c];
        w[11] += back[c] * d[c];
    }
    if (!test_views().empty()) adjust_for_test(w);
    // The block's camera took the mouse just after the picture now going on the
    // screen was sent, so it has that picture's late turn in it already. With
    // pictures between, that picture is turned on to where the mouse is now.
    DrawnTurn turn = turn_now();
    if (g_between_on && g_orbit_on && camera_wants_picture_between()) {
        turn.on = true;
        // As picture_turn will have it, less what the block's camera has by now.
        const bool between = g_vblank == g_shown_at + 1u;
        const TurnedPicture &p = between ? g_shown_picture : g_sent_picture;
        turn.yaw = kFreeYawSign * std::remainder(g_shown_yaw - g_orbit_given_yaw, 2.0f * kPi);
        turn.pitch = kFreePitchSign * (g_shown_pitch - g_orbit_given_pitch);
        if (p.known) {
            const float late_yaw = p.late_yaw + static_cast<float>(g_live_yaw - p.yaw), late_pitch = p.late_pitch + static_cast<float>(g_live_pitch - p.pitch);
            turn.yaw = turn_held(late_yaw, p.late_yaw, g_step_yaw, kMostTurnedYaw, between) - kFreeYawSign * std::remainder(g_orbit_given_yaw - p.given_yaw, 2.0f * kPi);
            turn.pitch = turn_held(late_pitch, p.late_pitch, g_step_pitch, kMostTurnedPitch, between) - kFreePitchSign * (g_orbit_given_pitch - p.given_pitch);
        }
        turn.up[0] = 0.0f;
        turn.up[1] = flat;
        turn.up[2] = back[1];
        turn.pivot_z = turn.yaw_pivot_z = -l;
        if (float at[3]; hunter_position(const_cast<psprecomp::GuestMemory &>(m), at)) {
            const float ahead = -(at[0] - eye[0]) * back[0] - (at[2] - eye[2]) * back[2];
            turn.yaw_pivot_z = -std::clamp(ahead / std::max(0.05f, flat * flat), 20.0f, l);
        }
    }
    turn_world(w, turn);
    if (w[11] > -10.0f) return false;
    const float scale = 136.0f / std::tan(fov * 0.5f);   // checked against the picture's matrix in the village: 245.7
    px = 240.0f + w[9] / -w[11] * scale * 1.0073f;
    py = 136.0f - w[10] / -w[11] * scale;
    return true;
}

}  // namespace mhfu
