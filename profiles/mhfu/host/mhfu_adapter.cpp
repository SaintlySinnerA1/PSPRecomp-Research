// Monster Hunter Freedom Unite (USA, ULUS-10391 v1.01): the game adapter
// (host/game_adapter.hpp). Addresses: README.md ("Camera and positions") and
// LEARNINGS.md.

#include "game_adapter.hpp"
#include "mhfu_slow.hpp"

#include "mhfu_camera.hpp"
#include "mhfu_controls.hpp"
#include "mhfu_item_bar.hpp"
#include "mhfu_key_caps.hpp"
#include "mhfu_menu_mouse.hpp"
#include "mhfu_model_viewer.hpp"
#include "mhfu_hle.hpp"
#include "mhfu_mods.hpp"
#include "mhfu_overlays.hpp"
#include "mhfu_photo.hpp"
#include "mhfu_village.hpp"
#include "mhfu_stage_edit.hpp"
#include "mhfu_map_look.hpp"
#include "mhfu_world.hpp"
#include "mhfu_canteen.hpp"
#include "mhfu_guild_board.hpp"
#include "mhfu_guild_host.hpp"
#include "mhfu_field.hpp"
#include "mhfu_roam.hpp"
#include "mhfu_roam_page.hpp"
#include "mhfu_asks_host.hpp"
#include "mhfu_lighting.hpp"
#include "mhfu_slots.hpp"
#include "mhfu_pack_host.hpp"
#include "mhfu_shelf.hpp"
#include "mod/mod_hooks.hpp"
#include "mod_render.hpp"
#include "psp_host_shared.hpp"

#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <map>
#include <cstring>

#ifndef PSPRECOMP_PROFILE_SOURCE_DIR
#define PSPRECOMP_PROFILE_SOURCE_DIR ""
#endif

