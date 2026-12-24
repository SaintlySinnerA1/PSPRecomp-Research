// The mod manager's list on the picture (mhfu_mods.hpp): F3 opens and closes
// it, with the mouse, the menu keys or the gamepad. A change is saved at once
// and counts from the next start; the list can start the game again itself.

#include "mhfu_mods.hpp"

#include "mhfu_letters.hpp"
#include "mhfu_overlays.hpp"
#include "mod_render.hpp"
#include "psp_host_shared.hpp"
#include "vcs_profile.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace mhfu {
namespace {

using vcs::mod::hud_rect;
using vcs::mod::pack_rgba;

constexpr std::uint32_t kF3 = 1u << 2;
constexpr std::uint32_t kUp = 0x10u, kRight = 0x20u, kDown = 0x40u, kLeft = 0x80u, kCircle = 0x2000u, kCross = 0x4000u;
// The picture is 480 x 272.
constexpr float kX = 58.0f, kY = 14.0f, kW = 364.0f, kH = 244.0f, kRowY = kY + 30.0f, kRowH = 17.5f;
constexpr float kButtonY = kY + kH - 24.0f, kButtonH = 16.0f, kCloseX = kX + kW - 92.0f, kCloseW = 80.0f, kAgainX = kX + 12.0f, kAgainW = 116.0f;

bool g_open = false, g_letting_go = false;
int g_at = 0;            // the mods, then Restart, then Close
bool g_sure = false;     // asked once: unsaved play would be lost
bool g_going = false;    // the new game is starting

int count() { return static_cast<int>(mod_list().size()); }
bool inside(float x, float y, float left, float top, float w, float h) { return x >= left && x < left + w && y >= top && y < top + h; }
bool on_title() {
    const char *task = resident_overlay(0);
    return std::strstr(task, "lobby_task") == nullptr && std::strstr(task, "game_task") == nullptr;
}

int item_at(float x, float y) {
    for (int k = 0; k < count(); ++k)
        if (inside(x, y, kX + 6.0f, kRowY + kRowH * static_cast<float>(k), kW - 12.0f, kRowH)) return k;
    if (mods_changed() && inside(x, y, kAgainX, kButtonY, kAgainW, kButtonH)) return count();
    if (inside(x, y, kCloseX, kButtonY, kCloseW, kButtonH)) return count() + 1;
    return -1;
}

void close() {
    g_open = false;
    g_letting_go = true;   // the button that closed it is not the game's
    std::fprintf(stderr, "[mods] the list is closed\n");
}

void choose(int item) {
    if (item != count()) g_sure = false;
    if (item == count() + 1) return close();
    if (item == count()) {
        if (!mods_changed()) return;
        if (!on_title() && !g_sure) { g_sure = true; return; }
        g_going = mods_restart();
        return;
    }
    ModState &s = mods_now().state[static_cast<std::size_t>(item)];
    if (s.fixed) return;
    s.wanted = !s.wanted;
    mods_save();
    std::fprintf(stderr, "[mods] %s %s from the next start\n", mod_list()[static_cast<std::size_t>(item)].id, s.wanted ? "on" : "off");
}

// Two lines at most, broken between words.
void sentence(float x, float y, float width, const std::string &text, std::uint32_t rgba) {
    std::string line;
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t end = std::min(text.find(' ', at), text.size());
        const std::string word = text.substr(at, end - at), longer = line.empty() ? word : line + " " + word;
        if (!line.empty() && letters_width(longer) > width) {
            letters(x, y, line, rgba);
            y += 11.0f;
            line = word;
        } else line = longer;
        at = end + 1u;
    }
    letters(x, y, line, rgba);
}

void button(float x, float w, const std::string &name, bool selected) {
    hud_rect(x, kButtonY, w, kButtonH, selected ? pack_rgba(0.08f, 0.53f, 0.25f, 0.95f) : pack_rgba(0.22f, 0.24f, 0.24f, 0.95f));
    letters(x + w * 0.5f, kButtonY + 4.0f, name, pack_rgba(1.0f, 1.0f, 1.0f, 1.0f), 1);
}

