#pragma once
// The game adapter: everything the shared host, the test harness and the mod
// SDK may know about the game being run. Each profile implements one
// (profiles/<game>/host/<game>_adapter.cpp) and returns it from
// profile_game_adapter(), which main() calls before the runtime starts.
//
// Rules (docs/FRAMEWORK.md):
//  * Shared code never reads a fixed game address; it asks the adapter.
//  * A query a game cannot answer returns false (and its capability bit is
//    clear), so features degrade instead of reading the wrong memory.
//  * Positions here are in the game's own units; the SDK converts with
//    world().units_per_metre (docs/STANDARDS.md).
//  * The "Queries" section uses no PSP types, so a PS3 or native PC adapter
//    implements the same functions. Only "PSP lifecycle" is platform-specific.

#include <cstdint>
#include <string>
#include <vector>

struct lua_State;

namespace psprecomp {
class Runtime;
struct AllegrexContext;
class GuestMemory;
} // namespace psprecomp

namespace host {

// Bumped when a query or hook is added or its meaning changes; mods can ask
// for a minimum through game.sdk_version().
constexpr int kGameAdapterVersion = 9;  // 2: actors(); 3: collision_mesh(); 4: gather_points(), landmarks(); 5: movement_limits(); 6: Actor::area; 7: aim_at(), player_weapon(); 8: slain_count(); 9: wants_picture_between()

// What a game can answer. Mods check game.has("<name>") (docs/STANDARDS.md §5).
enum Capability : std::uint32_t {
    kCapPlayer = 1u << 0,    // player position and yaw
    kCapCamera = 1u << 1,    // camera eye / target / fov
    kCapTeleport = 1u << 2,  // set player position
    kCapHealth = 1u << 3,    // read / set player health
    kCapDamage = 1u << 4,    // damage events
    kCapActors = 1u << 5,    // the game's own characters
    kCapArea = 1u << 6,      // level / area id
    kCapGameplay = 1u << 7,  // whether the player is in control
    kCapCollision = 1u << 8, // ground / ray queries against the game world
    kCapPause = 1u << 9,     // freeze / step the simulation
    kCapWorldMesh = 1u << 10, // the current area's collision triangles (navigation)
    kCapGather = 1u << 11,    // gather points (plants, mining, bugs) in the current area
    kCapLandmarks = 1u << 12, // area exits and the game's marked spots (beds, boxes, fishing)
    kCapAim = 1u << 13,       // point the player's drawn ranged weapon at a spot (test bots, NPC brains)
    kCapSlainCount = 1u << 14, // the game's own count of monsters slain this quest, by kind
};
const char *capability_name(Capability capability);
// "player" -> kCapPlayer; 0 if unknown.
std::uint32_t capability_from_name(const std::string &name);

struct Vec3 {
    float x{}, y{}, z{};
};

// One of the game's own characters (kCapActors): monsters, NPCs.
struct Actor {
    std::uint32_t id{};    // stable while the actor lives (e.g. its guest address)
    std::int32_t kind{};   // the game's own type number
    Vec3 position;
    float hp{};            // <= 0: dead
    std::int32_t carves_left{-1};  // for games with carving; -1 = not known
    std::int32_t area{-1};         // the area it is in (area_id() numbering); -1 = not known
};

// One triangle of the game's static collision (kCapWorldMesh), y up.
struct CollisionTriangle {
    enum class Kind : std::uint8_t {
        Solid,  // ground and walls
        Water,  // a water surface: ground below it is not walkable
        Bounds, // scenery past the playable ground: never floor; steep parts block
        Climbable, // a wall the player climbs (ivy, vines): links its foot to its top
        Obstacle,  // a wall that blocks only if its connected group is compact
                   // (a rock or pillar, not a cliff line; Settings::obstacle_max_extent)
    };
    Vec3 v[3];
    Vec3 normal;              // unit; normal.y near 1 is floor
    std::uint32_t flags{};    // the game's own surface flags
    Kind kind{Kind::Solid};
};

// A place the player gathers from (kCapGather): stand within `radius` of
// `position` and press the game's gather button (for points worked with a
// tool, such as mining or bug catching, some games use the tool's button).
struct GatherPoint {
    enum class Kind : std::uint8_t { Plant, Mining, Bug, Other };
    Vec3 position;
    float radius{};
    Kind kind{Kind::Other};
    std::uint32_t id{};  // the game's own
    std::int32_t uses_left{-1};  // -1 = not known
    std::uint32_t type{};  // the game's own type number, for logs
};

// A place the game marks in the current area (kCapLandmarks). An exit
// changes area when the player walks into it (within `radius`); `to_area`
// is the game's id of the area it leads to and `arrival` where the player
// appears there. Spots are things to stand at and use (a bed, a box).
struct Landmark {
    enum class Kind : std::uint8_t { Exit, Spot };
    Kind kind{Kind::Spot};
    Vec3 position;
    float radius{};
    std::int32_t to_area{-1};      // exits
    Vec3 arrival;                  // exits
    std::uint32_t game_type{};     // spots: the game's own type number
    float facing{};                // spots: which way one is turned there, radians (0 is +z, a quarter +x)
};

struct CameraState {
    Vec3 eye, target;
    float fov_y_degrees{};
};

// The game's world conventions (docs/STANDARDS.md §1), measured, not guessed.
struct WorldConventions {
    float units_per_metre{1.0f};  // 0 = not measured yet
    bool y_up{true};
    bool right_handed{true};
    const char *measured_from{""};
};

// A range of guest addresses [begin, end).
struct AddressRange {
    std::uint64_t begin{}, end{};
    bool contains(std::uint64_t address) const { return address >= begin && address < end; }
};

class GameAdapter {
public:
    virtual ~GameAdapter() = default;