namespace mhfu {
namespace {

using psprecomp::GuestMemory;

constexpr std::uint32_t kCodeBegin = 0x08804000u;
constexpr std::uint32_t kCodeEnd = 0x09D65580u;       // end of BOOT.BIN's image: overlay regions included
constexpr std::uint32_t kMainTextEnd = 0x08A40000u;   // main .text; no overlay region below it
constexpr std::uint32_t kActiveCamera = 0x089CBD04u;  // -> camera block (village and hunts)
constexpr std::uint32_t kCameraFov = 0x00u;           // float, degrees (30.0)
constexpr std::uint32_t kCameraEye = 0x20u;           // vec4
constexpr std::uint32_t kCameraTarget = 0x30u;        // vec4: the look-at point = the hunter
// Combat (LEARNINGS 2026-12-10, "Hunter and monster HP"); int16 fields.
constexpr std::uint32_t kHunter = 0x08A62D7Cu;        // -> the hunter object
constexpr std::uint32_t kHunterHp = 0x324u;         // the green bar
constexpr std::uint32_t kHunterPosition = 0x80u;     // x, y, z floats
constexpr std::uint32_t kHunterMaxHp = 0x45Eu;      // the bar's frame (100 at the start, up to 150)
// Ranged aim (see aim_at): followed-hunter fields, from Pokee (MIT).
constexpr std::uint32_t kFollowedHunter = 2692u;
constexpr std::uint32_t kWeaponClass = 488u;
constexpr std::uint32_t kFacing = 500u;
constexpr std::uint32_t kAimHeading = 800u;
constexpr std::uint32_t kMotionTime = 0x90u;   // a float: frames into the motion, back at its start when it is done again
constexpr std::uint32_t kAction = 804u;
constexpr std::uint32_t kAimPitch = 1662u;
constexpr std::uint16_t kBowgunAction = 1001u;  // drawn and standing; melee weapons use it too
// Bit 0x8 of the word at +1040 is set while the weapon is out (RAM diff of
// sheathed and drawn, standing and walking, Bone Shooter and the save's sword and shield,
// 2026-12-18; Pokee's bow code tests the same bit).
constexpr std::uint32_t kWeaponState = 1040u;
constexpr std::uint32_t kWeaponDrawnBit = 0x8u;
// Weapon classes (+488) measured in runs: 1 light bowgun (Bone Shooter),
// 4 sword and shield, 5 heavy bowgun, 10 bow.
constexpr std::int32_t kLightBowgunClass = 1;
constexpr std::int32_t kHeavyBowgunClass = 5;
constexpr std::int32_t kBowClass = 10;
constexpr std::uint16_t kBowActions = 1400u;
constexpr std::uint16_t kBowActionsEnd = 1500u;
constexpr std::uint32_t kWeaponJumpTable = 0x09C0C830u;
constexpr std::uint32_t kWeaponClasses = 11u;
constexpr std::uint32_t kBowCase = 0x09A8AF98u;
constexpr float kMuzzleHeight = 120.0f;  // above the hunter's position (the feet); a guess, checked by hits
constexpr std::uint32_t kMonsterList = 0x09C122B0u;   // -> block whose +0x1220 lists monsters
constexpr std::uint32_t kMonsterSlotsOffset = 0x1220u;
constexpr std::uint32_t kMonsterSlots = 20u;
constexpr std::uint32_t kMonsterHp = 0x2E4u;
constexpr std::uint32_t kMonsterPosition = 0x40u;     // x, y, z floats (+0x5D0: where it was last hit)
constexpr std::uint32_t kMonsterCarves = 0x54Fu;     // byte: carves left (Popo: 3 -> 1, then removed)
constexpr std::uint32_t kMonsterKind = 0x1E8u;       // byte: Popo 0x46
constexpr std::uint32_t kMonsterArea = 0x29Au;       // halfword: the stage it is in (area_id numbering; the Great Forest by night is over 255); big monsters move between areas
// The current area's collision ("HITS" block + 8) while a quest runs.
constexpr std::uint32_t kHitsPointer = 0x09D19A94u;
// The area's wall mesh: a second HITS block of the same layout (nearly all
// steep triangles; ivy faces are flags 0xA00/0xA01). Found 2026-12-11 in
// RAM dumps of areas 92, 93, 95, 96 (LEARNINGS).
constexpr std::uint32_t kWallHitsPointer = 0x09D19A90u;
constexpr std::uint32_t kHitsMagic = 0x53544948u;  // "HITS"
constexpr float kBoundsEdge = 0.0f;  // group-less triangles wider than this are scenery
// ... unless most of the area's floor has no group (the Jungle camp, 2026-12-11):
// there the ground itself is group-less and only the big planes (the sea
// floor spans the whole map) are scenery.
constexpr float kBoundsEdgeUngrouped = 3000.0f;

// The game's own block (GameSys): money, the saved hunter, the equipment box.
// Offsets from Pokee (MIT; THIRD_PARTY.md), checked in our RAM dumps
// (LEARNINGS 2026-12-10, "Test money and gear").
constexpr std::uint32_t kGameSysPointer = 0x089CC558u;
// Menus over the field (2026-12-18, RAM dumps in the village, a hunt and the
// bedroom): GameSys + 0x10 is 1 while the START menu is open, on a hunt and
// in the village alike. Off a hunt, the byte at [0x08A632C8] + 0x12F is 1
// while the hunter is free and something else in every box seen (0 START
// menu, 5 the item box and Yes/No prompts); on a hunt it stays 5.
constexpr std::uint32_t kStartMenuOpen = 0x10u;
constexpr std::uint32_t kVillageUi = 0x08A632C8u;
constexpr std::uint32_t kVillageUiMode = 0x12Fu;
constexpr std::uint32_t kZenny = 0x696F0u;            // u32
constexpr std::uint32_t kQuestClearBits = 0x4448u;  // quest-clear bitfield in GameSys (see apply_test_quest_clear)
constexpr std::uint32_t kPouch = 0x6AEA6u;            // 24 x (u16 item id, u16 count); ids index text table 1
constexpr std::uint32_t kPouchSlots = 24u;
constexpr std::uint32_t kBox = 0x3428u;        // Item Box: 1000 x (u16 id, u16 count), in the save
constexpr std::uint32_t kBoxSlots = 1000u;
// Quest time left, frames at 30/s counting down: *(0x08A62D9C)+0x10 and
// *(0x089CBD0C)+0x558 (the same value twice).
constexpr std::uint32_t kQuestTimerObject = 0x08A62D9Cu;
constexpr std::uint32_t kQuestTimer = 0x10u;
constexpr std::uint32_t kQuestTimerObject2 = 0x089CBD0Cu;
constexpr std::uint32_t kQuestTimer2 = 0x558u;
// Worn: 6 x 12 bytes (weapon, legs, head, chest, arms, waist) in the saved
// hunter (+0x4C0, after its name at +0x4A0) and the hunter record (+0x60),
// which the game refreshes from the saved one.
constexpr std::uint32_t kWornSlots = 0x4C0u;
constexpr std::uint32_t kWornRecordSlots = 0x60u;
constexpr std::uint32_t kEquipmentBox = 0x548u;       // 1000 x 12 bytes
constexpr std::uint32_t kEquipmentBoxSlots = 1000u;
// A slot: u8 used (1), u8 kind (0 legs, 1 head, 2 chest, 3 arms, 4 waist,
// 5 blademaster weapon, 6 gunner weapon), u16 id, 8 bytes (zero: no
// decorations). Data: weapons 24-byte records from 0x0895A0EC (raw attack
// u16 at +10), armor 40-byte records (defense u8 at +8).
// "best" (by those fields): the strongest Sword and Shield, Shining Wyvern
// Blade (471, raw 240), and White Fatalis Z (defense 104 a piece).
struct GearPiece { std::uint8_t kind; std::uint16_t id; };
constexpr GearPiece kBestGear[] = {{5, 471}, {0, 359}, {1, 374}, {2, 358}, {3, 352}, {4, 350}};

bool in_ram(std::uint32_t p) { return p >= 0x08800000u && p < 0x0A000000u; }

// The START menu under the mouse (2026-12-19, RAM dumps menu_ram, menu_page,
// menu_sub; a write of one byte, run menu_pokeB, moves the green bar and its
// help text at once). [0x08BF3190] is the menu's block: + 0xDE8 is the
// selected row counted over both pages (page 1 rows 0..6, page 2 rows 7..12;
// page 2's seventh line is an empty dash), + 0xDE4 is 1 while a screen the
// menu opened (the pouch, combine...) is up. On the 1440x816 picture the rows
// are 48 px high from y 192, x 1050..1405; the page arrows sit at y 140..185,
// x 1035..1075 and 1378..1418.
constexpr std::uint32_t kStartMenuBlock = 0x08BF3190u;
constexpr std::uint32_t kStartMenuScreen = 0xDE4u;
constexpr std::uint32_t kStartMenuRow = 0xDE8u;
// + 0x2C8 holds the same row while the menu itself is up (screens it opens
// reuse it), and it is the one a confirm reads: writing only + 0xDE8 moved
// the bar, yet a click opened the row selected before (the person's play).
constexpr std::uint32_t kStartMenuConfirmRow = 0x2C8u;
constexpr int kStartMenuPageRows = 7;
GuestMemory *g_vblank_memory = nullptr;  // set for the length of on_vblank

// The item box's grid, ten by ten, in the house and in the hall (found
// 2026-12-24 by moving it: right, right, down, left, R = 0, 1, 2, 12, 11, 111).
// Its cursor is a pulsing frame, so it is not looked for in the picture.
// The equipment's grid is its twin (2026-12-30): kBoxGridOpen 2 instead of 1, and
// its cursor is the halfword after the items'. The game keeps both, so the two read
// as one word are out of range once somebody has been at the equipment.
// kBoxGridTaking there: 1 the list before it, 0x101 the grid, 0x10101 "Confirm, Cancel"
// for the marked piece (its top byte is 1 from the first change of gear on, at the items
// too); and kEquipSkills is 1 while the skills take the right half.
constexpr std::uint32_t kBoxGridOpen = 0x09B1A978u, kBoxGridTaking = 0x09B1A980u, kBoxGridCursor = 0x09B1A988u, kEquipSkills = 0x09B1A9A5u, kBoxNotice = 0x09B1A9A4u;

// The box's equipment sets (2026-12-30): kBoxGridOpen has bit 4 (the 2 beside it goes
// after one step back), and kSetScreen 1 to put one on,
// 2 to change one, 3 to keep what is worn as one. kSetStep, the byte after
// kBoxGridTaking's two: 0 which set, 1 its parts (when changing) or Yes/No, 2 the
// list for a part (kBoxGridOpen + 8 with its info beside it), above that Yes/No again. lobby_task's 0x09AE0500 reads them;
// the list's rows are 0x09AEA658's count: pieces of that kind in the box.
constexpr std::uint32_t kSetScreen = 0x09B1A97Fu, kSetStep = 0x09B1A982u, kSetAnswer = 0x09B1A98Fu, kSetPart = 0x09B1A9C8u, kSetListRow = 0x09B1A9CAu,
                        kSetPage = 0x09B1A99Cu, kBoxLine = 0x09B1A97Eu, kBoxSorts = 0x09B1A9A7u;
std::uint32_t set_list_rows(GuestMemory &m, std::uint32_t part) {
    constexpr std::uint8_t kinds[] = {5, 1, 2, 3, 4, 0};   // weapon (6: a gunner's), head, chest, arms, waist, legs
    const std::uint32_t sys = m.aot_load32(kGameSysPointer);
    if (!in_ram(sys) || part >= std::size(kinds)) return 0u;
    std::uint32_t rows = 0u;
    for (std::uint32_t i = 0; i < kEquipmentBoxSlots; ++i) {
        const std::uint32_t slot = sys + kEquipmentBox + i * 12u, kind = m.aot_load8(slot + 1u);
        if (m.aot_load8(slot) != 0u && m.aot_load16(slot + 2u) != 0u && (part == 0u ? kind == 5u || kind == 6u : kind == kinds[part])) ++rows;
    }
    return rows;
}
std::uint32_t equipment_set_pointer(GuestMemory &m, float x, float y, bool click) {
    constexpr std::uint32_t kLeft = 0x0080u, kRight = 0x0020u, kCross = 0x4000u;
    const std::uint32_t screen = m.aot_load8(kSetScreen), step = m.aot_load8(kSetStep);
    if (screen < 1u || screen > 3u || step > 6u) return vcs::kMenuPointerUnknown;
    if (step == 0u) {
        if (y >= 16.0f && y < 66.0f && x >= 670.0f && x < 730.0f) return click ? kLeft : 0u;
        if (y >= 16.0f && y < 66.0f && x >= 1380.0f) return click ? kRight : 0u;
        return click && m.aot_load8(kSetPage) < 2u && x >= 680.0f && y >= 66.0f && y < 430.0f ? kCross : 0u;   // the set itself
    }
    if (screen != 2u || step > 2u) {
        const int answer = y < 160.0f || y >= 214.0f ? -1 : x >= 230.0f && x < 350.0f ? 0 : x >= 380.0f && x < 480.0f ? 1 : -1;
        if (answer < 0) return 0u;
        m.aot_store8(kSetAnswer, static_cast<std::uint8_t>(answer));
        return click ? kCross : 0u;
    }
    if (step == 1u) {
        if (m.aot_load8(kSetPage) >= 2u) return 0u;   // the skills lie over the parts
        const int part = static_cast<int>(std::floor((y - 75.0f) / 48.0f));
        if (x < 690.0f || part < 0 || part > 6) return 0u;   // the seventh is "Register"
        m.aot_store8(kSetPart, static_cast<std::uint8_t>(part));
        return click ? kCross : 0u;
    }
    if (y >= 260.0f && y < 306.0f) {
        if (x >= 400.0f && x < 465.0f) return click ? kLeft : 0u;
        if (x >= 590.0f && x < 655.0f) return click ? kRight : 0u;
    }
    if ((m.aot_load8(kBoxGridOpen) & 8u) != 0u && y >= 750.0f && y < 802.0f) {   // the piece's pages
        if (x >= 1125.0f && x < 1232.0f) return click ? 0x0100u : 0u;
        if (x >= 1296.0f && x < 1410.0f) return click ? 0x0200u : 0u;
    }
    const int line = static_cast<int>(std::floor((y - 315.0f) / 60.0f));
    if (x >= 655.0f || line < 0 || line > 6) return 0u;
    const std::uint32_t row = m.aot_load16(kSetListRow) / 7u * 7u + static_cast<std::uint32_t>(line);
    if (row >= set_list_rows(m, m.aot_load8(kSetPart))) return 0u;
    m.aot_store16(kSetListRow, static_cast<std::uint16_t>(row));
    return click ? kCross : 0u;
}

std::uint32_t box_grid_pointer(GuestMemory &m, float u, float v, bool click) {
    // PSPRECOMP_MHFU_BOX_MOUSE=0: the pointer does nothing on the grid (a control).
    static const bool on = [] { const char *e = std::getenv("PSPRECOMP_MHFU_BOX_MOUSE"); return e == nullptr || *e != '0'; }();
    if (!on || std::strstr(mhfu::resident_overlay(0), "lobby_task") == nullptr) return vcs::kMenuPointerUnknown;
    const std::uint32_t which = m.aot_load32(kBoxGridOpen);
    if ((which & 4u) != 0u && m.aot_load16(kBoxGridTaking) == 0x101u) return equipment_set_pointer(m, u * 1440.0f, v * 816.0f, click);
    const std::uint32_t taking = m.aot_load32(kBoxGridTaking) & 0xFFFFFFu, line = m.aot_load8(kBoxLine);
    // "Arrange Items" and "Sell Item" (lines 4 and 5 of the box's menu) have two lines of
    // their own first, items (kSetScreen 0) or equipment (1), and show both in the items' grid.
    const bool two_lines = line == 4u || line == 5u;
    // The same numbers, but the armour's colours: no grid.
    if (which == 2u && m.aot_load8(kSetScreen) != 0u) return vcs::kMenuPointerUnknown;
    // "Sort?" lies over the grid and hears its buttons first: a square would say Yes.
    if (m.aot_load8(kBoxSorts) != 0u) return vcs::kMenuPointerUnknown;
    const bool asks = which == 2u && taking == 0x10101u;
    if (which == 0u && line == 0u && taking == 0x10001u) {   // how many to put in
        const float x = u * 1440.0f, y = v * 816.0f;
        if (!click || x < 1302.0f || x >= 1380.0f || y < 622.0f || y >= 764.0f) return 0u;
        return y < 672.0f ? 0x0010u : y < 716.0f ? 0x4000u : 0x0040u;
    }
    const bool how_many = (line == 5u && taking == 0x10101u) || (line == 1u && (taking & 0xFFFFu) == 0x201u);   // to sell; to take out (the third byte: into which slot was asked first)
    const bool price = line == 5u && taking == 0x20101u, info = two_lines && m.aot_load8(kEquipSkills) >= 2u;
    // "You are wearing that" waits for cross over the grid that sells, and nothing else is heard.
    if (which == 1u && line == 5u && m.aot_load8(kBoxNotice) < 0x80u) return click ? 0x4000u : 0u;
    if (which == 1u && (how_many || price || info)) {
        const float x = u * 1440.0f, y = v * 816.0f;
        if (info) {   // what it says about a piece hides the grid; left and right turn its pages
            if (!click || y < 616.0f || y >= 668.0f) return 0u;
            return x >= 1170.0f && x < 1245.0f ? 0x0080u : x >= 1335.0f && x < 1410.0f ? 0x0020u : 0u;
        }
        if (price) {
            const int answer = y < 212.0f || y >= 262.0f ? -1 : x >= 230.0f && x < 350.0f ? 0 : x >= 380.0f && x < 495.0f ? 1 : -1;
            if (answer < 0) return 0u;
            m.aot_store8(kSetAnswer, static_cast<std::uint8_t>(answer));
            return click ? 0x4000u : 0u;
        }
        if (!click || x < 672.0f || x >= 750.0f || y < 112.0f || y >= 264.0f) return 0u;
        return y < 164.0f ? 0x0010u : y < 212.0f ? 0x4000u : 0x0040u;   // the arrow, the number, the arrow
    }
    const bool items = two_lines ? taking == 0x101u || (line == 4u && taking == 0x10101u) : line == 2u ? taking == 0x101u || taking == 0x201u : (line == 1u ? taking & 0xFFFFu : taking) == 1u;   // 2 combines: the first thing, the second
    if (!(which == 1u && items) && !(which == 2u && taking == 0x101u) && !asks) return vcs::kMenuPointerUnknown;
    const std::uint32_t cursor = kBoxGridCursor + (which == 2u || (two_lines && m.aot_load8(kSetScreen) == 1u) ? 2u : 0u), now = m.aot_load16(cursor);
    if (now >= 1000u) return vcs::kMenuPointerUnknown;
    const float x = u * 1440.0f, y = v * 816.0f;
    if (which == 2u) {
        const int column = static_cast<int>(std::floor((x - 32.0f) / 60.0f)), row = static_cast<int>(std::floor((y - 263.0f) / 48.0f));
        const bool square = column >= 0 && column <= 9 && row >= 0 && row <= 9;
        if (asks) {   // the piece once more, or the word, puts it on; anything else is no answer
            if (y >= 120.0f && y < 170.0f && x >= 470.0f && x < 645.0f) return click ? 0x2000u : 0u;
            const bool yes = (y >= 120.0f && y < 170.0f && x >= 310.0f && x < 470.0f) || (square && now % 100u == static_cast<std::uint32_t>(row * 10 + column));
            return click && yes ? 0x4000u : 0u;
        }
        if (y >= 212.0f && y < 260.0f) {   // the page's arrows: triangle with L or R
            if (x >= 34.0f && x < 256.0f) return click ? 0x1100u : 0u;
            if (x >= 420.0f && x < 632.0f) return click ? 0x1200u : 0u;
        }
        if (m.aot_load8(kEquipSkills) == 1u && y >= 16.0f && y < 66.0f) {   // the arrows over the skills
            if (x >= 670.0f && x < 775.0f) return click ? 0x0100u : 0u;
            if (x >= 1345.0f) return click ? 0x0200u : 0u;
        }
        if (m.aot_load8(kEquipSkills) == 0u && ((y >= 306.0f && y < 362.0f) || (y >= 684.0f && y < 740.0f))) {   // the arrows of what it says about them
            if (x >= 1138.0f && x < 1232.0f) return click ? 0x0100u : 0u;
            if (x >= 1306.0f && x < 1420.0f) return click ? 0x0200u : 0u;
        }
        if (!square) return 0u;
        m.aot_store16(cursor, static_cast<std::uint16_t>(now / 100u * 100u + static_cast<std::uint32_t>(row * 10 + column)));
        return click ? 0x4000u : 0u;
    }
    if (y >= 38.0f && y < 84.0f) {   // the page's arrows
        if (x >= 800.0f && x < 930.0f) return click ? 0x0100u : 0u;
        if (x >= 1035.0f && x < 1165.0f) return click ? 0x0200u : 0u;
    }
    const int column = static_cast<int>(std::floor((x - 820.0f) / 57.0f)), row = static_cast<int>(std::floor((y - 117.0f) / 60.0f));
    if (column < 0 || column > 9 || row < 0 || row > 9) return 0u;
    m.aot_store16(cursor, static_cast<std::uint16_t>(now / 100u * 100u + static_cast<std::uint32_t>(row * 10 + column)));
    return click ? 0x4000u : 0u;
}

std::uint32_t start_menu_pointer(float u, float v, bool click) {
    constexpr std::uint32_t kLeft = 0x0080u, kRight = 0x0020u, kCross = 0x4000u;
    GuestMemory *m = g_vblank_memory;
    if (m == nullptr) return vcs::kMenuPointerUnknown;
    if (const std::uint32_t box = box_grid_pointer(*m, u, v, click); box != vcs::kMenuPointerUnknown) return box;
    const std::uint32_t sys = m->aot_load32(kGameSysPointer);
    if (!in_ram(sys) || m->aot_load8(sys + kStartMenuOpen) == 0u)
        return mhfu::menu_mouse_pointer(*m, u * 480.0f, v * 272.0f, click) ? 0u : vcs::kMenuPointerUnknown;
    const std::uint32_t menu = m->aot_load32(kStartMenuBlock);
    if (!in_ram(menu) || m->aot_load8(menu + kStartMenuScreen) != 0u)
        return mhfu::menu_mouse_pointer(*m, u * 480.0f, v * 272.0f, click) ? 0u : vcs::kMenuPointerUnknown;
    const int now = m->aot_load8(menu + kStartMenuRow);
    if (now >= 2 * kStartMenuPageRows) return vcs::kMenuPointerUnknown;
    const float x = u * 1440.0f, y = v * 816.0f;
    if (y >= 140.0f && y < 186.0f) {
        if (x >= 1030.0f && x < 1080.0f) return click ? kLeft : 0u;
        if (x >= 1374.0f && x < 1422.0f) return click ? kRight : 0u;
    }
    if (x < 1040.0f || x > 1410.0f || y < 192.0f) return 0u;
    const int line = static_cast<int>((y - 192.0f) / 48.0f);
    const int page = now / kStartMenuPageRows;
    if (line >= kStartMenuPageRows || (page == 1 && line == kStartMenuPageRows - 1)) return 0u;
    const int row = page * kStartMenuPageRows + line;
    m->aot_store8(menu + kStartMenuRow, static_cast<std::uint8_t>(row));
    m->aot_store8(menu + kStartMenuConfirmRow, static_cast<std::uint8_t>(row));
    return click ? kCross : 0u;
}

// The hunter object, or 0 when there is none (title screen, a max HP out of
// the game's 50..200 range means the pointer is not the hunter yet).
std::uint32_t hunter_object(GuestMemory &m) {
    const std::uint32_t hunter = m.aot_load32(kHunter);
    if (!in_ram(hunter)) return 0u;
    const auto max_hp = static_cast<std::int16_t>(m.aot_load16(hunter + kHunterMaxHp));
    return max_hp >= 50 && max_hp <= 200 ? hunter : 0u;
}

// Live monster objects: each starts with its method table, which lies in the
// module image.
std::vector<std::uint32_t> monster_objects(GuestMemory &m) {
    std::vector<std::uint32_t> out;
    const std::uint32_t list = m.aot_load32(kMonsterList);
    if (!in_ram(list)) return out;
    for (std::uint32_t i = 0; i < kMonsterSlots; ++i) {
        const std::uint32_t monster = m.aot_load32(list + kMonsterSlotsOffset + i * 4u);
        const std::uint32_t methods = in_ram(monster) ? m.aot_load32(monster) : 0u;
        if (methods >= kCodeBegin && methods < kCodeEnd) out.push_back(monster);
    }
    return out;
}

class MhfuAdapter final : public host::GameAdapter {
public:
    const char *id() const override { return "mhfu"; }
    const char *title() const override { return "Monster Hunter Freedom Unite"; }
    const char *exe_name() const override { return "MHFUNative"; }
    std::vector<std::string> required_game_files() const override {
        return {"PSP_GAME/USRDIR/DATA.BIN", "PSP_GAME/SYSDIR/BOOT.BIN"};
    }
    host::WorldConventions world() const override {
        return {0.0f, true, true, "not measured yet (docs/STANDARDS.md)"};
    }
    host::AddressRange code_range() const override { return {kCodeBegin, kCodeEnd}; }
    // Main module only: overlay code is swapped at runtime.
    host::AddressRange hook_range() const override { return {kCodeBegin, kMainTextEnd}; }
    const char *profile_source_dir() const override { return PSPRECOMP_PROFILE_SOURCE_DIR; }

