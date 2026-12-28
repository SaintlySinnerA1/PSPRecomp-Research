// The guild's list of its hunters on the Guild Hall's wall (the owner,
// 2026-12-23: "their names on the guild hall quest board? Like people who
// died/current people/retired. And how many they killed, their rank. In the
// same design of quests but you cannot click on it"), and their names when one
// stands near them in the hall.
//
// The board on that wall does nothing in the game when one plays alone, so
// square there is free. The page is drawn by the host over the picture. Its
// paper and signs are the game's own, read out of its memory as it runs:
// nothing of them is in this repository.

#include "mhfu_guild_board.hpp"

#include "mhfu_camera.hpp"
#include "mhfu_controls.hpp"
#include "mhfu_guild_host.hpp"
#include "mhfu_letters.hpp"
#include "mhfu_paper.hpp"
#include "mhfu_village.hpp"
#include "mod_render.hpp"
#include "vcs_profile.hpp"

#include "psprecomp/guest_memory.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace mhfu {
namespace {

using vcs::mod::pack_rgba;

constexpr int kHall = 85;
// Before the board: it hangs from x 4300 to 4950 on the wall at z 4600.
constexpr float kBoardX = 4640.0f, kBoardWide = 330.0f, kBoardNear = 4960.0f;
constexpr std::uint32_t kTalkOpen = 0x09B100C8u;
constexpr std::uint32_t kLeft = 0x80u, kRight = 0x20u, kCross = 0x4000u, kCircle = 0x2000u, kSquare = 0x8000u, kL = 0x100u, kR = 0x200u;

// ---- The pages -----------------------------------------------------------
struct Page { std::string title, last; std::vector<GuildEntry> rows; bool wanted{false}; std::vector<MarketWant> wants{}; };
std::vector<Page> pages(const Guild &g) {
    constexpr std::size_t kRows = 9;
    Page here{"Hunters of Pokke", "Now", {}}, left{"Hung up the Weapon", "Why", {}}, dead{"In Memory", "Fell to", {}};
    for (const GuildEntry &e : guild_list(g)) (e.fate == Fate::None ? here : e.fate == Fate::Died ? dead : left).rows.push_back(e);
    std::vector<Page> out;
    for (const Page &p : {here, left, dead}) {
        // After who is here: what they look for (mhfu_market.hpp).
        if (p.title == left.title && g.market.on) {
            out.push_back({"Wanted in Pokke", "", {}, true, market_notes(g)});
            if (const Errand &o = g.errands.open; g.errands.on && o.stall >= 0) out.back().wants.push_back({0, 0, o.item, o.left, o.each, o.at});   // a keeper's
        }
        for (std::size_t at = 0; at == 0 || at < p.rows.size(); at += kRows) {
            out.push_back({p.title, p.last, {}});
            for (std::size_t k = at; k < std::min(p.rows.size(), at + kRows); ++k) out.back().rows.push_back(p.rows[k]);
        }
    }
    return out;
}
std::string monster(int target) {   // short enough for its column
    return target >= 0 ? guild_targets()[static_cast<std::size_t>(target)].brief : "?";
}
std::string last_word(const GuildEntry &e) {
    if (e.fate == Fate::Died) return monster(e.last);
    if (e.fate == Fate::Invalid) return "Injury";
    if (e.fate == Fate::Moved) return "Moved on";
    return e.now == GuildEntry::Now::Hunting ? "Hunting" : e.now == GuildEntry::Now::LaidUp ? "In bed" : "In Pokke";
}

std::string item_called(int item) {
    const Guild *g = guild_live();
    const auto name = g->market.names.find(item);
    return name != g->market.names.end() ? name->second : "";
}

bool g_open = false;
std::size_t g_page = 0;

void draw_page(const std::vector<Page> &all) {
    const Page &p = all[g_page];
    const std::uint32_t white = pack_rgba(1.0f, 1.0f, 1.0f, 1.0f), yellow = pack_rgba(1.0f, 1.0f, 0.24f, 1.0f), orange = pack_rgba(1.0f, 0.63f, 0.35f, 1.0f), green = pack_rgba(0.1f, 0.62f, 0.14f, 1.0f);
    const float x = 206.0f, y = 34.0f, w = 264.0f, h = 232.0f;
    paper(x, y, w, h);
    // The page's number between its arrows, over the paper.
    vcs::mod::hud_rect(x + 14.0f, 14.0f, 42.0f, 14.0f, pack_rgba(0.0f, 0.0f, 0.0f, 0.6f));
    for (int k = 0; k < 7; ++k) {
        const float t = static_cast<float>(k);
        vcs::mod::hud_rect(x + 12.0f - 2.0f * t, 14.0f + t, 2.0f, 14.0f - 2.0f * t, green);
        vcs::mod::hud_rect(x + 56.0f + 2.0f * t, 14.0f + t, 2.0f, 14.0f - 2.0f * t, green);
    }
    char number[16];
    std::snprintf(number, sizeof number, "%02d/%02d", static_cast<int>(g_page) + 1, static_cast<int>(all.size()));
    letters(x + 35.0f, 16.5f, number, white, 1);
    letters(x + w * 0.5f, y + 14.0f, p.title, yellow, 1);
    const float name = x + 16.0f, rank = x + 82.0f, slain = x + 158.0f, last = x + 172.0f;
    float ry = y + 36.0f;
    if (p.wanted) {   // two rows a note: the longest names of things fill one
        const float thing = x + 28.0f, number_at = x + 176.0f, each = x + w - 16.0f;
        letters(name, ry, "Who looks for what", orange);
        letters(each, ry, "For one", orange, 2);
        for (const MarketWant &q : p.wants) {
            ry += 22.0f;
            for (const GuildHunter &h : guild_live()->hunters) if (h.id == q.hunter) letters(name, ry, h.name, white);
            if (q.hunter == 0) letters(name, ry, errand_sign(guild_live()->errands.open.stall), white);
            ry += 15.0f;
            letters(thing, ry, item_called(q.item), white);
            letters(number_at, ry, "x" + std::to_string(q.left), white, 2);
            letters(each, ry, std::to_string(q.each) + "z", yellow, 2);
        }
        if (p.wants.empty()) letters(x + w * 0.5f, ry + 40.0f, "No notes today", white, 1);
    } else {
        letters(name, ry, "Name", orange);
        letters(rank, ry, "Rank", orange);
        letters(slain, ry, "Slain", orange, 2);
        letters(last + 8.0f, ry, p.last, orange);
    }
    if (p.rows.empty() && !p.wanted) letters(x + w * 0.5f, ry + 40.0f, "No one yet", white, 1);
    static const char *const ranks[] = {"Low", "High", "G"};
    for (const GuildEntry &e : p.rows) {
        ry += 17.0f;
        letters(name, ry, e.name, white);
        letters(rank, ry, ranks[std::clamp(e.rank, 0, 2)], e.rank == 2 ? yellow : white);
        letters(slain, ry, std::to_string(e.slain), white, 2);
        letters(last + 8.0f, ry, last_word(e), white);
    }
    const bool keeper = std::any_of(p.wants.begin(), p.wants.end(), [](const MarketWant &q) { return q.hunter == 0; });   // asks at its own stall
    vcs::mod::hud_rect(x + 10.0f, y + h - 25.0f, w - 20.0f, 15.0f, pack_rgba(0.0f, 0.0f, 0.0f, 0.55f));
    letters(x + 16.0f, y + h - 22.0f, !p.wanted ? "The Guild's record" : !keeper ? "Sell at the bridge stall" : p.wants.size() > 1u ? "Hunters: the bridge stall" : "Sell it at that stall", orange);
    paper_sign(PaperSign::Cross, x + w - 70.0f, y + h - 24.5f, 13.0f, 13.0f, white);
    letters(x + w - 54.0f, y + h - 22.0f, "Close", orange);
}

// As the game's own "Depart on a Quest", top left.
void draw_hint() {
    const std::uint32_t white = pack_rgba(1.0f, 1.0f, 1.0f, 1.0f);
    for (int k = 0; k < 7; ++k) paper_sign(PaperSign::Green, 4.0f + 24.0f * static_cast<float>(k), 12.0f, 24.0f, 16.0f, white);
    paper_sign(PaperSign::Square, 14.0f, 13.0f, 13.0f, 13.0f, white);
    letters(30.0f, 15.5f, ":Hunters of Pokke", white);
}

void draw_names(const psprecomp::GuestMemory &m, float px, float py, float pz) {
    std::vector<HallName> all = village_hall_names(m);
    const auto off = [&](const HallName &n) { return std::hypot(n.x - px, n.z - pz); };
    std::sort(all.begin(), all.end(), [&](const HallName &a, const HallName &b) { return off(a) < off(b); });
    struct Put { float x, y, half; };
    // The player's own name, which the game draws: beside the middle, over his head.
    std::vector<Put> put;
    if (float sx = 0, sy = 0; camera_to_picture(m, px, py + 205.0f, pz, sx, sy)) put.push_back({sx, sy - 9.0f, 34.0f});
    for (const HallName &n : all) {
        const float d = off(n);
        if (d > 520.0f) break;
        float sx = 0, sy = 0;
        if (!camera_to_picture(m, n.x, n.y + n.tall + 10.0f, n.z, sx, sy)) continue;
        Put at{sx, sy - 9.0f, letters_width(n.name) * 0.5f};
        for (std::size_t k = 0; k < put.size(); ++k)   // over the ones there already
            if (std::fabs(put[k].x - at.x) < put[k].half + at.half + 3.0f && std::fabs(put[k].y - at.y) < 10.0f) {
                at.y = put[k].y - 10.5f;
                k = static_cast<std::size_t>(-1);
            }
        put.push_back(at);
        const float a = std::clamp((520.0f - d) / 120.0f, 0.0f, 1.0f);
        letters(at.x, at.y, n.name, pack_rgba(1.0f, 1.0f, 1.0f, a), 1, kLetters, a);
    }
}

}  // namespace