    // ---- Identity ------------------------------------------------------
    virtual const char *id() const = 0;        // "codedarms", "mhfu": profile folder name
    virtual const char *title() const = 0;     // "Coded Arms"
    virtual const char *exe_name() const = 0;  // "CodedArmsNative": window class, ini, crash file
    // Files that must exist under the game root (relative paths), checked at
    // start so a wrong folder gives a clear message.
    virtual std::vector<std::string> required_game_files() const { return {}; }
    virtual WorldConventions world() const { return {}; }
    // Where guest code may be: calls from scripts and symbol lookups are
    // refused outside it. Includes overlay regions.
    virtual AddressRange code_range() const = 0;
    // Where mod hooks may be installed: code that stays registered for the
    // whole run. Games with overlays must leave the overlay regions out (an
    // overlay swap replaces the registrations, and a hook there would vanish
    // silently; docs/DECISIONS.md 2026-12-09).
    virtual AddressRange hook_range() const { return code_range(); }
    // Folder (in the source tree) with re/, lua/, mods/ for this game, set by
    // the profile's CMake as a define; "" when not built from source.
    virtual const char *profile_source_dir() const { return ""; }

    // ---- Queries (platform-neutral) --------------------------------------
    virtual std::uint32_t capabilities() const { return 0u; }
    bool has(Capability capability) const { return (capabilities() & capability) != 0u; }
    virtual bool player_position(Vec3 &) const { return false; }
    virtual bool player_yaw(float &) const { return false; }  // radians, game convention
    virtual bool camera(CameraState &) const { return false; }
    virtual bool in_gameplay() const { return false; }
    virtual bool area_id(std::int32_t &) const { return false; }
    virtual bool player_health(float & /*hp*/, float & /*max*/) const { return false; }
    virtual bool set_player_health(float) { return false; }
    virtual bool teleport(const Vec3 &) { return false; }
    // The game's characters right now (kCapActors); false if not available.
    virtual bool actors(std::vector<Actor> &) const { return false; }
    // The static collision of the area the player is in (kCapWorldMesh).
    // `revision` changes whenever a different mesh is returned, so callers
    // rebuild their navigation only then. False if not available right now.
    virtual bool collision_mesh(std::vector<CollisionTriangle> &, std::uint64_t & /*revision*/) const { return false; }
    // Gather points of the area the player is in (kCapGather).
    virtual bool gather_points(std::vector<GatherPoint> &) const { return false; }
    // Exits and marked spots of the area the player is in (kCapLandmarks).
    virtual bool landmarks(std::vector<Landmark> &) const { return false; }
    // The player's weapon (kCapAim). type: the game's own weapon class
    // number; ranged: a weapon that shoots; aiming: drawn and in the state
    // where aim_at() works right now.
    struct Weapon {
        std::int32_t type{-1};
        bool ranged{};
        bool aiming{};
    };
    virtual bool player_weapon(Weapon &) const { return false; }
    // Turn the player and its aim toward `point` (world units) for this
    // frame: body facing, aim heading and aim pitch, written directly (an
    // "aim hack" for test bots; the same call can later drive NPC hunters).
    // False when the player is not aiming a drawn ranged weapon right now;
    // nothing is changed then. pitch_clamped is set when the point is above
    // or below what the weapon can aim at from here (step back and retry).
    virtual bool aim_at(const Vec3 & /*point*/, bool & /*pitch_clamped*/) { return false; }
    // How many monsters of this kind (Actor::kind) the game counts as slain
    // on the current quest (kCapSlainCount). Test bots go by it rather than
    // by their own count.
    virtual bool slain_count(std::int32_t /*kind*/, std::int32_t &) const { return false; }
    // How the player character moves over the collision mesh, for route
    // planning: ledge heights it climbs onto by walking into them, heights it
    // drops from safely, and the steepest floor (least normal y). 0 = use the
    // planner default. False = no ledges (plain walking only).
    // climb: ledges walked up without a button. climb_action/climb_button:
    // higher ledges (up to climb_action) taken by standing, then the button
    // with the stick toward the ledge (MHFU: circle, ~220 units).
    struct MovementLimits {
        float climb{};
        float drop{};
        float floor_min_normal_y{};
        float climb_action{};
        std::uint32_t climb_button{};
        float agent_radius{};  // keep this far from walls and edges (0: the grid's default)
    };
    virtual bool movement_limits(MovementLimits &) const { return false; }