    std::uint32_t capabilities() const override {
        return host::kCapPlayer | host::kCapCamera | host::kCapHealth | host::kCapActors | host::kCapWorldMesh |
               host::kCapGather | host::kCapLandmarks | host::kCapArea | host::kCapAim | host::kCapTeleport | host::kCapSlainCount;
    }

    // ---- Ranged aim (kCapAim) ----------------------------------------------
    // Fields of the hunter the camera follows, *(*0x089CBD04 + 2692), from
    // Pokee (MIT; THIRD_PARTY.md), camera/game_camera.cpp:
    // - +488 byte: the weapon class (the switch at 0x09A8AF98 over the table
    //   at 0x09C0C830 picks the bow's handler; its index is the bow).
    // - +500: the body facing, low 16 bits of the word, 65536 per turn.
    // - +800 halfword: the aim heading (bowguns), same units.
    // - +804 halfword: the action; 1001 while a bowgun is drawn (its aim
    //   function runs every frame); the bow aims in 1400..1499.
    // - +1662 signed byte: the aim pitch, -100..100; the aim camera turns it
    //   into the angle (p + 100) * 34 - 2816 (65536 per turn).
    // The bot writes the heading, the facing and the pitch every frame
    // while the weapon is up, so the game's own aim and shot code fires
    // where it points (LEARNINGS 2026-12-16, "Ranged aim bot").
    bool player_weapon(Weapon &out) const override {
        if (runtime_ == nullptr) return false;
        GuestMemory &m = runtime_->memory();
        const std::uint32_t hunter = followed_hunter(m);
        if (hunter == 0u) return false;
        out.type = m.aot_load8(hunter + kWeaponClass);
        const std::uint16_t action = m.aot_load16(hunter + kAction);
        const std::int32_t bow = bow_class(m);
        const bool bow_up = out.type == bow && action >= kBowActions && action < kBowActionsEnd;
        // (Until 2026-12-18 any class seen in action 1001 counted as ranged;
        // the sword and shield stands in 1001 too.)
        const bool bowgun = out.type == kLightBowgunClass || out.type == kHeavyBowgunClass;
        out.ranged = out.type == bow || bowgun;
        out.aiming = bow_up || (action == kBowgunAction && bowgun);
        return true;
    }
    // Moves the hunter (test bots only: PSPRECOMP_HUNT_WARP). The object
    // holds its position three times (+0x80, and +0x240 / +0x250, the last
    // frame's, which collision sweeps from): writing +0x80 alone, the game
    // put the hunter back within a frame (2026-12-16, RAM dump in Tower 129).
    bool teleport(const host::Vec3 &to) override {
        if (runtime_ == nullptr) return false;
        GuestMemory &m = runtime_->memory();
        const std::uint32_t hunter = hunter_object(m);
        if (hunter == 0u) return false;
        for (const std::uint32_t at : {kHunterPosition, 0x240u, 0x250u}) {
            m.aot_store32(hunter + at, std::bit_cast<std::uint32_t>(to.x));
            m.aot_store32(hunter + at + 4u, std::bit_cast<std::uint32_t>(to.y));
            m.aot_store32(hunter + at + 8u, std::bit_cast<std::uint32_t>(to.z));
        }
        return true;
    }

    bool aim_at(const host::Vec3 &point, bool &pitch_clamped) override {
        pitch_clamped = false;
        Weapon weapon;
        if (!player_weapon(weapon) || !weapon.aiming) return false;
        host::Vec3 me;
        if (!player_position(me)) return false;
        GuestMemory &m = runtime_->memory();
        const std::uint32_t hunter = followed_hunter(m);
        const float dx = point.x - me.x, dz = point.z - me.z;
        const float dy = point.y - (me.y + kMuzzleHeight);
        const float flat = std::max(1.0f, std::hypot(dx, dz));
        constexpr float kTurn = 65536.0f / 6.28318530718f;
        // Facing 0 looks along +z and grows toward +x; a positive pitch
        // aims up (checked: bow kills on the ground, Remobras shot 600
        // units overhead; LEARNINGS 2026-12-16).
        const auto yaw = static_cast<std::uint16_t>(static_cast<std::int32_t>(std::lround(std::atan2(dx, dz) * kTurn)) & 0xFFFF);
        const float pitch_units = std::atan2(dy, flat) * kTurn;
        const float wanted = (pitch_units + 2816.0f) / 34.0f - 100.0f;
        const float pitch = std::clamp(wanted, -100.0f, 100.0f);
        pitch_clamped = pitch != wanted;
        m.aot_store16(hunter + kAimHeading, yaw);
        m.aot_store16(hunter + kFacing, yaw);  // the low half of the word (little-endian)
        m.aot_store8(hunter + kAimPitch, static_cast<std::uint8_t>(static_cast<std::int8_t>(std::lround(pitch))));
        static const std::uint64_t log_every = [] {
            const char *t = std::getenv("PSPRECOMP_MHFU_AIM_LOG");
            return t != nullptr ? std::strtoull(t, nullptr, 0) : 0ull;
        }();
        static std::uint64_t calls = 0u;
        if (log_every != 0u && calls++ % log_every == 0u)
            std::cerr << "[aim] class " << weapon.type << " action " << m.aot_load16(hunter + kAction) << " me (" << me.x
                      << "," << me.y << "," << me.z << ") at (" << point.x << "," << point.y << "," << point.z
                      << ") yaw " << yaw << " pitch " << pitch << (pitch_clamped ? " (clamped)" : "") << "\n";
        return true;
    }
    bool player_yaw(float &out) const override {
        if (runtime_ == nullptr) return false;
        GuestMemory &m = runtime_->memory();
        const std::uint32_t hunter = followed_hunter(m);
        if (hunter == 0u) return false;
        out = static_cast<float>(m.aot_load16(hunter + kFacing)) * 6.28318530718f / 65536.0f;
        return true;
    }

    // The area's gather list (Pokee, MIT; LEARNINGS 2026-12-10 "Gathering"):
    // the object at 0x08A62D9C keeps one list per stage of the map (its word
    // at +96 the table, +80 added to each entry); the map's stage ids are the
    // 8-byte entry (count, halfword ids) of 0x09CE4808 picked by the byte at
    // GameSys + 0x6AF10; the hunter's stage is the halfword at the followed
    // hunter (*(*0x089CBD04 + 2692)) + 0x29A. Records are 24 bytes until
    // x = -1: x y z radius floats, u16 id, u16 uses left, kind in the halfword at +20 (0
    // plant, 3 mining, 4 bugs; 0xFF: none).
    bool gather_points(std::vector<host::GatherPoint> &out) const override {
        out.clear();
        if (runtime_ == nullptr) return false;
        GuestMemory &m = runtime_->memory();
        const std::uint32_t sys = m.aot_load32(kGameSysPointer);
        const std::uint32_t object = m.aot_load32(0x08A62D9Cu);
        const std::uint32_t camera = m.aot_load32(kActiveCamera);
        if (!in_ram(sys) || !in_ram(object) || !in_ram(camera)) return false;
        const std::uint32_t followed = m.aot_load32(camera + 2692u);
        if (!in_ram(followed)) return false;
        const std::uint16_t stage = m.aot_load16(followed + 0x29Au);
        const std::uint32_t entry = 0x09CE4808u + m.aot_load8(sys + 0x6AF10u) * 8u;
        const auto count = static_cast<std::int32_t>(m.aot_load32(entry));
        const std::uint32_t ids = m.aot_load32(entry + 4u);
        if (count <= 0 || count > 32 || !in_ram(ids)) return false;
        std::int32_t index = -1;
        for (std::int32_t i = 0; i < count && index < 0; ++i)
            if (m.aot_load16(ids + static_cast<std::uint32_t>(i) * 2u) == stage) index = i;
        if (index < 0) return false;
        const std::uint32_t areas = m.aot_load32(object + 96u);
        if (!in_ram(areas)) return false;
        const std::uint32_t base = m.aot_load32(areas + static_cast<std::uint32_t>(index) * 4u);
        if (base == 0u) return true;  // no gathering in this stage
        const std::uint32_t list = base + m.aot_load32(object + 80u);
        if (!in_ram(list) && list < vcs::mod::kModMemoryBase) return false;   // a pack's: ours is the longer list (mhfu_pack_host.cpp)
        for (std::uint32_t i = 0; i < 64u; ++i) {
            const std::uint32_t r = list + i * 24u;
            const float x = std::bit_cast<float>(m.aot_load32(r));
            if (x == -1.0f) break;
            const std::uint16_t kind = m.aot_load16(r + 20u);
            if (kind == 0xFFu || m.aot_load16(r + 22u) == 0xFFu) continue;
            host::GatherPoint p;
            p.position = {x, std::bit_cast<float>(m.aot_load32(r + 4u)), std::bit_cast<float>(m.aot_load32(r + 8u))};
            p.radius = std::bit_cast<float>(m.aot_load32(r + 12u));
            p.kind = kind == 0u ? host::GatherPoint::Kind::Plant
                     : kind == 3u ? host::GatherPoint::Kind::Mining
                     : kind == 4u ? host::GatherPoint::Kind::Bug : host::GatherPoint::Kind::Other;
            p.id = m.aot_load16(r + 16u);
            p.type = kind;
            p.uses_left = m.aot_load16(r + 18u);  // counts down per gather
            out.push_back(p);
        }
        return true;
    }

    // The stage id of the area the hunter is in (98 = Snowy Mountains camp).
    // Slain this quest, a halfword per kind from 0x09A0619C. RAM dumps every
    // 250 vblanks across the first kills (2026-12-16): kind 25 went
    // 0, 1, 2, 3 at 0x09A061CE and Hermitaurs (66) at 0x09A06220, 82 bytes
    // = 41 kinds further on; no other byte followed the kills.
    bool slain_count(std::int32_t kind, std::int32_t &out) const override {
        if (runtime_ == nullptr || kind < 0 || kind >= 256) return false;
        out = runtime_->memory().aot_load16(0x09A0619Cu + static_cast<std::uint32_t>(kind) * 2u);
        return true;
    }

    bool area_id(std::int32_t &out) const override {
        if (runtime_ == nullptr) return false;
        GuestMemory &m = runtime_->memory();
        const std::uint32_t camera = m.aot_load32(kActiveCamera);
        if (!in_ram(camera)) return false;
        const std::uint32_t followed = m.aot_load32(camera + 2692u);
        if (!in_ram(followed)) return false;
        out = m.aot_load16(followed + 0x29Au);
        return true;
    }

    // Hunters climb ledges up to about two body heights by running into
    // them (Snowy Mountains is built from 200- and 300-unit ledges) and drop
    // from any height without harm. Values from the nav probe and play tests.
    bool movement_limits(MovementLimits &out) const override {
        out.climb = 0.0f;  // walking into a 200-unit ledge does not climb it (play test)
        out.drop = 1500.0f;
        // ... but standing, then circle toward it does (LEARNINGS 2026-12-10;
        // the Jungle 113 ledge to the exit to 117 is 216 high, 2026-12-11).
        // 320: area 1's second ledge rises 300, 92's about 300 (2026-12-11).
        out.climb_action = 320.0f;
        out.climb_button = 0x2000u;
        // 40, not the default 60: the terraces in area 2 and the ledges in 92
        // are too narrow to keep 60 from both edges (no route at 60).
        out.agent_radius = 40.0f;
        return true;
    }

