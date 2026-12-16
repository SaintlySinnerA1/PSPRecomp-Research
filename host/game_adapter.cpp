#include "game_adapter.hpp"

#include <array>
#include <utility>

namespace host {
namespace {

constexpr std::array<std::pair<Capability, const char *>, 15> kCapabilityNames{{
    {kCapPlayer, "player"},
    {kCapCamera, "camera"},
    {kCapTeleport, "teleport"},
    {kCapHealth, "health"},
    {kCapDamage, "damage"},
    {kCapActors, "actors"},
    {kCapArea, "area"},
    {kCapGameplay, "gameplay"},
    {kCapCollision, "collision"},
    {kCapPause, "pause"},
    {kCapWorldMesh, "worldmesh"},
    {kCapGather, "gather"},
    {kCapLandmarks, "landmarks"},
    {kCapAim, "aim"},
    {kCapSlainCount, "slain_count"},
}};

} // namespace

const char *capability_name(Capability capability) {
    for (const auto &[bit, name] : kCapabilityNames)
        if (bit == capability) return name;
    return "";
}

std::uint32_t capability_from_name(const std::string &name) {
    for (const auto &[bit, text] : kCapabilityNames)
        if (name == text) return bit;
    return 0u;
}

GameAdapter &game() {
    static GameAdapter &adapter = profile_game_adapter();
    return adapter;
}

} // namespace host