void draw() {
    const Mods &mods = mods_now();
    const std::uint32_t white = pack_rgba(1.0f, 1.0f, 1.0f, 1.0f), grey = pack_rgba(0.62f, 0.62f, 0.62f, 1.0f), yellow = pack_rgba(1.0f, 1.0f, 0.24f, 1.0f), orange = pack_rgba(1.0f, 0.63f, 0.35f, 1.0f);
    hud_rect(kX - 1.5f, kY - 1.5f, kW + 3.0f, kH + 3.0f, pack_rgba(0.55f, 0.36f, 0.2f, 1.0f));
    hud_rect(kX, kY, kW, kH, pack_rgba(0.07f, 0.08f, 0.1f, 0.96f));
    letters(kX + kW * 0.5f, kY + 9.0f, "Mods", yellow, 1, 10.5f);
    for (int k = 0; k < count(); ++k) {
        const ModInfo &mod = mod_list()[static_cast<std::size_t>(k)];
        const ModState &s = mods.state[static_cast<std::size_t>(k)];
        const float y = kRowY + kRowH * static_cast<float>(k);
        if (k == g_at) hud_rect(kX + 6.0f, y, kW - 12.0f, kRowH - 1.5f, pack_rgba(0.08f, 0.53f, 0.25f, 0.9f));
        const bool on = s.fixed ? s.fixed_on : s.wanted, waits = on && !mod_works(mods, k);
        letters(kX + (mod.needs != nullptr ? 24.0f : 14.0f), y + 4.5f, mod.name, (on && !waits) || k == g_at ? white : grey);
        if (s.fixed) letters(kX + kW - 54.0f, y + 4.5f, "set by launcher", k == g_at ? white : grey, 2);
        else if (waits) letters(kX + kW - 54.0f, y + 4.5f, std::string("needs ") + mod_list()[static_cast<std::size_t>(mod_index(mod.needs))].name, orange, 2);
        const float x = kX + kW - 46.0f;
        hud_rect(x, y + 1.5f, 34.0f, kRowH - 4.5f, on ? (waits ? pack_rgba(0.3f, 0.42f, 0.32f, 1.0f) : pack_rgba(0.13f, 0.72f, 0.33f, 1.0f)) : pack_rgba(0.33f, 0.34f, 0.36f, 1.0f));
        letters(x + 17.0f, y + 4.5f, on ? "On" : "Off", white, 1);
    }
    const float ty = kRowY + kRowH * static_cast<float>(count()) + 5.0f;
    hud_rect(kX + 8.0f, ty - 2.0f, kW - 16.0f, 1.0f, pack_rgba(0.55f, 0.36f, 0.2f, 1.0f));
    const bool changed = mods_changed();
    std::string note = g_at < count() ? mod_list()[static_cast<std::size_t>(g_at)].what : changed ? "The change counts from the next start of the game." : "Pick a mod to turn it on or off.";
    if (g_sure) note = "What you did since your last save is lost. Press again to restart.";
    if (g_going) note = "Starting the game again...";
    sentence(kX + 14.0f, ty + 5.0f, kW - 28.0f, note, g_sure ? orange : white);
    if (changed) button(kAgainX, kAgainW, g_sure ? "Yes, restart" : "Restart now", g_at == count());
    button(kCloseX, kCloseW, "Close (F3)", g_at == count() + 1);
}

} // namespace

bool mods_panel_open() { return g_open; }

void mods_panel_vblank() {
    if (!mods_have_file()) return;
    static std::uint32_t was = 0u;
    const bool key = (vcs::mod_input_take_function_keys() & kF3) != 0u;
    const std::uint32_t now = vcs::mod_input_buttons(), down = now & ~was;
    was = now;
    if (g_letting_go && now == 0u) {
        g_letting_go = false;
        vcs::mod_input_capture(false);
    }
    if (!g_open) {
        if (on_title()) {
            letters_ready();
            letters(472.0f, 6.0f, "F3: Mods", pack_rgba(1.0f, 1.0f, 1.0f, 0.85f), 2);
        }
        // Another list of the port's own is up: it has the keys.
        if (!key || g_letting_go || vcs::host_mod_input_captured()) return;
        letters_ready();
        g_open = true;
        g_sure = g_going = false;
        vcs::mod_input_capture(true);
        std::fprintf(stderr, "[mods] the list is open\n");
        draw();
        return;
    }
    // The pointer reaches the list through the menu navigator, which the PSP
    // layout does not run by itself.
    vcs::host_run_click_navigator(false);
    if (!g_going) {
        float u = 0.0f, v = 0.0f;
        static float last_u = -1.0f, last_v = -1.0f;
        if (vcs::mod_input_pointer(u, v) && (u != last_u || v != last_v)) {
            last_u = u;
            last_v = v;
            if (const int item = item_at(u * 480.0f, v * 272.0f); item >= 0) g_at = item;
        }
        const auto skips = [](int item) { return item == count() && !mods_changed(); };
        const int all = count() + 2;
        if ((down & kDown) != 0u) do g_at = (g_at + 1) % all; while (skips(g_at));
        if ((down & kUp) != 0u) do g_at = (g_at + all - 1) % all; while (skips(g_at));
        int chosen = -1;
        if (vcs::mod_input_take_click(u, v)) chosen = item_at(u * 480.0f, v * 272.0f);
        else if ((down & kCross) != 0u || (g_at < count() && (down & (kLeft | kRight)) != 0u)) chosen = g_at;
        if (chosen >= 0) {
            g_at = chosen;
            choose(chosen);
        } else if (key || (down & kCircle) != 0u) close();
        if (!g_open) return;
        if (skips(g_at)) g_at = 0;   // turned back: nothing to restart for
    }
    draw();
}

} // namespace mhfu