    // Exits and spots (LEARNINGS 2026-12-10 "Area exits"). The loaded stage
    // object is *(*(0x09A4F1A0)); its method +40 is `lui v0; jr ra; addiu v0`
    // returning the area's table (Pokee): +16 the spot list, +62 its count
    // (s8), 24-byte spots (+2 type u16, x y z radius floats); +48 the exit
    // list, +61 its count, 52-byte exits (+0 the stage it leads to, x y z
    // radius, +20 height, +36 arrival x y z, +48 facing).
    bool landmarks(std::vector<host::Landmark> &out) const override {
        out.clear();
        if (runtime_ == nullptr) return false;
        GuestMemory &m = runtime_->memory();
        const std::uint32_t quest = m.aot_load32(0x09A4F1A0u);
        if (!in_ram(quest)) return false;
        const std::uint32_t stage = m.aot_load32(quest);
        if (!in_ram(stage)) return false;
        const std::uint32_t vtable = m.aot_load32(stage);
        if (!in_ram(vtable)) return false;
        const std::uint32_t method = m.aot_load32(vtable + 40u);
        if (!in_ram(method)) return false;
        const std::uint32_t high = m.aot_load32(method), low = m.aot_load32(method + 8u);
        if ((high & 0xFFFF0000u) != 0x3C020000u || m.aot_load32(method + 4u) != 0x03E00008u ||
            (low & 0xFFFF0000u) != 0x24420000u)
            return false;
        const std::uint32_t table = (high << 16u) + static_cast<std::uint32_t>(static_cast<std::int16_t>(low & 0xFFFFu));
        if (!in_ram(table)) return false;
        const auto f = [&](std::uint32_t a) { return std::bit_cast<float>(m.aot_load32(a)); };
        const std::uint32_t spots = m.aot_load32(table + 16u);
        const auto spot_count = static_cast<std::int8_t>(m.aot_load8(table + 62u));
        for (std::int32_t i = 0; in_ram(spots) && i < spot_count; ++i) {
            const std::uint32_t r = spots + static_cast<std::uint32_t>(i) * 24u;
            host::Landmark l;
            l.kind = host::Landmark::Kind::Spot;
            l.game_type = m.aot_load16(r + 2u);
            l.position = {f(r + 4u), f(r + 8u), f(r + 12u)};
            l.radius = f(r + 16u);
            l.facing = static_cast<float>(m.aot_load16(r + 20u)) * 6.2831853f / 65536.0f;
            out.push_back(l);
        }
        std::uint32_t exits = m.aot_load32(table + 48u);
        std::uint32_t exit_count = m.aot_load8(table + 61u);
        // The Tower's areas 130, 129 and 128 (stage ids) have a null exit
        // pointer and count 0, yet the game takes their exits. Their records
        // sit right before the table, two sets back to back (identical in 130
        // and 129; in 128 the east exit leads to 127 in one and 125 in the
        // other). RAM dumps in all three, 2026-12-16; an area whose table
        // does point at its exits has no records there. When the table lists
        // no exits, read the records before it while they look like exits.
        // The Desert camp (stage 089) keeps them right after its spots
        // instead: three records at one exit, to 90, 91 and 82 (RAM dump in
        // the camp, 2026-12-16). Those are read when none lie before.
        const auto looks_like_exit = [&](std::uint32_t r) {
            const std::uint32_t to = m.aot_load32(r);
            const float radius = f(r + 16u), height = f(r + 20u), x = f(r + 4u), z = f(r + 12u);
            return to != 0u && to < 1024u && radius > 0.0f && radius < 5000.0f && height > 0.0f && height < 10000.0f && x > -30000.0f &&
                   x < 30000.0f && z > -30000.0f && z < 30000.0f;
        };
        if (!in_ram(exits) || exit_count == 0u) {
            std::uint32_t before = 0u;
            while (before < 16u && in_ram(table - (before + 1u) * 52u) && looks_like_exit(table - (before + 1u) * 52u)) ++before;
            if (before > 0u) {
                exits = table - before * 52u;
                exit_count = before;
            } else if (in_ram(spots) && spot_count >= 0) {
                const std::uint32_t after = spots + static_cast<std::uint32_t>(spot_count) * 24u;
                std::uint32_t n = 0u;
                while (n < 16u && in_ram(after + n * 52u) && after + (n + 1u) * 52u <= table && looks_like_exit(after + n * 52u)) ++n;
                if (n > 0u) {
                    exits = after;
                    exit_count = n;
                }
            }
        }
        for (std::uint32_t i = 0; in_ram(exits) && i < exit_count && i < 16u; ++i) {
            const std::uint32_t r = exits + i * 52u;
            host::Landmark l;
            l.kind = host::Landmark::Kind::Exit;
            // The Desert lists extra records with a flag in the upper half
            // (0x1008F, 0x10092) placed off the map (20000,-9500): not exits
            // the hunter can take (2026-12-12).
            if ((m.aot_load32(r) & 0xFFFF0000u) != 0u) continue;
            l.to_area = static_cast<std::int32_t>(m.aot_load32(r));
            l.position = {f(r + 4u), f(r + 8u), f(r + 12u)};
            l.radius = f(r + 16u);
            l.arrival = {f(r + 36u), f(r + 40u), f(r + 44u)};
            const bool repeat = std::any_of(out.begin(), out.end(), [&](const host::Landmark &o) {
                return o.kind == host::Landmark::Kind::Exit && o.to_area == l.to_area && o.position.x == l.position.x &&
                       o.position.z == l.position.z;
            });
            if (!repeat) out.push_back(l);
        }
        widen_exits_to_pads(out);
        return true;
    }

    // The exit record holds a circle (radius, then a height), but the game
    // leaves the area when the hunter steps on the exit's floor pad: floor
    // triangles with the high flag bit (0x80010b00 ...), often a box that
    // reaches past the circle (area 93's exit to 100: circle r 1000 around
    // (12500, 4500), pad x 11550..13043, z 3751..5324; measured 2026-12-11).
    // Widen each exit's radius to cover the pad vertices nearest to it, so
    // walkers keeping off exits keep off the whole pad.
    void widen_exits_to_pads(std::vector<host::Landmark> &marks) const {
        // After an area change the exits switch at once but the new mesh
        // loads later: drop the old pads and wait for a new mesh revision.
        auto &pads = pad_cache_;
        if (mhfu::overlay_changes() != pads.overlay_changes) {
            pads.overlay_changes = mhfu::overlay_changes();
            pads.stale_revision = pads.revision;
            pads.revision = ~0ull - 1u;  // take the next mesh read
            pads.vertices.clear();
            pads.calls = 0u;
        }
        if (pads.calls++ % 30u == 0u) {
            std::vector<host::CollisionTriangle> triangles;
            std::uint64_t revision = 0u;
            if (collision_mesh(triangles, revision) && revision != pads.revision &&
                (revision != pads.stale_revision || pads.calls > 900u)) {  // (an overlay change that kept the area)
                pads.revision = revision;
                pads.vertices.clear();
                for (const host::CollisionTriangle &tri : triangles)
                    if ((tri.flags & 0x80000000u) != 0u && tri.normal.y >= 0.7f)
                        pads.vertices.insert(pads.vertices.end(), tri.v, tri.v + 3);
            }
        }
        // Compare with the record radius, not one already widened (that
        // chained outward: 4636 for a 500 exit, 2026-12-11).
        std::vector<float> widened;
        for (const host::Landmark &l : marks) widened.push_back(l.radius);
        for (const host::Vec3 &v : pads.vertices) {
            host::Landmark *nearest = nullptr;
            float best = 0.0f;
            for (host::Landmark &l : marks) {
                if (l.kind != host::Landmark::Kind::Exit) continue;
                const float d = std::hypot(v.x - l.position.x, v.z - l.position.z);
                if (nearest == nullptr || d < best) { nearest = &l; best = d; }
            }
            if (nearest != nullptr && best < nearest->radius + 900.0f) {
                float &w = widened[static_cast<std::size_t>(nearest - marks.data())];
                w = std::max(w, best);
            }
        }
        for (std::size_t i = 0; i < marks.size(); ++i) marks[i].radius = widened[i];
    }

    // The area's static collision. MHFU keeps each loaded area's mesh as one
    // array of 56-byte triangles (u32 flags, v0 v1 v2, unit normal, d =
    // -(n.v0)), right after the pointer grid that indexes it (found in RAM
    // dumps, 2026-12-10; LEARNINGS). No fixed pointer to it is known, so
    // RAM is scanned for such arrays and the one with floor under the hunter
    // wins (the largest; old stages can leave meshes behind). Flags are the
    // game's surface types (0x100, 0x10300, 0x80030500 ...). Two exact values
    // are whole-area planes, not ground: 0x500 (over the camp) is left out,
    // 0x2 is a water surface (the area-1 lake at y -50; the hunter stops
    // where the ground dips under it) and is passed on as Kind::Water.
    bool collision_mesh(std::vector<host::CollisionTriangle> &out, std::uint64_t &revision) const override {
        if (runtime_ == nullptr) return false;
        host::Vec3 me;
        if (!player_position(me)) return false;
        GuestMemory &m = runtime_->memory();
        constexpr std::uint32_t kBegin = 0x08800000u, kEnd = 0x0A000000u, kStride = 56u;
        const std::uint8_t *ram = m.raw_pointer(kBegin, kEnd - kBegin);
        if (ram == nullptr) return false;
        const auto valid = [&](std::uint32_t offset) {
            float f[13];
            std::memcpy(f, ram + offset + 4u, sizeof(f));
            const float len = f[9] * f[9] + f[10] * f[10] + f[11] * f[11];
            if (!(len > 0.98f && len < 1.02f)) return false;
            for (int i = 0; i < 9; ++i)
                if (!(std::abs(f[i]) < 1.0e6f)) return false;
            return std::abs(f[12] + f[9] * f[0] + f[10] * f[1] + f[11] * f[2]) <= 2.0f;
        };
        const auto over_floor = [&](std::uint32_t first, std::uint32_t count) {
            for (std::uint32_t i = 0; i < count; ++i) {
                float f[13];
                std::uint32_t flags;
                std::memcpy(&flags, ram + first + i * kStride, 4u);
                std::memcpy(f, ram + first + i * kStride + 4u, sizeof(f));
                if (flags == 0x500u || flags == 0x2u || f[10] < 0.7f) continue;
                const float ax = f[0], az = f[2], bx = f[3], bz = f[5], cx = f[6], cz = f[8];
                const float area = (bx - ax) * (cz - az) - (cx - ax) * (bz - az);
                if (std::abs(area) < 1e-3f) continue;
                const float w0 = ((bx - me.x) * (cz - me.z) - (cx - me.x) * (bz - me.z)) / area;
                const float w1 = ((cx - me.x) * (az - me.z) - (ax - me.x) * (cz - me.z)) / area;
                if (w0 < 0.0f || w1 < 0.0f || w0 + w1 > 1.0f) continue;
                const float y = w0 * f[1] + w1 * f[4] + (1.0f - w0 - w1) * f[7];
                if (std::abs(y - me.y) < 400.0f) return true;
            }
            return false;
        };
        // Keep the last mesh while it is intact and still under the hunter.
        // After a stage swap, look again for a while: the new area's mesh
        // loads after the overlay, and the old one can stay intact in RAM.
        auto &cache = mesh_cache_;
        if (mhfu::overlay_changes() != cache.overlay_changes) {
            cache.overlay_changes = mhfu::overlay_changes();
            cache.rescans = 20u;
        }
        // In a quest the area's mesh is known exactly: *(0x09D19A94) points
        // 8 bytes into its "HITS" block (40 x 40 cells of 501 units, the cell
        // table, the mesh at +0x24). Old meshes stay in RAM, so the scan
        // below is only the fallback.
        std::uint32_t hits_first = 0u, hits_count = 0u;
        if (const std::uint32_t hits = m.aot_load32(kHitsPointer) - 8u; in_ram(hits) && m.aot_load32(hits) == kHitsMagic) {
            const std::uint32_t mesh = m.aot_load32(hits + 0x24u);
            // The block's size (+4) ends the triangle array exactly. The array
            // can hold degenerate triangles (zero normal; two in the Jungle
            // camp, 2026-12-11), so they are skipped below, not taken as the end.
            const std::uint32_t end = hits + m.aot_load32(hits + 4u);
            if (mesh >= kBegin && mesh > hits && end > mesh && end <= kEnd && (end - mesh) % kStride == 0u &&
                (end - mesh) / kStride < 100000u && valid(mesh - kBegin)) {
                hits_first = mesh - kBegin;
                hits_count = (end - mesh) / kStride;
            }
        }
        const bool cached = hits_count != 0u
                                ? hits_first == cache.first && hits_count == cache.count
                                : cache.count != 0u && cache.rescans == 0u && valid(cache.first) &&
                                      valid(cache.first + (cache.count - 1u) * kStride) &&
                                      me.x >= cache.min_x && me.x <= cache.max_x && me.z >= cache.min_z &&
                                      me.z <= cache.max_z &&
                                      (++cache.checks % 30u != 0u || over_floor(cache.first, cache.count));
        if (!cached) {
            if (cache.rescans > 0u) --cache.rescans;
            const std::uint32_t old_first = cache.first, old_count = cache.count;
            cache.count = 0u;
            if (hits_count != 0u) {
                cache.first = hits_first;
                cache.count = hits_count;
            }
            for (std::uint32_t offset = 0; hits_count == 0u && offset + kStride <= kEnd - kBegin; offset += 4u) {
                if (!valid(offset)) continue;
                std::uint32_t count = 1u;
                while (offset + (count + 1u) * kStride <= kEnd - kBegin && valid(offset + count * kStride)) ++count;
                if (count >= 40u && over_floor(offset, count) && count > cache.count) {
                    cache.first = offset;
                    cache.count = count;
                }
                if (count >= 40u) offset += (count - 1u) * kStride;
            }
            if (cache.count == 0u) return false;
            cache.min_x = cache.min_z = 1e30f;
            cache.max_x = cache.max_z = -1e30f;
            for (std::uint32_t i = 0; i < cache.count; ++i) {
                float f[9];
                std::memcpy(f, ram + cache.first + i * kStride + 4u, sizeof(f));
                for (int k = 0; k < 9; k += 3) {
                    cache.min_x = std::min(cache.min_x, f[k]); cache.max_x = std::max(cache.max_x, f[k]);
                    cache.min_z = std::min(cache.min_z, f[k + 2]); cache.max_z = std::max(cache.max_z, f[k + 2]);
                }
            }
            if (cache.first != old_first || cache.count != old_count) {
                ++cache.revision;
                std::fprintf(stderr, "[mesh] area collision at 0x%08X, %u triangles (revision %llu)\n",
                             static_cast<unsigned>(kBegin + cache.first), cache.count,
                             static_cast<unsigned long long>(cache.revision));
            }
        }
        out.clear();
        std::uint32_t grouped = 0u, considered = 0u;
        for (std::uint32_t i = 0; i < cache.count; ++i) {
            std::uint32_t flags;
            std::memcpy(&flags, ram + cache.first + i * kStride, 4u);
            if (flags == 0x500u || flags == 0x2u) continue;
            ++considered;
            if ((flags & 0xFF0000u) != 0u) ++grouped;
        }
        const float bounds_edge = grouped * 2u >= considered ? kBoundsEdge : kBoundsEdgeUngrouped;
        for (std::uint32_t i = 0; i < cache.count; ++i) {
            const std::uint8_t *p = ram + cache.first + i * kStride;
            std::uint32_t flags;
            float f[13];
            std::memcpy(&flags, p, 4u);
            std::memcpy(f, p + 4u, sizeof(f));
            if (flags == 0x500u || !valid(cache.first + i * kStride)) continue;
            host::CollisionTriangle t;
            t.v[0] = {f[0], f[1], f[2]};
            t.v[1] = {f[3], f[4], f[5]};
            t.v[2] = {f[6], f[7], f[8]};
            t.normal = {f[9], f[10], f[11]};
            t.flags = flags;
            if (flags == 0x2u) t.kind = host::CollisionTriangle::Kind::Water;
            else if ((flags & 0xFF0000u) == 0u) {
                // No surface group: the outer scenery shell (huge fans in area 95)
                // and cliff faces. kBoundsEdge 0 = all of it (the small ones made
                // false routes off the map edge in the hunt regression).
                float longest = 0.0f;
                for (int a = 0; a < 3; ++a)
                    longest = std::max(longest, std::hypot(t.v[a].x - t.v[(a + 1) % 3].x, t.v[a].z - t.v[(a + 1) % 3].z));
                if (longest > bounds_edge) t.kind = host::CollisionTriangle::Kind::Bounds;
            }
            out.push_back(t);
        }
        // Walls (opt-in, PSPRECOMP_MHFU_WALLS=1): the floor mesh alone lets
        // routes run through ice walls and rock faces (area 102), but with
        // every wall triangle in, the camp lost a third of its walkable
        // ground (2026-12-11), so they are not on by default.
        static const bool walls = [] {
            const char *v = std::getenv("PSPRECOMP_MHFU_WALLS");
            return v != nullptr && std::strcmp(v, "0") != 0;
        }();
        // Walls the player does not feel, by the upper half of their flags: the
        // mask of the game's own mover (0x09C417E0; LEARNINGS 2026-12-29).
        const std::uint32_t game = m.aot_load32(kGameSysPointer);
        const std::uint32_t unfelt = 0x8004u | (in_ram(game) && (m.aot_load32(game + 0x6AF14u) & 2u) != 0u ? 0x4000u : 0u);
        // Ivy (wall flags 0xA00/0xA01, LEARNINGS 2026-12-10) is always passed
        // on, as Climbable: the grid links its foot to its top.
        if (const std::uint32_t hits = m.aot_load32(kWallHitsPointer) - 8u;
            !out.empty() && in_ram(hits) && m.aot_load32(hits) == kHitsMagic) {
            const std::uint32_t mesh = m.aot_load32(hits + 0x24u);
            const std::uint32_t end = hits + m.aot_load32(hits + 4u);
            if (mesh >= kBegin && mesh > hits && end > mesh && end <= kEnd && (end - mesh) / kStride < 100000u) {
                for (std::uint32_t offset = mesh - kBegin; offset + kStride <= end - kBegin; offset += kStride) {
                    if (!valid(offset)) continue;
                    std::uint32_t flags;
                    float f[13];
                    std::memcpy(&flags, ram + offset, 4u);
                    std::memcpy(f, ram + offset + 4u, sizeof(f));
                    if (f[10] >= 0.7f) continue;  // walls only; floor comes from the floor mesh
                    if (((flags >> 16u) & unfelt) != 0u) continue;
                    const bool ivy = (flags & 0x8000FFFFu) == 0xA00u || (flags & 0x8000FFFFu) == 0xA01u;  // not the side caps
                    host::CollisionTriangle w;
                    // Without PSPRECOMP_MHFU_WALLS=1 the walls come in as
                    // Obstacles: only compact groups (rocks, the Desert's
                    // boulders) block; cliff lines would close narrow ways.
                    if (ivy) w.kind = host::CollisionTriangle::Kind::Climbable;
                    else if (!walls) w.kind = host::CollisionTriangle::Kind::Obstacle;
                    w.v[0] = {f[0], f[1], f[2]};
                    w.v[1] = {f[3], f[4], f[5]};
                    w.v[2] = {f[6], f[7], f[8]};
                    w.normal = {f[9], f[10], f[11]};
                    w.flags = flags;
                    out.push_back(w);
                }
            }
        }
        revision = cache.revision;
        return !out.empty();
    }
    // The camera's look-at point follows the hunter (about 170 units above
    // the skeleton root); good enough for navigation and tests.
    // The hunter object's position; before there is one, the camera's
    // look-at point (which follows the hunter while it moves, but can drift
    // when it stands still).
    bool player_position(host::Vec3 &out) const override {
        if (runtime_ != nullptr) {
            GuestMemory &m = runtime_->memory();
            if (const std::uint32_t hunter = hunter_object(m)) {
                const auto f = [&](std::uint32_t a) { return std::bit_cast<float>(m.aot_load32(a)); };
                out = {f(hunter + kHunterPosition), f(hunter + kHunterPosition + 4u), f(hunter + kHunterPosition + 8u)};
                return true;
            }
        }
        host::CameraState camera;
        if (!this->camera(camera)) return false;
        out = camera.target;
        return true;
    }
    bool camera(host::CameraState &out) const override {
        if (runtime_ == nullptr) return false;
        GuestMemory &m = runtime_->memory();
        const std::uint32_t block = m.aot_load32(kActiveCamera);
        if (block < 0x08800000u || block >= 0x0A000000u) return false;
        const auto f = [&](std::uint32_t offset) { return std::bit_cast<float>(m.aot_load32(block + offset)); };
        out.eye = {f(kCameraEye), f(kCameraEye + 4u), f(kCameraEye + 8u)};
        out.target = {f(kCameraTarget), f(kCameraTarget + 4u), f(kCameraTarget + 8u)};
        out.fov_y_degrees = f(kCameraFov);
        return std::isfinite(out.target.x) && std::isfinite(out.target.z);
    }

