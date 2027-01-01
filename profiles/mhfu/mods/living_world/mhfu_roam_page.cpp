#include "mhfu_roam_page.hpp"

#include "mhfu_letters.hpp"
#include "mhfu_paper.hpp"
#include "mod_render.hpp"
#include "vcs_profile.hpp"

#include <algorithm>
#include <cstdio>

namespace mhfu {
namespace {

using vcs::mod::pack_rgba;

constexpr std::uint32_t kUp = 0x10u, kDown = 0x40u, kCross = 0x4000u, kCircle = 0x2000u, kSquare = 0x8000u;
constexpr float kX = 176.0f, kY = 14.0f, kW = 294.0f, kH = 244.0f, kFirst = kY + 52.0f, kRow = 16.0f;

std::vector<RoamRow> g_rows;
int g_row = 0;
bool g_open = false, g_letting_go = false;
std::uint32_t g_was = 0u;
int g_settle = 0;   // vblanks until what is held counts by the menu's layout: a pad's stick or R may be another button there

int row_at(float u, float v) {
    const float x = u * 480.0f, y = v * 272.0f - (kFirst - 5.0f);
    const int row = y < 0.0f ? -1 : static_cast<int>(y / kRow);
    return x > kX && x < kX + kW && row >= 0 && row < static_cast<int>(g_rows.size()) ? row : -1;
}

// As many of them as so many lines have room for.
std::vector<std::string> as_fit(const std::string &first, const std::vector<std::string> &names, float room, std::size_t lines) {
    std::vector<std::string> out{first + (names.empty() ? " -" : "")};
    for (std::size_t k = 0; k < names.size(); ++k) {
        const bool more = k + 1 < names.size(), last = out.size() == lines;
        const std::string longer = out.back() + " " + names[k] + (more ? "," : "");
        if (letters_width(longer + (more && last ? " ..." : "")) <= room) { out.back() = longer; continue; }
        if (last) { out.back() += " ..."; break; }
        out.push_back("  " + names[k] + (more ? "," : ""));
    }
    return out;
}

void draw() {
    const std::uint32_t white = pack_rgba(1.0f, 1.0f, 1.0f, 1.0f), yellow = pack_rgba(1.0f, 1.0f, 0.24f, 1.0f), orange = pack_rgba(1.0f, 0.63f, 0.35f, 1.0f);
    paper(kX, kY, kW, kH);
    letters(kX + kW * 0.5f, kY + 14.0f, "Where to?", yellow, 1);
    letters(kX + 24.0f, kY + 35.0f, "Place", orange);
    letters(kX + 148.0f, kY + 35.0f, "Hunters there", orange);
    for (std::size_t k = 0; k < g_rows.size(); ++k) {
        const float y = kFirst + kRow * static_cast<float>(k);
        const bool on = static_cast<int>(k) == g_row;
        if (on) vcs::mod::hud_rect(kX + 12.0f, y - 4.0f, kW - 24.0f, kRow - 2.0f, pack_rgba(0.0f, 0.0f, 0.0f, 0.5f));
        letters(kX + 24.0f, y, g_rows[k].place, on ? yellow : white);
        letters(kX + 148.0f, y, g_rows[k].there.empty() ? "-" : g_rows[k].there, on ? yellow : white);
    }
    // What is known of the place under the hand.
    const RoamRow &at = g_rows[static_cast<std::size_t>(g_row)];
    float known = kFirst + kRow * 7.0f + 2.0f;
    const auto tell = [&](const std::vector<std::string> &lines) { for (const std::string &l : lines) { letters(kX + 24.0f, known, l, white); known += 11.0f; } };
    if (at.lives.empty() && at.gone.empty()) tell({"Lives there: nobody knows yet"});
    else {
        tell(as_fit("Lives there:", at.lives, kW - 44.0f, 2));
        tell(as_fit("Gone for now:", at.gone, kW - 44.0f, 2));
    }
    const float foot = kY + kH - 25.0f;
    vcs::mod::hud_rect(kX + 10.0f, foot, kW - 20.0f, 15.0f, pack_rgba(0.0f, 0.0f, 0.0f, 0.55f));
    letters(kX + 16.0f, foot + 3.0f, "No quest, no hurry", orange);
    paper_sign(PaperSign::Cross, kX + kW - 122.0f, foot + 0.5f, 13.0f, 13.0f, white);
    letters(kX + kW - 107.0f, foot + 3.0f, "Go", orange);
    paper_sign(PaperSign::Circle, kX + kW - 74.0f, foot + 0.5f, 13.0f, 13.0f, white);
    letters(kX + kW - 59.0f, foot + 3.0f, "Stay", orange);
}

void close() {
    g_open = false;
    g_letting_go = true;   // the button that closed it is not the game's
}

}  // namespace

bool roam_page_open() { return g_open; }
void roam_page_close() { if (g_open) close(); }

void roam_page_show(const std::vector<RoamRow> &rows, int row) {
    if (g_open || rows.empty()) return;
    g_rows = rows;
    g_row = std::clamp(row, 0, static_cast<int>(rows.size()) - 1);
    g_open = true;
    g_letting_go = false;
    g_was = ~0u;   // what is down already opened it
    g_settle = 3;
    vcs::mod_input_capture(true);
    std::fprintf(stderr, "[roam] where to: %zu places\n", rows.size());
    for (const RoamRow &r : rows) {
        std::fprintf(stderr, "[roam]   %s%s%s\n", r.place.c_str(), r.there.empty() ? "" : ": ", r.there.c_str());
        if (!r.lives.empty() || !r.gone.empty()) std::fprintf(stderr, "[roam]     %s | %s\n", as_fit("lives there:", r.lives, 9999.0f, 1).front().c_str(), as_fit("gone for now:", r.gone, 9999.0f, 1).front().c_str());
    }
}

int roam_page_vblank(const psprecomp::GuestMemory &m) {
    if (!g_open && !g_letting_go) return -1;
    const std::uint32_t now = vcs::mod_input_buttons(), down = g_settle > 0 ? 0u : now & ~g_was;
    g_was = now;
    if (g_settle > 0) --g_settle;
    if (g_letting_go && now == 0u) {
        g_letting_go = false;
        vcs::mod_input_capture(false);
    }
    if (!g_open) return -1;
    letters_ready();
    paper_ready(m);
    const int rows = static_cast<int>(g_rows.size());
    if ((down & kUp) != 0u) g_row = (g_row + rows - 1) % rows;
    if ((down & kDown) != 0u) g_row = (g_row + 1) % rows;
    float u = 0.0f, v = 0.0f;
    static float last_u = -1.0f, last_v = -1.0f;
    if (vcs::mod_input_pointer(u, v) && (u != last_u || v != last_v)) {
        last_u = u;
        last_v = v;
        if (const int at = row_at(u, v); at >= 0) g_row = at;
    }
    bool go = (down & (kCross | kSquare)) != 0u;
    if (vcs::mod_input_take_click(u, v))
        if (const int at = row_at(u, v); at >= 0) { g_row = at; go = true; }
    draw();
    if (go) {
        close();
        return g_row;
    }
    if ((down & kCircle) != 0u) {
        close();
        std::fprintf(stderr, "[roam] stays in the village\n");
    }
    return -1;
}

}  // namespace mhfu
