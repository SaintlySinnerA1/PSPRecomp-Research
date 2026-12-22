#include "host_check.hpp"
#include "game_adapter.hpp"
#include <string_view>

namespace host {
namespace {
class TestAdapter final : public GameAdapter {
public:
    const char *id() const override { return "test"; }
    const char *title() const override { return "Synthetic host"; }
    const char *exe_name() const override { return "Synthetic"; }
    AddressRange code_range() const override { return {100, 300}; }
    AddressRange hook_range() const override { return {100, 200}; }
    std::uint32_t capabilities() const override { return kCapPlayer | kCapWorldMesh; }
    bool player_position(Vec3 &out) const override { out = {1, 2, 3}; return true; }
};
} // namespace

GameAdapter &profile_game_adapter() {
    static TestAdapter adapter;
    return adapter;
}
} // namespace host

int main() {
    using namespace host;
    auto &adapter = game();
    check(&adapter == &profile_game_adapter(), "host did not select the supplied adapter");
    const auto code = adapter.code_range(), hooks = adapter.hook_range();
    check(!code.contains(99) && code.contains(100) && code.contains(299) && !code.contains(300),
          "code range must be half-open");
    check(hooks.contains(199) && !hooks.contains(200) && code.contains(200),
          "overlay is callable but must be outside permanent hook range");

    // These strings are part of the public mod API.
    constexpr struct { Capability capability; const char *name; } names[] = {
        {kCapPlayer, "player"}, {kCapCamera, "camera"}, {kCapTeleport, "teleport"},
        {kCapHealth, "health"}, {kCapDamage, "damage"}, {kCapActors, "actors"},
        {kCapArea, "area"}, {kCapGameplay, "gameplay"}, {kCapCollision, "collision"},
        {kCapPause, "pause"}, {kCapWorldMesh, "worldmesh"}, {kCapGather, "gather"},
        {kCapLandmarks, "landmarks"}, {kCapAim, "aim"}, {kCapSlainCount, "slain_count"}
    };
    std::uint32_t seen = 0;
    for (const auto &[capability, name] : names) {
        const auto bit = capability_from_name(name);
        check(bit && !(bit & (bit - 1)) && !(seen & bit), "capabilities must have unique single bits");
        check(bit == capability && std::string_view(capability_name(capability)) == name,
              "capability name did not round-trip");
        seen |= bit;
    }
    check(capability_from_name("unknown") == 0 && capability_from_name("") == 0 &&
              std::string_view(capability_name(static_cast<Capability>(0))).empty(),
          "unknown capability resolved");
    Vec3 pos;
    check(adapter.has(kCapPlayer) && adapter.player_position(pos) && pos.z == 3,
          "player query failed");
    check(!adapter.has(kCapTeleport) && !adapter.teleport(pos), "unadvertised teleport succeeded");
    std::vector<CollisionTriangle> triangles;
    std::uint64_t revision = 0;
    check(adapter.has(kCapWorldMesh) && !adapter.collision_mesh(triangles, revision),
          "mesh capability must allow an unavailable area");
}