    // The overlay manager owns dispatch misses in the overlay regions, so it
    // must be in place before the shared HLE.
    void install_early(psprecomp::Runtime &runtime) override {
        mhfu::mods_start();   // first: the switches below are read once
        mhfu::install_overlay_manager(runtime);
        mhfu::set_overlay_loaded_callback([](psprecomp::GuestMemory &memory, std::uint32_t base) {
            mhfu::slots_overlay_loaded(memory, base);   // first: whose world it is
            mhfu::village_overlay_loaded(memory, base);
            mhfu::roam_overlay_loaded(base);
            mhfu::asks_overlay_loaded(base);
            mhfu::mods_menu_overlay_loaded(memory, base);
            mhfu::menu_mouse_overlay_loaded(memory);
        });
    }
    void install(psprecomp::Runtime &runtime) override {
        runtime_ = &runtime;
        mhfu::install_hle(runtime);
        mhfu::install_mouse_camera(runtime);
        mhfu::install_menu_mouse(runtime);
        mhfu::install_village_hooks(runtime);
        mhfu::install_mods_menu(runtime);
        mhfu::install_field_hooks(runtime);
        mhfu::install_roam_hooks(runtime);
        mhfu::install_asks(runtime);
        mhfu::install_lighting(runtime);
        mhfu::install_modern_controls();
        mhfu::install_model_viewer(runtime);
        mhfu::install_key_caps(runtime);
    }

    // Combat test switches (docs/DIAGNOSTICS.md), off unless set:
    //   PSPRECOMP_MHFU_HUNTER_HP=max|N  hold the hunter's HP at max (or N)
    //   PSPRECOMP_MHFU_MONSTER_HP=N     cap every monster's HP at N
    // Monster AI, collision and damage code all still run.
    // Test money and gear (also off unless set):
    //   PSPRECOMP_MHFU_ZENNY=N          keep at least N zenny (buying works)
    //   PSPRECOMP_MHFU_GEAR=best|k:id,...  once a hunter is loaded, wear these
    //     pieces (kind:id) and put them in the equipment box. The hunter's
    //     look and stats follow at the next area load (a quest departure).
    // PSPRECOMP_MHFU_LOG_ZENNY=1: log every change of the money once a
    // hunter is loaded ("[mhfu] zenny: 257 -> 237"), for shop and reward tests.
    void log_zenny(GuestMemory &m) {
        static const bool on = [] { const char *e = std::getenv("PSPRECOMP_MHFU_LOG_ZENNY"); return e != nullptr && *e == '1'; }();
        static std::int64_t last = -1;
        static int stable = 0;
        if (!on) return;
        const std::uint32_t sys = m.aot_load32(kGameSysPointer);
        if (!in_ram(sys) || m.aot_load8(sys + kWornSlots) != 1u) return;
        const std::uint32_t now = m.aot_load32(sys + kZenny);
        if (last < 0 || stable < 60) {  // the save is still loading over the block
            stable = (last == static_cast<std::int64_t>(now)) ? stable + 1 : 0;
            last = now;
            return;
        }
        if (static_cast<std::int64_t>(now) != last) {
            std::fprintf(stderr, "[mhfu] zenny: %lld -> %u\n", static_cast<long long>(last), now);
            last = now;
        }
    }

    void apply_test_wealth(GuestMemory &m) {
        static const char *zenny_env = std::getenv("PSPRECOMP_MHFU_ZENNY");
        static const char *gear_env = std::getenv("PSPRECOMP_MHFU_GEAR");
        static bool gear_done = false;
        if ((zenny_env == nullptr || *zenny_env == '\0') && (gear_env == nullptr || *gear_env == '\0' || gear_done)) return;
        const std::uint32_t sys = m.aot_load32(kGameSysPointer);
        if (!in_ram(sys)) return;
        // A hunter is loaded when the worn weapon slot holds a weapon.
        const std::uint8_t weapon_kind = m.aot_load8(sys + kWornSlots + 1u);
        if (m.aot_load8(sys + kWornSlots) != 1u || (weapon_kind != 5u && weapon_kind != 6u)) return;
        if (zenny_env != nullptr && *zenny_env != '\0') {
            static const std::uint32_t want = std::min<std::uint32_t>(
                static_cast<std::uint32_t>(std::strtoul(zenny_env, nullptr, 0)), 99999999u);
            if (m.aot_load32(sys + kZenny) < want) m.aot_store32(sys + kZenny, want);
        }
        // Gear: once the hunter has been live for a second (the save loads
        // over the block before that).
        static int live_frames = 0;
        if (gear_env == nullptr || *gear_env == '\0' || gear_done) return;
        live_frames = hunter_object(m) != 0u ? live_frames + 1 : 0;
        if (live_frames < 60) return;
        gear_done = true;
        std::vector<GearPiece> pieces;
        if (std::strcmp(gear_env, "best") == 0) {
            pieces.assign(std::begin(kBestGear), std::end(kBestGear));
        } else {
            for (const char *p = gear_env; *p != '\0';) {
                char *end = nullptr;
                const unsigned long kind = std::strtoul(p, &end, 0);
                if (end == p || *end != ':') break;
                const unsigned long id = std::strtoul(end + 1, &end, 0);
                if (kind <= 6u && id > 0u && id < 0x10000u)
                    pieces.push_back({static_cast<std::uint8_t>(kind), static_cast<std::uint16_t>(id)});
                p = *end == ',' ? end + 1 : end;
            }
        }
        const auto write_slot = [&](std::uint32_t slot, const GearPiece &g) {
            m.aot_store8(slot, 1u);
            m.aot_store8(slot + 1u, g.kind);
            m.aot_store16(slot + 2u, g.id);
            for (std::uint32_t i = 4u; i < 12u; ++i) m.aot_store8(slot + i, 0u);
        };
        for (const GearPiece &g : pieces) {
            // Worn: slot 0 is the weapon (either kind), then armor by kind.
            const std::uint32_t worn = (g.kind >= 5u ? 0u : 1u + g.kind) * 12u;
            write_slot(sys + kWornSlots + worn, g);
            write_slot(sys + kWornRecordSlots + worn, g);
            std::uint32_t free_slot = 0u;
            bool boxed = false;
            for (std::uint32_t i = 0; i < kEquipmentBoxSlots && !boxed; ++i) {
                const std::uint32_t slot = sys + kEquipmentBox + i * 12u;
                if (m.aot_load8(slot) != 1u) { if (free_slot == 0u) free_slot = slot; continue; }
                boxed = m.aot_load8(slot + 1u) == g.kind && m.aot_load16(slot + 2u) == g.id;
            }
            if (!boxed && free_slot != 0u) write_slot(free_slot, g);
            std::fprintf(stderr, "[mhfu] test gear: kind %u id %u worn%s\n", g.kind, g.id,
                         boxed ? "" : (free_slot != 0u ? ", added to the box" : ", box full"));
        }
    }

