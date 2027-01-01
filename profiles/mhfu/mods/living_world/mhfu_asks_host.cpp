#include "mhfu_asks_host.hpp"
#include "mhfu_guild_host.hpp"
#include "mhfu_overlays.hpp"
#include "mhfu_roam.hpp"
#include "mhfu_village.hpp"
#include "mhfu_world.hpp"

#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace mhfu {
namespace {

using psprecomp::GuestMemory;
using Function = psprecomp::Runtime::RecompiledFunction;

constexpr std::uint32_t kGame = 0x089CC558u, kQuestId = 0x6AF12u, kLobby = 0x09B22E70u, kAccepted = 0x12D91u;   // (the village's work, a pointer)
// The quest board: the list's mode (0 the Elder's); thirteen lists of up to 80 quests, how
// many are in each, and whether each has its CLEAR sign.
constexpr std::uint32_t kMode = 0x69u, kLists = 0x80u, kListSize = 0xA0u, kPlaces = 80u, kCounts = 0x8BAu, kClear = 0x8A0u, kLevels = 6u;
constexpr std::uint32_t kListMade = 0x09A87528u, kMakeCard = 0x09A87E18u;   // (board); (board, quest) gives the card
constexpr std::uint32_t kListMadeIs = 0x27BDFFD0u, kMakeCardIs = 0x27BDFFE0u;
constexpr std::uint32_t kCard = 0x09B04040u, kCardTexts = 0x14u, kCardId = 0x18u;
constexpr std::uint16_t kOurs = 59001u;       // no quest of the game's has it, and it loads none from outside under 60000
constexpr std::uint32_t kPrograms = 0x09A5F300u;
// The quest's file (mhfu_roam.cpp).
constexpr std::uint32_t kFile = 0x08A5C560u, kFileRoom = 0x6800u, kOwnText = 0x6400u, kTitle = 0u, kWords = 3u, kClient = 5u, kTexts = 6u;

psprecomp::Runtime *g_runtime = nullptr;
Function g_list_made = nullptr, g_make_card = nullptr;
bool g_load = false;        // the village is loaded anew
int g_listed = 0;           // the quest underneath, as the list was made
int g_taken = 0, g_on = 0;  // through the gate; in the field
AskWords g_words;           // as they were on the list

bool in_ram(std::uint32_t p) { return p >= 0x08800000u && p < 0x0A000000u; }
void write_text(GuestMemory &m, std::uint32_t at, std::string_view text) {
    for (std::size_t i = 0; i < text.size(); ++i) m.store8(at + static_cast<std::uint32_t>(i), static_cast<std::uint8_t>(text[i]));
    m.store8(at + static_cast<std::uint32_t>(text.size()), 0u);
}

// This character has done that quest, there is such a monster there, and the words are for this language.
bool may(const GuestMemory &m, int quest) {
    if (quest == 0 || !roam_gate_holds(m) || !village_quest_done(m, static_cast<std::uint16_t>(quest))) return false;
    std::vector<int> alive, dead;
    world_kinds(0, alive, dead);   // on the other maps a quest brings a new one (mhfu_world.cpp)
    for (const int kind : dead)
        for (int t = 0; t < static_cast<int>(guild_targets().size()); ++t)
            if (guild_targets()[static_cast<std::size_t>(t)].kind == kind && ask_quest(0, t) == quest) return false;
    return true;
}

// The Elder's list is made, its CLEAR signs are not yet: ours goes on top of the level its monster is on.
void list_made_hook(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    GuestMemory &m = rt.memory();
    const std::uint32_t board = ctx.gpr[4];
    const Guild *g = guild_live();
    // Made anew also when the Elder is asked with a quest accepted: if that is ours, it stays what it was.
    const std::uint32_t game = m.load32(kGame), lobby = m.load32(kLobby);
    const bool taken = g_listed != 0 && in_ram(game) && in_ram(lobby) && m.load8(lobby + kAccepted) != 0u && m.load16(game + kQuestId) == kOurs;
    if (!taken && in_ram(board) && m.load8(board + kMode) == 0u) {
        g_listed = 0;
        const int quest = g != nullptr && g->asks.shown && g->asks.open.target >= 0 ? ask_quest(g->asks.open.map, g->asks.open.target) : 0;
        if (may(m, quest))
            for (std::uint32_t level = 0; level < kLevels && g_listed == 0; ++level) {
                const std::uint32_t list = board + kLists + level * kListSize, count = m.load8(board + kCounts + level);
                bool here = false;
                for (std::uint32_t i = 0; i < count && i < kPlaces; ++i) here = here || m.load16(list + i * 2u) == quest;
                if (!here || count >= kPlaces) continue;
                for (std::uint32_t i = count; i > 0u; --i) m.store16(list + i * 2u, m.load16(list + (i - 1u) * 2u));
                m.store16(list, kOurs);
                m.store8(board + kCounts + level, static_cast<std::uint8_t>(count + 1u));
                m.store8(board + kClear + level, 0u);
                g_listed = quest;
                g_words = ask_words(*g);
                std::fprintf(stderr, "[asks] on the Elder's list, level %u: %u cards, quest %d underneath\n", level + 1u, count + 1u, quest);
            }
    }
    g_list_made(rt, ctx);
}

// The game makes the card of the quest underneath, and the hunters' words go on it.
void make_card_hook(psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    const bool ours = (ctx.gpr[5] & 0xFFFFu) == kOurs && g_listed != 0;
    if (!ours) { g_make_card(rt, ctx); return; }
    ctx.gpr[5] = static_cast<std::uint32_t>(g_listed);
    if (!run_game_whole(rt, ctx, kMakeCard, g_make_card)) return;
    GuestMemory &m = rt.memory();
    const std::uint32_t texts = m.load32(kCard + kCardTexts);
    m.store16(kCard + kCardId, kOurs);
    if (!in_ram(texts)) return;
    for (const auto &[which, text] : {std::pair{kTitle, &g_words.title}, std::pair{kWords, &g_words.words}, std::pair{kClient, &g_words.client}})
        if (const std::uint32_t at = m.load32(texts + which * 4u); in_ram(at)) write_text(m, at, *text);
}

bool hook(psprecomp::Runtime &rt, std::uint32_t at, std::uint32_t is, Function with, Function &original, const char *name) {
    const Function now = rt.function_at(at);
    if (now == nullptr || rt.memory().load32(at) != is) return false;
    if (now != with) original = now;
    rt.register_function(at, with, name);
    rt.set_guest_hook(at, true);
    return true;
}

}  // namespace