    // ---- Lua ---------------------------------------------------------------
    // The game's own extras on top of the shared SDK (game.* functions that
    // only make sense for this game). Called once when Lua starts.
    virtual void register_lua(lua_State *) {}

    // ---- PSP lifecycle (platform-specific) ----------------------------------
    // Order at start: generated code registered -> install_early -> the
    // shared PSP HLE -> install -> boot.
    // install_early: what the shared HLE must find in place (MHFU's overlay
    // manager, which owns dispatch misses in overlay regions).
    virtual void install_early(psprecomp::Runtime &) {}
    // install: the game's own extra HLE and hooks. The adapter keeps the
    // runtime to answer queries later.
    virtual void install(psprecomp::Runtime &) {}
    // Every displayed vblank, before the host reads input for the next frame
    // (frame-rate experiments, view angles for frame interpolation).
    virtual void before_input(psprecomp::GuestMemory &) {}
    // Every displayed vblank, after input was read: mouse look, gameplay and
    // menu state for the window (keyboard layout, cursor capture).
    virtual void on_vblank(psprecomp::GuestMemory &) {}
    // In a vblank without a new picture: whether the one on screen may be drawn
    // once more, turned (ge_gpu_backend_set_picture_turn).
    virtual bool wants_picture_between(psprecomp::GuestMemory &) { return false; }
    // After the frame was handed to the GPU: true if the adapter presented an
    // extra (interpolated) frame itself.
    virtual bool after_frame(psprecomp::GuestMemory &) { return false; }
    // Inside sceDisplayWaitVblankStartCB, before the wait: the game's main
    // loop is between frames here, so the console runs its commands.
    virtual void on_wait_vblank(psprecomp::Runtime &, psprecomp::AllegrexContext &) {}
    // The mod collision world changed (mod_collision.hpp): a game that feeds
    // it to its own collision code (capability "collision") re-syncs hooks.
    virtual void on_mod_collision_changed(psprecomp::Runtime &) {}
    // Mod settings that touch game behaviour changed (Coded Arms' tweaks
    // such as the modern ammo count).
    virtual void on_mod_settings_changed(psprecomp::Runtime &) {}
};

// Implemented by each profile (one per executable).
GameAdapter &profile_game_adapter();

// The running game's adapter (profile_game_adapter(), cached).
GameAdapter &game();

} // namespace host