    // PSPRECOMP_MHFU_POUCH="id:count,...": each time a hunter has been live
    // for a second (the village and every quest load a new one), hold at
    // least `count` of each item in the pouch (an existing stack is raised,
    // else the first empty slot). Item ids are text table 1 indexes:
    // 163 Herb, 173 Mountain Herbs, 93 Huskberry.
    // PSPRECOMP_MHFU_QUEST_CLEAR="bit,bit,lo-hi,...": mark quests cleared, to
    // reach later content without replaying quests already tested. Bits of
    // the quest-clear bitfield at GameSys + 0x4448 (bit n: byte n / 8, mask
    // 1 << n % 8). Village LV5 (2026-12-13): Runaway Diablos 89, Fierce Black
    // Horn 90, Ultimate Crab Dinner 91, Black Rock in the Swamp 92, Seeking
    // the Strange Mask 93, Terror of the Gravios 94, Check the Ancient Tower
    // 95, Empress's Blazing Throne 96. Applied (OR) each time a hunter has been
    // live for a second, like the pouch; the game saves it with its next save.
    // PSPRECOMP_MHFU_QUEST_CLEAR_AT=0x4428 counts the bits from another GameSys
    // offset instead (to probe the Guild Hall quest flags).
    void apply_test_quest_clear(GuestMemory &m) {
        static const char *env = std::getenv("PSPRECOMP_MHFU_QUEST_CLEAR");
        static std::uint32_t done_for = ~0u;
        static int live_frames = 0;
        if (env == nullptr || *env == '\0') return;
        static const char *at_env = std::getenv("PSPRECOMP_MHFU_QUEST_CLEAR_AT");
        static const std::uint32_t at = at_env != nullptr && *at_env != '\0'
            ? static_cast<std::uint32_t>(std::strtoul(at_env, nullptr, 0)) : kQuestClearBits;
        const std::uint32_t sys = m.aot_load32(kGameSysPointer);
        if (!in_ram(sys)) return;
        live_frames = hunter_object(m) != 0u ? live_frames + 1 : 0;
        if (live_frames < 60 || mhfu::overlay_changes() == done_for) return;
        done_for = mhfu::overlay_changes();
        int set = 0;
        for (const char *p = env; *p != '\0';) {
            char *end = nullptr;
            const unsigned long lo = std::strtoul(p, &end, 0);
            if (end == p) { ++p; continue; }
            unsigned long hi = lo;
            if (*end == '-') { const char *q = end + 1; hi = std::strtoul(q, &end, 0); }
            for (unsigned long bit = lo; bit <= hi && bit < 4096u; ++bit) {
                const std::uint32_t a = sys + at + static_cast<std::uint32_t>(bit / 8u);
                const std::uint8_t mask = static_cast<std::uint8_t>(1u << (bit % 8u));
                const std::uint8_t old = m.aot_load8(a);
                if ((old & mask) == 0u) { m.aot_store8(a, static_cast<std::uint8_t>(old | mask)); ++set; }
            }
            p = end;
            while (*p == ',' || *p == ' ') ++p;
        }
        std::fprintf(stderr, "[mhfu] test quest clear: %d bits set\n", set);
    }

    void apply_test_pouch(GuestMemory &m) {
        static const char *env = std::getenv("PSPRECOMP_MHFU_POUCH");
        static std::uint32_t done_for = ~0u;  // overlay_changes() when last applied
        static int live_frames = 0;
        if (env == nullptr || *env == '\0') return;
        const std::uint32_t sys = m.aot_load32(kGameSysPointer);
        if (!in_ram(sys)) return;
        live_frames = hunter_object(m) != 0u ? live_frames + 1 : 0;
        // Between applications, log when the game changes a test item's
        // count (a delivery or use): "[mhfu] pouch: item 173 10 -> 0". Loads
        // reset the pouch too: quiet for 600 frames after an overlay change.
        // A count of 0 ("230:0") only watches the item: nothing is added, and
        // getting one logs "[mhfu] pouch: item 230 0 -> 1" (fishing, carving).
        static std::map<std::uint32_t, std::uint32_t> watched;  // id -> last count
        static std::uint32_t seen_overlays = 0u, quiet_until = 0u;
        if (mhfu::overlay_changes() != seen_overlays) {
            seen_overlays = mhfu::overlay_changes();
            quiet_until = display_frame_ + 600u;
        }
        if (live_frames >= 60 && display_frame_ % 30u == 0u)
            for (auto &[id, last] : watched) {
                std::uint32_t now = 0u;
                for (std::uint32_t i = 0; i < kPouchSlots; ++i)
                    if (m.aot_load16(sys + kPouch + i * 4u) == id) now += m.aot_load16(sys + kPouch + i * 4u + 2u);
                if (now != last && display_frame_ >= quiet_until) std::fprintf(stderr, "[mhfu] pouch: item %u %u -> %u\n", id, last, now);
                last = now;
            }

        if (live_frames < 60 || mhfu::overlay_changes() == done_for) return;
        done_for = mhfu::overlay_changes();
        for (const char *p = env; *p != '\0';) {
            char *end = nullptr;
            const unsigned long id = std::strtoul(p, &end, 0);
            if (end == p || *end != ':') break;
            const unsigned long count = std::strtoul(end + 1, &end, 0);
            p = *end == ',' ? end + 1 : end;
            if (id == 0u || id > 0xFFFFu) continue;
            if (count == 0u) {  // watch only
                std::uint32_t have = 0u;
                for (std::uint32_t i = 0; i < kPouchSlots; ++i)
                    if (m.aot_load16(sys + kPouch + i * 4u) == id) have += m.aot_load16(sys + kPouch + i * 4u + 2u);
                watched.emplace(static_cast<std::uint32_t>(id), have);
                continue;
            }
            std::uint32_t slot = 0u;
            for (std::uint32_t i = 0; i < kPouchSlots && slot == 0u; ++i)
                if (m.aot_load16(sys + kPouch + i * 4u) == id) slot = sys + kPouch + i * 4u;
            for (std::uint32_t i = 0; i < kPouchSlots && slot == 0u; ++i)
                if (m.aot_load16(sys + kPouch + i * 4u) == 0u) slot = sys + kPouch + i * 4u;
            if (slot == 0u) { std::fprintf(stderr, "[mhfu] test pouch: full, item %lu left out\n", id); continue; }
            m.aot_store16(slot, static_cast<std::uint16_t>(id));
            if (m.aot_load16(slot + 2u) < count) m.aot_store16(slot + 2u, static_cast<std::uint16_t>(std::min(count, 99ul)));
            std::fprintf(stderr, "[mhfu] test pouch: item %lu x%u in slot %u\n", id,
                         static_cast<unsigned>(m.aot_load16(slot + 2u)), static_cast<unsigned>((slot - sys - kPouch) / 4u));
            watched[static_cast<std::uint32_t>(id)] = m.aot_load16(slot + 2u);
        }
    }
    std::uint32_t display_frame_ = 0u;
    bool view_fresh_ = false;

    // PSPRECOMP_MHFU_POKE=offset:hexbytes,... writes bytes into GameSys
    // (the saved hunter block) once a hunter has been live 60 frames, again
    // after each overlay change; for progress experiments (quest-clear bits
    // at +0x4428..0x445F). Logs "[mhfu] test poke".
    void apply_test_poke(GuestMemory &m) {
        static const char *env = std::getenv("PSPRECOMP_MHFU_POKE");
        static std::uint32_t done_for = ~0u;
        static int live_frames = 0;
        if (env == nullptr || *env == '\0') return;
        const std::uint32_t sys = m.aot_load32(kGameSysPointer);
        if (!in_ram(sys)) return;
        live_frames = hunter_object(m) != 0u ? live_frames + 1 : 0;
        if (live_frames < 60 || mhfu::overlay_changes() == done_for) return;
        done_for = mhfu::overlay_changes();
        for (const char *p = env; *p != '\0';) {
            char *end = nullptr;
            const unsigned long offset = std::strtoul(p, &end, 0);
            if (end == p || *end != ':') break;
            p = end + 1;
            unsigned n = 0;
            while (std::isxdigit(static_cast<unsigned char>(p[0])) && std::isxdigit(static_cast<unsigned char>(p[1]))) {
                const char hex[3] = {p[0], p[1], '\0'};
                m.aot_store8(sys + static_cast<std::uint32_t>(offset) + n, static_cast<std::uint8_t>(std::strtoul(hex, nullptr, 16)));
                p += 2;
                ++n;
            }
            if (*p == ',') ++p;
            std::fprintf(stderr, "[mhfu] test poke: %u bytes at GameSys+0x%lx\n", n, offset);
        }
    }

    // PSPRECOMP_MHFU_BOX=id:count,...: the same for the Item Box (1000 slots
    // at GameSys + 0x3428, kept in the save), for crafting tests. Applied
    // once per overlay change while a hunter is live; changes the game makes
    // to those items are logged ("[mhfu] box: item 202 10 -> 7").
    void apply_test_box(GuestMemory &m) {
        static const char *env = std::getenv("PSPRECOMP_MHFU_BOX");
        static std::uint32_t done_for = ~0u;
        static int live_frames = 0;
        static std::map<std::uint32_t, std::uint32_t> watched;
        static std::uint32_t seen_overlays = 0u, quiet_until = 0u;
        if (env == nullptr || *env == '\0') return;
        const std::uint32_t sys = m.aot_load32(kGameSysPointer);
        if (!in_ram(sys)) return;
        live_frames = hunter_object(m) != 0u ? live_frames + 1 : 0;
        if (mhfu::overlay_changes() != seen_overlays) {
            seen_overlays = mhfu::overlay_changes();
            quiet_until = display_frame_ + 600u;
        }
        const auto count_of = [&](std::uint32_t id) {
            std::uint32_t n = 0u;
            for (std::uint32_t i = 0; i < kBoxSlots; ++i)
                if (m.aot_load16(sys + kBox + i * 4u) == id) n += m.aot_load16(sys + kBox + i * 4u + 2u);
            return n;
        };
        if (live_frames >= 60 && display_frame_ % 30u == 0u)
            for (auto &[id, last] : watched) {
                const std::uint32_t now = count_of(id);
                if (now != last && display_frame_ >= quiet_until) std::fprintf(stderr, "[mhfu] box: item %u %u -> %u\n", id, last, now);
                last = now;
            }
        if (live_frames < 60 || mhfu::overlay_changes() == done_for) return;
        done_for = mhfu::overlay_changes();
        for (const char *p = env; *p != '\0';) {
            char *end = nullptr;
            const unsigned long id = std::strtoul(p, &end, 0);
            if (end == p || *end != ':') break;
            const unsigned long count = std::strtoul(end + 1, &end, 0);
            p = *end == ',' ? end + 1 : end;
            if (id == 0u || id > 0xFFFFu || count == 0u) continue;
            std::uint32_t slot = 0u;
            for (std::uint32_t i = 0; i < kBoxSlots && slot == 0u; ++i)
                if (m.aot_load16(sys + kBox + i * 4u) == id) slot = sys + kBox + i * 4u;
            for (std::uint32_t i = 0; i < kBoxSlots && slot == 0u; ++i)
                if (m.aot_load16(sys + kBox + i * 4u) == 0u) slot = sys + kBox + i * 4u;
            if (slot == 0u) { std::fprintf(stderr, "[mhfu] test box: full, item %lu left out\n", id); continue; }
            m.aot_store16(slot, static_cast<std::uint16_t>(id));
            if (m.aot_load16(slot + 2u) < count) m.aot_store16(slot + 2u, static_cast<std::uint16_t>(std::min(count, 99ul)));
            std::fprintf(stderr, "[mhfu] test box: item %lu x%u in slot %u\n", id,
                         static_cast<unsigned>(m.aot_load16(slot + 2u)), static_cast<unsigned>((slot - sys - kBox) / 4u));
            watched[static_cast<std::uint32_t>(id)] = count_of(static_cast<std::uint32_t>(id));
        }
    }

    // The mouse (or the right stick) turns the aim of a bow or bowgun, by the
    // fields of aim_at: 1 to 1, no steps. An aim starts where the camera
    // looks, turned to over a few frames.
    void turn_aim(GuestMemory &m, std::uint32_t hunter) {
        static bool aiming = false;
        static float yaw_left = 0.0f, pitch_left = 0.0f, to_view = 0.0f;
        static float view = 0.0f;   // where the camera looked before the button: the game swings it at once
        constexpr float kTurn = 65536.0f / 6.28318530718f, kPitchStep = 34.0f;
        float yaw = 0.0f, pitch = 0.0f;
        mhfu::modern_controls_take_aim(yaw, pitch);
        const bool held = mhfu::modern_controls_aim_held();
        if (const std::uint32_t camera = m.aot_load32(kActiveCamera); in_ram(camera) && !held) {
            const auto f = [&](std::uint32_t at) { return std::bit_cast<float>(m.aot_load32(camera + at)); };
            const float x = f(kCameraTarget) - f(kCameraEye), z = f(kCameraTarget + 8u) - f(kCameraEye + 8u);
            if (std::hypot(x, z) > 1.0f) view = std::atan2(x, z) * kTurn;
        }
        view_fresh_ = view_fresh_ || !held;
        if (hunter == 0u || !mhfu::modern_controls_aiming()) {
            // A shot is still the same aim; letting go or walking ends it.
            if (hunter == 0u || !held || m.aot_load16(hunter + kAction) < kBowActions) {
                if (aiming && hunter != 0u)
                    std::fprintf(stderr, "[mhfu] aim: ends at heading %u pitch %d\n", m.aot_load16(hunter + kAimHeading),
                                 static_cast<std::int8_t>(m.aot_load8(hunter + kAimPitch)));
                aiming = false;
            }
            return;
        }
        std::uint16_t heading = m.aot_load16(hunter + kAimHeading);
        if (!aiming) {
            aiming = true;
            yaw_left = pitch_left = to_view = 0.0f;
            if (mhfu::modern_controls_aim_to_view() && view_fresh_) {
                view_fresh_ = false;   // once a press: after a walk the aim goes on from the walk
                to_view = std::remainder(view - static_cast<float>(heading), 65536.0f);
                if (std::fabs(to_view) < 1000.0f) to_view = 0.0f;   // near enough
            }
            std::fprintf(stderr, "[mhfu] aim: starts at heading %u, turns %d to the view\n", heading, static_cast<int>(to_view));
        }
        const float share = std::fabs(to_view) > 200.0f ? to_view * 0.3f : to_view;
        to_view -= share;
        // Facing grows toward the left, as the mouse's yaw does.
        yaw_left += yaw * kTurn + share;
        pitch_left -= pitch * kTurn / kPitchStep;   // the byte's + aims up
        const float turn = std::round(yaw_left), tilt = std::round(pitch_left);
        yaw_left -= turn;
        pitch_left -= tilt;
        if (turn != 0.0f) {
            heading = static_cast<std::uint16_t>(static_cast<std::int32_t>(heading) + static_cast<std::int32_t>(turn));
            m.aot_store16(hunter + kAimHeading, heading);
            m.aot_store16(hunter + kFacing, heading);
        }
        if (tilt != 0.0f) {
            const int was = static_cast<std::int8_t>(m.aot_load8(hunter + kAimPitch));
            m.aot_store8(hunter + kAimPitch, static_cast<std::uint8_t>(static_cast<std::int8_t>(std::clamp(was + static_cast<int>(tilt), -100, 100))));
        }
    }

