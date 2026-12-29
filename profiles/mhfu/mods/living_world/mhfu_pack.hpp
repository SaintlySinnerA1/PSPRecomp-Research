#pragma once
// A pack left in the field (plain records and rules, no game memory; tests/pack_test.cpp;
// the game's side is mhfu_pack_host.cpp). Hunters who are carted three times leave their
// pack where they fell. In it are things gathered on that map: the guild's books never had
// them. Whoever finds it keeps some, and the rest goes on the counter by the bridge.
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace mhfu {

struct Guild;
struct GuildParty;
struct MarketGoods;

namespace pack {
constexpr int kChance = 33;            // percent of such losses that leave one, if none lies on that map: the player finds one in two or three hours
constexpr int kLies = 3 * 3600;        // then it is gone
constexpr int kSpokenOf = 2 * 3600;    // so long the find is spoken of, and its goods lie on the counter
constexpr int kTakes = 3;              // for who finds it
constexpr std::size_t kRest = 2;       // for the counter
constexpr unsigned kMaps = 0x7Fu;      // bit by hunt_maps(): all of them (the first alone until 2026-12-29)
}  // namespace pack

struct GuildPack {
    int party{0}, map{0}, area{0};      // area: by day
    int target{-1};                     // what they lost to
    long long at{0};                    // when they lost
    std::uint32_t seed{1};              // what is in it and where it lies come out of this
    long long told{0};                  // when the Elder heard of that hunt, 0 not yet
    long long home{0};                  // when the player brought it back, then when the rest was laid out; 0: it lies there
    bool laid{false};                   // the rest of it has been on the counter
    bool placed{false};
    int x{0}, y{0}, z{0};
    std::vector<int> who;               // who was on that hunt
};
struct Packs {
    bool on{false};                     // PSPRECOMP_MHFU_PACKS; not saved
    int chance{pack::kChance};          // not saved
    unsigned maps{pack::kMaps};         // not saved
    std::uint32_t dice{0x5041434Bu};    // its own: with packs and without, the hunts are the same
    std::vector<GuildPack> all;         // at most one lying on a map
    int player_map{-1};                 // where the player is: nothing takes a pack from there; not saved
};
struct PackHolds { std::array<int, pack::kTakes> finder{}; std::vector<int> rest; };

void pack_left(Guild &g, const GuildParty &p);                 // a hunt is over; before anyone's `along` is taken back
void pack_told(Guild &g, int party);                           // the Elder hears of it
void pack_tick(Guild &g);
// Where the one of that loss (`at`) lies: a hunt lost on screen, or the spot found for it.
bool pack_place(Guild &g, int party, long long at, int area, int x, int y, int z);
const GuildPack *pack_on(const Guild &g, int map);
PackHolds pack_holds(const GuildPack &p);
const std::vector<int> &pack_goods();                          // all that may come onto the counter out of one
bool pack_home(Guild &g, int map);                             // the player is home with it
bool pack_lay_out(Guild &g, const MarketGoods &goods);
bool pack_spoken_of(const Guild &g, const GuildPack &p);       // brought home, and still news
void pack_drop(Guild &g, int party, long long at);             // they left none after all
int area_number(int area);                                     // as the game's own map has it, 0 for the places without a number
std::string pack_place_name(const GuildPack &p);               // "Snowy Mountains, area 4"
std::string pack_write(const Guild &g);
void pack_read(const std::string &tag, const std::string &line, Guild &g);

}  // namespace mhfu