void install_asks(psprecomp::Runtime &rt) { g_runtime = &rt; }

void asks_overlay_loaded(std::uint32_t base) {
    if (base != kPrograms || g_runtime == nullptr || std::strstr(resident_overlay(0), "lobby_task") == nullptr) return;
    g_listed = g_taken = g_on = 0;
    const Guild *g = guild_live();
    if (g == nullptr || !g->asks.on) return;
    psprecomp::Runtime &rt = *g_runtime;
    // Without the second, a card of ours would be an empty one: then none.
    g_load = hook(rt, kMakeCard, kMakeCardIs, make_card_hook, g_make_card, "mhfu_asks_card") && hook(rt, kListMade, kListMadeIs, list_made_hook, g_list_made, "mhfu_asks_list");
    if (!g_load) std::fprintf(stderr, "[asks] the quest board is not where it was: no requests\n");
}

void asks_vblank(psprecomp::Runtime &rt) {
    Guild *g = guild_live();
    if (!g_load || g == nullptr) return;
    g_load = false;
    const GuestMemory &m = rt.memory();
    const AskLoss was = g->asks.open;
    ask_lay_out(*g, [&](int quest) { return may(m, quest); });
    if (const AskDone &d = g->asks.done; d.target >= 0) g->asks.theirs = village_quest_done(m, static_cast<std::uint16_t>(ask_quest(d.map, d.target)));
    const AskLoss &o = g->asks.open;
    std::string text = "nothing is asked for";
    if (o.target >= 0) text = std::string("a ") + guild_targets()[static_cast<std::size_t>(o.target)].name + " in the " + guild_map_name(o.map) + ", party " + std::to_string(o.party) + (o.cost ? ", which lost one of them" : "") + (g->asks.shown ? "" : "; not for this character, or none is left there");
    std::fprintf(stderr, "[asks] %zu losses heard of; %s\n", g->asks.heard.size(), text.c_str());
    if (o.target != was.target || o.map != was.map) guild_note()(o.target >= 0 ? "party " + std::to_string(o.party) + " asks for help with " + text : "an old request is over");
}

void asks_at_gate(GuestMemory &m, std::uint32_t lobby) {
    const std::uint32_t g = m.load32(kGame);
    g_taken = 0;
    if (!in_ram(g) || !in_ram(lobby) || m.load16(g + kQuestId) != kOurs) return;
    // Ours never goes out into the field: another quest's file would be read for it.
    const int quest = g_listed != 0 ? g_listed : 10101;
    m.store16(g + kQuestId, static_cast<std::uint16_t>(quest));
    if (m.load8(lobby + kAccepted) != 0u && g_listed != 0) g_taken = quest;
    std::fprintf(stderr, "[asks] out of the gate for the hunters' request: quest %d underneath%s\n", quest, g_taken != 0 ? "" : ", and not as a request");
}

void asks_set_up(GuestMemory &m) {
    const std::uint32_t g = m.load32(kGame);
    g_on = g_taken != 0 && in_ram(g) && m.load16(g + kQuestId) == g_taken ? g_taken : 0;
    g_taken = 0;
    if (g_on == 0) return;
    const std::uint32_t card = m.load32(kFile), language = roam_language(m);
    const std::uint32_t tables = card < kFileRoom ? m.load32(kFile + card + 0x14u) : kFileRoom;
    const std::uint32_t was = language < 8u && tables < kFileRoom ? m.load32(kFile + tables + language * 4u) : kFileRoom;
    if (was + kTexts * 4u > kOwnText) { std::fprintf(stderr, "[asks] not a file we know: the game's words stay\n"); return; }
    std::uint32_t at = kOwnText + kTexts * 4u + 8u;
    for (std::uint32_t i = 0; i < kTexts; ++i) {
        const std::string *own = i == kTitle ? &g_words.title : i == kWords ? &g_words.words : i == kClient ? &g_words.client : nullptr;
        m.store32(kFile + kOwnText + i * 4u, own != nullptr ? at : m.load32(kFile + was + i * 4u));
        if (own == nullptr) continue;
        write_text(m, kFile + at, *own);
        at += static_cast<std::uint32_t>(own->size() + 4u) & ~3u;
    }
    m.store32(kFile + tables + language * 4u, kOwnText);
    std::fprintf(stderr, "[asks] quest %d has the hunters' words\n", g_on);
}

int asks_quest() { return g_on; }

}  // namespace mhfu