    // The blow goes where the camera looks: for the first moments of every swing
    // the hunter turns to the view, whichever way the movement keys point. A
    // raised shield or blade turns with the view on the spot for as long as
    // it is up. Both headings are written: the game sets the body's (+0x1F4) from
    // the hunter's (+0x320) each frame, except while he turns with the stick.
    void turn_to_view(GuestMemory &m, std::uint32_t hunter, bool drawn) {
        static std::uint32_t last = 0u;
        static float last_time = 0.0f;
        static int left = 0;
        if (hunter == 0u || !drawn || !mhfu::modern_controls_attacks_to_view()) { last = 0u; left = 0; return; }
        const std::uint32_t weapon = m.aot_load8(hunter + kWeaponClass), action = m.aot_load16(hunter + kAction);
        const bool blade_up = weapon == 0u && (action == 1412u || action == 1414u);
        const bool guard = weapon == 0u ? action == 1412u : (weapon == 3u || weapon == 4u || weapon == 9u) && (action == 1005u || action == 1006u);
        const bool ranged = static_cast<std::int32_t>(weapon) == kBowClass || static_cast<std::int32_t>(weapon) == kLightBowgunClass || static_cast<std::int32_t>(weapon) == kHeavyBowgunClass;
        // These take the weapon out on the run and go over into the first swing.
        const bool out = action == 1010u || (weapon == 8u && action == 1006u);
        const bool swing = !ranged && !blade_up && ((action >= 1400u && action < 1500u) || out);
        // The same swing again (a lance's thrusts) is the same motion from its start.
        // Not so what goes round by itself: the hammer's spin and the lance's charge,
        // which the player steers with the keys, the horn's recital, the wyvern fire's wait.
        const bool loops = (weapon == 2u && action == 1403u) || (weapon == 3u && action == 1402u) || (weapon == 8u && action == 1405u) || (weapon == 9u && action == 1418u);
        const float time = std::bit_cast<float>(m.aot_load32(hunter + kMotionTime));
        const bool began = action != last || (time < last_time && !loops);
        last = action;
        last_time = time;
        if (swing && began) left = 10;
        if (!swing) left = 0;
        if (!guard && left == 0) return;
        if (left > 0) --left;
        const std::uint32_t camera = m.aot_load32(kActiveCamera);
        if (!in_ram(camera)) return;
        const auto f = [&](std::uint32_t at) { return std::bit_cast<float>(m.aot_load32(camera + at)); };
        const float x = f(kCameraTarget) - f(kCameraEye), z = f(kCameraTarget + 8u) - f(kCameraEye + 8u);
        if (std::hypot(x, z) < 1.0f) return;
        const float view = std::atan2(x, z) * 65536.0f / 6.28318530718f;
        const std::uint16_t facing = m.aot_load16(hunter + kFacing);
        const float off = std::remainder(view - static_cast<float>(facing), 65536.0f);
        const float turn = std::fabs(off) < 200.0f ? off : guard ? std::clamp(off * 0.25f, -1600.0f, 1600.0f) : off * 0.35f;
        const std::uint16_t to = static_cast<std::uint16_t>(static_cast<std::int32_t>(facing) + static_cast<std::int32_t>(std::lround(turn)));
        m.aot_store16(hunter + kFacing, to);
        m.aot_store16(hunter + kAimHeading, to);
        static const bool log = [] { const char *v = std::getenv("PSPRECOMP_MHFU_CONTROLS_LOG"); return v != nullptr && *v == '1'; }();
        if (log && (began || (guard && std::fabs(off) > 200.0f)))
            std::fprintf(stderr, "[mhfu] to view: %s %u, facing %u, view %d, off %d\n", guard ? "guard" : "swing", action, facing,
                         static_cast<int>(std::lround(view)) & 0xFFFF, static_cast<int>(std::lround(off)));
    }

