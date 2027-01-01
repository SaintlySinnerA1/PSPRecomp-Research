#pragma once
// What people say (the owner's idea, 2026-12-22): lines about what really
// happened to them. "I love this Kut-Ku set! The smith..." is said by one who
// bought that set and wears it; a lost hunt is told by those who lost it, and
// the neighbours have heard of it. Our own people only: whoever the game put
// in the village keeps the game's own words. Plain rules, no game memory
// (profiles/mhfu/tests/talk_test.cpp).

#include "mhfu_ecology.hpp"
#include "mhfu_guild.hpp"

#include <string>
#include <vector>

namespace mhfu {

namespace talk {
constexpr int kLetters = 22, kRows = 7;   // the game's talk box: its own lines keep to these
}  // namespace talk

struct Talker {
    enum class Role { Hunter, Resident, Family, Keeper, Bather, Guest, Cook, Waiter };
    Role role{Role::Resident};
    int hunter{0};              // its id in the guild, 0 none
    std::string armour;         // the name of the set it has on, "" unknown
    int gear{0};                // that set's level and look, as the guild counts them
    std::uint32_t look{0};
    bool hollow{false};         // lives, or stays, in the hollow under the lane
    bool top{false};            // lives on the lane's top street
    int cottage{0};             // a hunter's: 1 on the lane, 2 on its top street, 3 by the great bow
    int wares{-1};              // a keeper's: 0, 2 food, 1 keepsakes, 3 eggs, 4 milk, 5 the smith
    int stall{-1};              // which, of the lane's
    bool sells{false};          // the store's list opens after its words
    bool shelf{false};          // and what the hunters sell lies there too (mhfu_market.hpp)
    bool soaked{false};         // a bather who has been in a pool
    bool lane{false};           // the lower lane is there
};

// Everything true of it now, what matters most first. guild may be null.
// wild: what is known of the monsters out there.
std::vector<std::string> talk_lines(const Talker &who, const Guild *guild, const std::vector<WildWord> &wild = {});
// What a keeper says as the player closes its list, after a trade in the hunters' goods or none.
std::string talk_goodbye(const Talker &who, const Guild *guild, MarketTrade trade);
// Broken into rows for the box. Rows past the last are left out (none of ours has any).
std::string talk_rows(const std::string &text);
// "Kut-Ku Vest" to "Kut-Ku", "Hunter's Mail S" to "Hunter's S"; "" for a name
// with no word for the piece in it.
std::string talk_set_name(const std::string &chest);

}  // namespace mhfu