bool guild_board_open() { return g_open; }

void guild_board_vblank(psprecomp::Runtime &rt, int area, const float *hunter) {
    static const bool off = [] { const char *v = std::getenv("PSPRECOMP_MHFU_GUILD_BOARD"); return v != nullptr && *v == '0'; }();
    const Guild *g = guild_live();
    if (off || g == nullptr) return;
    const psprecomp::GuestMemory &m = rt.memory();
    static std::uint32_t was = 0u;
    static int pressed = 0;     // square: vblanks until the game has shown whether it takes it
    static bool letting_go = false;
    static int settle = 0;      // as on the gate's page (mhfu_roam_page.cpp)
    const std::uint32_t now = vcs::mod_input_buttons(), down = settle > 0 ? 0u : now & ~was;
    was = now;
    if (settle > 0) --settle;
    if (letting_go && now == 0u) {   // the button that closed it is not the game's
        letting_go = false;
        vcs::mod_input_capture(false);
    }
    const bool in_hall = area == kHall && hunter != nullptr;
    if (!in_hall) {
        if (g_open) { g_open = false; letting_go = true; }
        pressed = 0;
        return;
    }
    const bool busy = m.load32(kTalkOpen) != 0u || modern_controls_menu_open();
    const bool before_it = std::fabs(hunter[0] - kBoardX) < kBoardWide && hunter[2] < kBoardNear;
    if (g_open) {
        const std::vector<Page> all = pages(*g);
        const std::size_t before = g_page;
        if ((down & (kRight | kR)) != 0u) g_page = (g_page + 1u) % all.size();
        if ((down & (kLeft | kL)) != 0u) g_page = (g_page + all.size() - 1u) % all.size();
        g_page = std::min(g_page, all.size() - 1u);
        if ((down & (kCross | kCircle | kSquare)) != 0u) {
            g_open = false;
            letting_go = true;
            std::fprintf(stderr, "[guild] the list is closed\n");
            return;
        }
        if (g_page != before) std::fprintf(stderr, "[guild] the list: page %zu of %zu, %s, %zu names\n", g_page + 1u, all.size(), all[g_page].title.c_str(), all[g_page].wanted ? all[g_page].wants.size() : all[g_page].rows.size());
        draw_page(all);
        return;
    }
    letters_ready();
    if (busy || letting_go) { pressed = 0; return; }
    draw_names(m, hunter[0], hunter[1], hunter[2]);
    if (!before_it) { pressed = 0; return; }
    paper_ready(m);
    draw_hint();
    // Someone standing there is talked to first: the game shows that within a few vblanks.
    if (pressed == 0 && (down & kSquare) != 0u) pressed = 14;
    else if (pressed > 0 && --pressed == 0) {
        g_open = true;
        g_page = 0;
        settle = 3;
        vcs::mod_input_capture(true);
        const std::vector<Page> all = pages(*g);
        std::fprintf(stderr, "[guild] the list is open: %zu pages, %zu hunters, %zu gone\n", all.size(), g->hunters.size(), g->gone.size());
        for (const Page &p : all)
            for (const MarketWant &w : p.wants) std::fprintf(stderr, "[guild]   %s: hunter %d, %s x%d, %dz\n", p.title.c_str(), w.hunter, item_called(w.item).c_str(), w.left, w.each);
        for (const Page &p : all)
            for (const GuildEntry &e : p.rows) std::fprintf(stderr, "[guild]   %s: %s, rank %d, %d slain, %s\n", p.title.c_str(), e.name.c_str(), e.rank, e.slain, last_word(e).c_str());
    }
}

}  // namespace mhfu