    bool wants_picture_between(GuestMemory &) override { return mhfu::camera_wants_picture_between(); }
    void on_vblank(GuestMemory &m) override {
        g_vblank_memory = &m;
        mhfu::SlowHookTimer whole_timer("whole on_vblank");
        static const bool pointer_set = [] { vcs::host_set_menu_pointer(&start_menu_pointer); return true; }();
        (void)pointer_set;
        {
            const std::uint32_t sys = m.aot_load32(kGameSysPointer);
            bool menu = in_ram(sys) && m.aot_load8(sys + kStartMenuOpen) != 0u;
            if (!menu && std::strstr(mhfu::resident_overlay(0), "game_task") == nullptr) {
                const std::uint32_t ui = m.aot_load32(kVillageUi);
                menu = in_ram(ui) && m.aot_load8(ui + kVillageUiMode) != 1u;
            }
            mhfu::modern_controls_set_menu_open(menu || mhfu::roam_page_open() || mhfu::guild_board_open());
        }
        { mhfu::SlowHookTimer timer("camera"); mhfu::mouse_camera_vblank(); }
        if (!mhfu::modern_controls_enabled()) mhfu::modern_controls_test_keys();
        {
            const std::uint32_t hunter = followed_hunter(m);
            const std::int32_t weapon = hunter != 0u ? m.aot_load8(hunter + kWeaponClass) : -1;
            const bool drawn = hunter != 0u && (m.aot_load32(hunter + kWeaponState) & kWeaponDrawnBit) != 0u;
            mhfu::modern_controls_set_bowgun_drawn(drawn && (weapon == kLightBowgunClass || weapon == kHeavyBowgunClass));
            mhfu::modern_controls_set_weapon_drawn(drawn);
            mhfu::modern_controls_set_ranged_drawn(drawn && (weapon == kBowClass || weapon == kLightBowgunClass || weapon == kHeavyBowgunClass));
            const std::uint16_t action = hunter != 0u ? m.aot_load16(hunter + kAction) : 0u;
            mhfu::modern_controls_set_ranged_ready(
                drawn && (weapon == kBowClass ? action >= kBowActions && action < kBowActionsEnd
                                              : (weapon == kLightBowgunClass || weapon == kHeavyBowgunClass) && action == kBowgunAction));
            turn_aim(m, hunter);
            turn_to_view(m, hunter, drawn);
            // PSPRECOMP_MHFU_CONTROLS_LOG=1: every motion of a hunter with the weapon out.
            static const bool log_motions = [] { const char *v = std::getenv("PSPRECOMP_MHFU_CONTROLS_LOG"); return v != nullptr && *v == '1'; }();
            static std::uint16_t motion = 0u, faced = 0u;   // (a blow that lands turns him at once: where he faced before it)
            if (log_motions && drawn && action != motion) {
                // Where the nearest monster is, in degrees from straight ahead: did a blow come from the front?
                const auto at = [&](std::uint32_t o) { return std::bit_cast<float>(m.aot_load32(o)); };
                float nearest = 1.0e9f, side = 0.0f;
                for (const std::uint32_t o : monster_objects(m)) {
                    if (m.aot_load16(o + kMonsterArea) != m.aot_load16(hunter + kMonsterArea)) continue;
                    const float x = at(o + kMonsterPosition) - at(hunter + kMonsterPosition), z = at(o + kMonsterPosition + 8u) - at(hunter + kMonsterPosition + 8u);
                    if (std::hypot(x, z) >= nearest) continue;
                    nearest = std::hypot(x, z);
                    side = std::remainder(std::atan2(x, z) * 57.29578f - static_cast<float>(faced) * 360.0f / 65536.0f, 360.0f);
                }
                std::fprintf(stderr, "[mhfu] motion %u -> %u, facing %u, frame %llu, a monster %.0f away at %.0f degrees\n", motion, action,
                             faced, static_cast<unsigned long long>(display_frame_), nearest < 1.0e8f ? nearest : -1.0f, side);
            }
            motion = action;
            if (log_motions && hunter != 0u) faced = m.aot_load16(hunter + kFacing);
            mhfu::item_bar_vblank(m, hunter, drawn, mhfu::modern_controls_menu_open());
        }
        log_zenny(m);
        apply_test_wealth(m);
        apply_test_pouch(m);
        apply_test_quest_clear(m);
        apply_test_box(m);
        apply_test_poke(m);
        ++display_frame_;
        // PSPRECOMP_MHFU_HUNTER_DUMP=v1,v2,...: the followed hunter's first
        // 0x800 bytes as hex at those display frames, for RAM diffs (how the
        // weapon-drawn state was found).
        static const std::vector<std::uint64_t> dump_at = [] {
            std::vector<std::uint64_t> out;
            if (const char *text = std::getenv("PSPRECOMP_MHFU_HUNTER_DUMP")) {
                for (const char *p = text; *p != '\0';) {
                    char *end = nullptr;
                    out.push_back(std::strtoull(p, &end, 10));
                    if (end == p) break;
                    p = *end == ',' ? end + 1 : end;
                }
            }
            return out;
        }();
        if (!dump_at.empty() && std::find(dump_at.begin(), dump_at.end(), display_frame_) != dump_at.end()) {
            if (const std::uint32_t hunter = followed_hunter(m)) {
                std::string hex;
                char byte[4];
                for (std::uint32_t i = 0; i < 0x800u; ++i) {
                    std::snprintf(byte, sizeof byte, "%02x", m.aot_load8(hunter + i));
                    hex += byte;
                }
                std::fprintf(stderr, "[mhfu] hunter dump frame %llu at 0x%08X: %s\n",
                             static_cast<unsigned long long>(display_frame_), hunter, hex.c_str());
            }
        }
        // PSPRECOMP_MHFU_LOG_POS=N: log the hunter position (x, y, z) and
        // area every N frames while a hunter is live.
        static const unsigned log_pos = static_cast<unsigned>(std::strtoul(std::getenv("PSPRECOMP_MHFU_LOG_POS") ? std::getenv("PSPRECOMP_MHFU_LOG_POS") : "0", nullptr, 0));
        if (log_pos != 0u && display_frame_ % log_pos == 0u) {
            host::Vec3 at;
            std::int32_t area = -1;
            if (hunter_object(m) != 0u && player_position(at) && area_id(area))
            {
                const std::uint32_t cam = m.aot_load32(kActiveCamera);
                float e[3] = {0, 0, 0}, t[3] = {0, 0, 0};
                if (in_ram(cam))
                    for (int k = 0; k < 3; ++k) {
                        e[k] = std::bit_cast<float>(m.aot_load32(cam + 0x20u + 4u * k));
                        t[k] = std::bit_cast<float>(m.aot_load32(cam + 0x30u + 4u * k));
                    }
                std::fprintf(stderr, "[mhfu] pos frame %u area %d (%.0f, %.0f, %.0f) camera eye (%.0f, %.0f, %.0f) target (%.0f, %.0f, %.0f)\n",
                             display_frame_, static_cast<int>(area), at.x, at.y, at.z, e[0], e[1], e[2], t[0], t[1], t[2]);
            }
        }
        // PSPRECOMP_MHFU_QUEST_TIME=<seconds>: cap the quest's time left
        // (frames at 30 per second, counting down; two copies, both kept) to
        // test time-up failure. Found by diffing two dumps 600 vblanks apart.
        static const char *time_env = std::getenv("PSPRECOMP_MHFU_QUEST_TIME");
        if (time_env != nullptr && *time_env != '\0') {
            static const std::uint32_t cap = static_cast<std::uint32_t>(std::strtoul(time_env, nullptr, 0)) * 30u;
            static bool logged = false;
            const std::uint32_t a = m.aot_load32(kQuestTimerObject), b = m.aot_load32(kQuestTimerObject2);
            std::int32_t stage = -1;
            if (in_ram(a) && in_ram(b) && hunter_object(m) != 0u && area_id(stage) && stage != 139) {
                const std::uint32_t left = m.aot_load32(a + kQuestTimer);
                const std::uint32_t left2 = m.aot_load32(b + kQuestTimer2);
                // Only a plausible running timer (up to 50 hours) is touched.
                if (left > cap && left < 30u * 3600u * 50u && left2 > cap && left2 < 30u * 3600u * 50u) {
                    m.aot_store32(a + kQuestTimer, cap);
                    m.aot_store32(b + kQuestTimer2, cap);
                    if (!logged) std::fprintf(stderr, "[mhfu] test quest time: %u s left (was %u s)\n", cap / 30u, left / 30u);
                    logged = true;
                }
            }
        }
        mhfu::roam_vblank(m, std::strstr(mhfu::resident_overlay(0), "game_task") != nullptr, hunter_object(m), monster_objects(m), display_frame_);
        static const char *hunter_env = std::getenv("PSPRECOMP_MHFU_HUNTER_HP");
        static const char *monster_env = std::getenv("PSPRECOMP_MHFU_MONSTER_HP");
        if (hunter_env != nullptr && *hunter_env != '\0') {
            // "0" holds HP at 0: the hunter faints once and is carted to camp
            // (a repeat faint needs real damage; writing 0 again does not).
            if (const std::uint32_t hunter = hunter_object(m)) {
                const auto max_hp = static_cast<std::int16_t>(m.aot_load16(hunter + kHunterMaxHp));
                const auto want = std::strcmp(hunter_env, "max") == 0
                                      ? max_hp : static_cast<std::int16_t>(std::atoi(hunter_env));
                if (want > 0 || (want == 0 && hunter_env[0] == '0')) m.aot_store16(hunter + kHunterHp, static_cast<std::uint16_t>(want));
            }
        }
        if (monster_env != nullptr && *monster_env != '\0') {
            // "0" writes 0 too (a kill test for monsters the autopilot cannot
            // reach or hit, e.g. the Fortress dragons and Akantor).
            static const int cap = std::atoi(monster_env);
            if (cap > 0 || (cap == 0 && monster_env[0] == '0'))
                for (const std::uint32_t monster : monster_objects(m)) {
                    const auto hp = static_cast<std::int16_t>(m.aot_load16(monster + kMonsterHp));
                    if (hp > cap && hp < 30000) m.aot_store16(monster + kMonsterHp, static_cast<std::uint16_t>(cap));
                }
        }
        // PSPRECOMP_MHFU_SUMMON=<kind>[,<kind>...]: when a monster of one of those kinds is in
        // another area, move it into the hunter's (area byte, and 800 units
        // from the hunter). Also, once per area visit, one in this area but
        // more than 3000 units away (small monsters on ledges the navmesh
        // cannot reach). Experimental: for fight tests where the way to the
        // monster is not walkable yet.
        static const char *summon_env = std::getenv("PSPRECOMP_MHFU_SUMMON");
        if (summon_env != nullptr && *summon_env != '\0') {
            static const std::vector<int> kinds = [] {
                std::vector<int> out;
                for (const char *p = summon_env; *p != '\0';) {
                    char *end = nullptr;
                    const long k = std::strtol(p, &end, 0);
                    if (end == p) break;
                    out.push_back(static_cast<int>(k));
                    p = *end == ',' ? end + 1 : end;
                }
                return out;
            }();
            std::int32_t here = -1;
            const std::uint32_t hunter = hunter_object(m);
            static const char *summon_in = std::getenv("PSPRECOMP_MHFU_SUMMON_IN");   // =area: only there
            static const int summon_after = [] { const char *v = std::getenv("PSPRECOMP_MHFU_SUMMON_AFTER"); return v != nullptr ? std::atoi(v) : 0; }();   // =vblanks in this area first
            static std::int32_t been_in = -1;
            static int been_for = 0;
            if (hunter == 0u || !area_id(here)) here = -1;
            if (here != been_in) { been_in = here; been_for = 0; } else ++been_for;
            if (hunter != 0u && area_id(here) && here != 139 && been_for >= summon_after && (summon_in == nullptr || std::atoi(summon_in) == here))
                for (const std::uint32_t monster : monster_objects(m)) {
                    const int kind = m.aot_load8(monster + kMonsterKind);
                    if (std::find(kinds.begin(), kinds.end(), kind) == kinds.end()) continue;
                    const int there = m.aot_load16(monster + kMonsterArea);
                    static std::map<std::uint32_t, std::uint32_t> pulled;  // monster -> overlay change it was pulled in
                    if (there == here) {
                        const float dx = std::bit_cast<float>(m.aot_load32(monster + kMonsterPosition)) -
                                         std::bit_cast<float>(m.aot_load32(hunter + kHunterPosition));
                        const float dz = std::bit_cast<float>(m.aot_load32(monster + kMonsterPosition + 8u)) -
                                         std::bit_cast<float>(m.aot_load32(hunter + kHunterPosition + 8u));
                        const auto it = pulled.find(monster);
                        if (std::hypot(dx, dz) < 3000.0f || (it != pulled.end() && it->second == mhfu::overlay_changes()))
                            continue;
                        pulled[monster] = mhfu::overlay_changes();
                    }
                    m.aot_store16(monster + kMonsterArea, static_cast<std::uint16_t>(here));
                    for (std::uint32_t i = 0; i < 3u; ++i)
                        m.aot_store32(monster + kMonsterPosition + i * 4u,
                                      m.aot_load32(hunter + kHunterPosition + i * 4u));
                    // PSPRECOMP_MHFU_SUMMON_AT=dx,dz: how far from him (800,0).
                    static const std::pair<float, float> off = [] {
                        float dx = 800.0f, dz = 0.0f;
                        if (const char *v = std::getenv("PSPRECOMP_MHFU_SUMMON_AT")) std::sscanf(v, "%f,%f", &dx, &dz);
                        return std::pair{dx, dz};
                    }();
                    for (const auto &[o, d] : {std::pair{0u, off.first}, std::pair{8u, off.second}})
                        m.aot_store32(monster + kMonsterPosition + o, std::bit_cast<std::uint32_t>(std::bit_cast<float>(m.aot_load32(hunter + kHunterPosition + o)) + d));
                    std::fprintf(stderr, "[mhfu] test summon: kind %d moved from area %d to %d\n", kind, there,
                                 static_cast<int>(here));
                }
        }
        // The mod HUD list is drawn every present and refilled every vblank:
        // start it empty here, before the editor and the Living World add to
        // it (once only the Living World did this, so without it the list was
        // never cleared and old panel text stayed on screen).
        vcs::mod::render_begin_frame();
        mhfu::slots_vblank(m);
        if (runtime_ != nullptr) { mhfu::SlowHookTimer timer("village"); mhfu::village_vblank(*runtime_); }
        if (runtime_ != nullptr) {
            mhfu::StageEditView view;
            host::Vec3 at;
            if (hunter_object(m) != 0u && player_position(at)) {
                view.hunter = true;
                view.hunter_pos[0] = at.x;
                view.hunter_pos[1] = at.y;
                view.hunter_pos[2] = at.z;
                if (std::int32_t area = -1; area_id(area)) view.area = area;
            }
            if (const std::uint32_t cam = m.aot_load32(kActiveCamera); in_ram(cam)) {
                view.camera = true;
                for (std::uint32_t k = 0; k < 3u; ++k) {
                    view.eye[k] = std::bit_cast<float>(m.aot_load32(cam + 0x20u + 4u * k));
                    view.target[k] = std::bit_cast<float>(m.aot_load32(cam + 0x30u + 4u * k));
                }
            }
            mhfu::camera_test_view(view.eye, view.target);
            view.view_turn = mhfu::modern_controls_view_turn();
            mhfu::SlowHookTimer timer("stage edit");
            mhfu::stage_edit_vblank(*runtime_, view);
            mhfu::photo_vblank(m, view);
            // Out of a copied house's door: at the copy, turned as it is (the
            // heading is in the camera's followed hunter, not in the object
            // with the position; both fields, as in aim_at).
            if (float back[3], turn = 0.0f; mhfu::stage_edit_take_return(back, turn) && teleport({back[0], back[1], back[2]})) {
                const auto by = static_cast<std::int32_t>(std::lround(turn * (65536.0f / 6.28318530718f)));
                if (const std::uint32_t hunter = followed_hunter(m); hunter != 0u && by != 0) {
                    for (const std::uint32_t field : {kFacing, kAimHeading})
                        m.aot_store16(hunter + field, static_cast<std::uint16_t>(m.aot_load16(hunter + field) + by));
                }
            }
            mhfu::map_look_vblank(*runtime_, view.camera ? view.eye : nullptr, view.target, view.hunter ? view.hunter_pos : nullptr);
            mhfu::canteen_vblank(*runtime_, view.camera ? view.eye : nullptr, view.hunter ? view.hunter_pos : nullptr);
            if (float to[3]; mhfu::canteen_take_arrival(to)) teleport({to[0], to[1], to[2]});
            // PSPRECOMP_MHFU_PUT=vblank:x,y,z;...: puts the hunter there (tests of
            // places a save cannot walk to).
            static const char *put = std::getenv("PSPRECOMP_MHFU_PUT");
            for (const char *p = put; p != nullptr && *p != 0;) {
                unsigned long long when = 0u;
                float x = 0.0f, y = 0.0f, z = 0.0f;
                if (std::sscanf(p, "%llu:%f,%f,%f", &when, &x, &y, &z) == 4 && when == display_frame_ && teleport({x, y, z}))
                    std::fprintf(stderr, "[mhfu] test: the hunter is put at (%.0f, %.0f, %.0f), vblank %llu\n", x, y, z, when);
                p = std::strchr(p, ';');
                if (p != nullptr) ++p;
            }
        }
        // Living World mode (off unless PSPRECOMP_MHFU_LIVING_WORLD=1).
        if (mhfu::world_enabled()) {
            static MhfuAdapter *self = nullptr;
            self = this;
            mhfu::WorldFrame frame;
            frame.memory = &m;
            frame.hunt = std::strstr(mhfu::resident_overlay(0), "game_task") != nullptr;
            frame.menu_open = mhfu::modern_controls_menu_open();
            std::int32_t area = -1;
            frame.area = area_id(area) ? static_cast<int>(area) : -1;
            frame.hunter = hunter_object(m);
            frame.monsters = monster_objects(m);
            frame.captured = mhfu::captured_monsters(m, frame.monsters);
            frame.teleport = [](float x, float y, float z) { return self != nullptr && self->teleport(host::Vec3{x, y, z}); };
            frame.collision = [](std::vector<host::CollisionTriangle> &out, std::uint64_t &revision) { return self != nullptr && self->collision_mesh(out, revision); };
            frame.landmarks = [](std::vector<host::Landmark> &out) { return self != nullptr && self->landmarks(out); };
            mhfu::SlowHookTimer timer("living world");
            mhfu::world_vblank(frame);
            if (runtime_ != nullptr) mhfu::field_vblank(*runtime_, frame);
            if (runtime_ != nullptr) {
                host::Vec3 at;
                const bool there = frame.hunter != 0u && player_position(at);
                const float where[3] = {at.x, at.y, at.z};
                mhfu::guild_board_vblank(*runtime_, frame.area, there ? where : nullptr);
            }
            mhfu::roam_gate_vblank(m, frame.hunt, frame.hunter);
            if (runtime_ != nullptr) mhfu::pack_vblank(*runtime_, frame);   // before the counter is laid out, and the save
            if (runtime_ != nullptr && !frame.hunt && frame.hunter != 0u) { mhfu::shelf_vblank(*runtime_); mhfu::asks_vblank(*runtime_); }
            mhfu::guild_player_quest(m, frame.hunt, frame.area);
            mhfu::guild_vblank(frame.hunt || std::strstr(mhfu::resident_overlay(0), "lobby_task") != nullptr, frame.hunt);
        }
    }

    bool player_health(float &hp, float &max) const override {
        if (runtime_ == nullptr) return false;
        GuestMemory &m = runtime_->memory();
        const std::uint32_t hunter = hunter_object(m);
        if (hunter == 0u) return false;
        hp = static_cast<std::int16_t>(m.aot_load16(hunter + kHunterHp));
        max = static_cast<std::int16_t>(m.aot_load16(hunter + kHunterMaxHp));
        return true;
    }
    bool set_player_health(float hp) override {
        if (runtime_ == nullptr) return false;
        GuestMemory &m = runtime_->memory();
        const std::uint32_t hunter = hunter_object(m);
        if (hunter == 0u) return false;
        m.aot_store16(hunter + kHunterHp, static_cast<std::uint16_t>(std::clamp(hp, 0.0f, 200.0f)));
        return true;
    }
    // Monsters on the current map (big and small); id = guest address.
    bool actors(std::vector<host::Actor> &out) const override {
        out.clear();
        if (runtime_ == nullptr) return false;
        GuestMemory &m = runtime_->memory();
        const auto f = [&](std::uint32_t a) { return std::bit_cast<float>(m.aot_load32(a)); };
        for (const std::uint32_t monster : monster_objects(m)) {
            host::Actor actor;
            actor.id = monster;
            actor.kind = m.aot_load8(monster + kMonsterKind);
            actor.position = {f(monster + kMonsterPosition), f(monster + kMonsterPosition + 4u),
                              f(monster + kMonsterPosition + 8u)};
            actor.hp = static_cast<std::int16_t>(m.aot_load16(monster + kMonsterHp));
            actor.carves_left = m.aot_load8(monster + kMonsterCarves);
            actor.area = m.aot_load16(monster + kMonsterArea);
            out.push_back(actor);
        }
        return true;
    }

private:
    static std::uint32_t followed_hunter(GuestMemory &m) {
        const std::uint32_t camera = m.aot_load32(kActiveCamera);
        if (!in_ram(camera)) return 0u;
        const std::uint32_t hunter = m.aot_load32(camera + kFollowedHunter);
        return in_ram(hunter) ? hunter : 0u;
    }
    // The bow's weapon class: the index whose jump-table entry is the bow's
    // case (only while game_task, which holds both, is loaded); -1 if not.
    static std::int32_t bow_class(GuestMemory &m) {
        for (std::uint32_t i = 0; i < kWeaponClasses; ++i)
            if (m.aot_load32(kWeaponJumpTable + i * 4u) == kBowCase) return static_cast<std::int32_t>(i);
        return -1;
    }
    psprecomp::Runtime *runtime_{nullptr};
    struct MeshCache {
        std::uint32_t first{}, count{};  // offset from 0x08800000, triangles
        float min_x{}, max_x{}, min_z{}, max_z{};
        std::uint64_t revision{};
        std::uint32_t checks{};
        std::uint32_t overlay_changes{}, rescans{};
    };
    mutable MeshCache mesh_cache_;
    struct PadCache {
        std::uint64_t revision{~0ull};
        std::uint64_t calls{};
        std::uint64_t overlay_changes{~0ull};
        std::uint64_t stale_revision{~0ull};  // the mesh revision when the area changed
        std::vector<host::Vec3> vertices;  // exit-pad floor triangle corners
    };
    mutable PadCache pad_cache_;
};

} // namespace
} // namespace mhfu

host::GameAdapter &host::profile_game_adapter() {
    static mhfu::MhfuAdapter adapter;
    return adapter;
}
