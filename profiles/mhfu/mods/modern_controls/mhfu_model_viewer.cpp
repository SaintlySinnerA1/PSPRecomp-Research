// The model viewer of the shops and the armorcraft with the mouse.
//
// SELECT shows a model of the armour or weapon the list is on, in a window of
// its own (lobby_task, class 0x089BB0D8; drawn by 0x09AB5890). The game lets
// the stick move it and L double it, but never turns it. Here F opens and
// closes it, holding the left button on it turns it, and the wheel zooms.
//
// Its draw makes the model's place and turn afresh each time and writes them
// into the skeleton's roots, node + 0x150, just before it works out the bones
// (0x088640F8). Turning the roots there, all round one point, turns the whole
// model whatever parts it has, and nothing is left behind when we stop. For
// one kind of weapon it does that again for its first root alone (0x09AB6F8C).
// The hair style screen draws a second model beside the first and places it by
// the yaw only: there the drag turns that, and the game's own slow spin waits.
//
// Where the list is: M = *(0x09B22E70); M[0] 0xA the shops, 0xB the
// armorcraft, both with the list at M + 0x40; 0x2A the hair styles, at
// M + 0x12B10. The same list also asks questions and shows the hunter's own box;
// the tests in look() are the game's own for whether SELECT does anything.
// PSPRECOMP_MHFU_MODEL_VIEWER=0: the game's own viewer (a control).

#include "mhfu_model_viewer.hpp"

#include "display_window.hpp"
#include "mhfu_controls.hpp"
#include "mhfu_key_caps.hpp"
#include "mhfu_overlays.hpp"
#include "psprecomp/guest_memory.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace mhfu {
namespace {

using psprecomp::AllegrexContext;
using psprecomp::GuestMemory;
using psprecomp::Runtime;

constexpr std::uint32_t kPose = 0x088640F8u, kPoseReturn = 0x09AB62BCu, kPoseReturnFirst = 0x09AB6F94u;
constexpr std::uint32_t kDrawStart = 0x09AB5890u, kDrawStartWord = 0x27BDFD90u;   // addiu sp, sp, -0x270
constexpr std::uint32_t kShopTask = 0x09B22E70u;
constexpr std::uint32_t kTables = 0x09B07DD0u;   // 0x40 a row, by P + 0x10F0: +0x20 where it stands, +0x30 its scale
constexpr std::uint32_t kGameSysPointer = 0x089CC558u, kModelsOpen = 0x6ADDEu;   // not 0: models open by themselves
constexpr std::uint32_t kActiveCamera = 0x089CBD04u;   // its first word: how wide it sees, degrees
constexpr float kViewerEye = 500.0f;   // the viewer's own camera: straight ahead, looking at 0, 0, 0
constexpr float kYawPerPixel = 0.016f, kPitchPerPixel = 0.012f, kMostPitch = 1.2f;
constexpr float kNotch = 1.15f, kLeastZoom = 0.6f, kMostZoom = 3.0f;

Runtime::RecompiledFunction g_pose = nullptr;
bool g_on = false;
struct Seen {
    bool there{}, open{}, closes{}, hair{};
    std::uint32_t model{};    // the viewer's object
    std::uint32_t what{};     // which item, to begin afresh with another
    int x0{}, y0{}, x1{}, y1{};
};
Seen g_seen;
ViewerTurn g_turn;
float g_zoom_to = 1.0f;
bool g_dragging = false;
std::uint32_t g_presses = 0u;
float g_last_x = 0.0f, g_last_y = 0.0f;
float g_hair_yaw = 0.0f;
std::uint32_t g_told = 0u;   // the log has said that a turn reached the model

bool in_ram(std::uint32_t a) { return a >= 0x08800000u && a < 0x0A000000u; }

Seen look(const GuestMemory &m) {
    Seen s;
    if (std::strstr(resident_overlay(0), "lobby_task") == nullptr) return s;
    const std::uint32_t task = m.load32(kShopTask);
    if (!in_ram(task) || m.load32(kDrawStart) != kDrawStartWord) return s;
    const std::uint32_t state = m.load32(task), sys = m.load32(kGameSysPointer);
    s.closes = in_ram(sys) && m.load8(sys + kModelsOpen) == 0u;
    if (state == 0xAu || state == 0xBu) {
        const std::uint32_t list = task + 0x40u, entries = m.load32(list + 0x10u);
        const std::uint8_t kind = m.load8(list + 0x29u), tab = m.load8(list + 0x21u);
        // The shops: the list is step 6 with kind 1 (7 asks "buy it anyway?"). The
        // armorcraft: 6 with kind 2 (4 is what the hunter owns), and 7.
        const bool listens = state == 0xAu ? tab == 6u && kind == 1u : (tab == 6u && kind == 2u) || (tab == 7u && m.load32(list + 0x48u) != 0u);
        if (!in_ram(entries) || !listens) return s;
        const std::uint32_t at = m.load32(list + 0x40u), entry = entries + at * 16u;
        s.there = at < 0x1000u && (m.load32(list + 0x4Cu) & 0x10u) == 0u && m.load16(entry + 8u) != 2u;
        s.model = m.load32(list + 0x9E0Cu);
        s.open = s.there && m.load8(list + 0x2Bu) == 0u && m.load8(list + 0x2Cu) == 0u && in_ram(s.model);
        s.what = m.load8(entry + 0xAu) << 16u | m.load16(entry + 0xCu);
    } else if (state == 0x2Au) {
        const std::uint32_t hair = task + 0x12B10u;
        // Row 1 of its first menu: 1 the styles, 2 the colour, and then a question.
        const std::uint8_t step = m.load8(hair + 0x2Au);
        if (m.load8(hair + 1u) != 1u || m.load8(hair + 0x10u) != 1u || (step != 1u && step != 2u)) return s;
        s.hair = true;
        s.there = step == 1u || m.load8(hair + 3u) == 0u;
        s.model = m.load32(hair + 0x34u);
        s.open = m.load8(hair + 0x2Eu) == 1u && in_ram(s.model);
    }
    if (s.open) {
        if (m.load8(s.model + 0x10FEu) == 0u) s.x0 = 12, s.y0 = 108, s.x1 = 227, s.y1 = 251;
        else s.x0 = 24, s.y0 = 44, s.x1 = 199, s.y1 = 195;
    }
    return s;
}
bool on_model(float x, float y) {
    return g_seen.open && x >= static_cast<float>(g_seen.x0) && x < static_cast<float>(g_seen.x1) && y >= static_cast<float>(g_seen.y0) && y < static_cast<float>(g_seen.y1);
}

float load_f(const GuestMemory &m, std::uint32_t at) { return std::bit_cast<float>(m.load32(at)); }

void pose_hook(Runtime &rt, AllegrexContext &ctx) {
    const std::uint32_t from = ctx.gpr[31];
    if ((from == kPoseReturn || from == kPoseReturnFirst) && g_on && std::strstr(resident_overlay(0), "lobby_task") != nullptr) {
        GuestMemory &m = rt.memory();
        const std::uint32_t skeleton = ctx.gpr[4], model = ctx.gpr[20];
        const bool turned = g_turn.yaw != 0.0f || g_turn.pitch != 0.0f || g_turn.zoom != 1.0f;
        const std::uint8_t row = in_ram(model) ? m.load8(model + 0x10F0u) : 0xFFu;
        if (turned && model == g_seen.model && row < 0x11u && in_ram(skeleton)) {
            // Round where it stands: that is the middle of a piece of armour, but
            // a weapon's grip. A weapon turns round the middle of its window.
            const std::uint32_t table = kTables + row * 0x40u;
            std::array<float, 3> pivot{};
            for (std::uint32_t k = 0; k < 3u; ++k)
                pivot[k] = load_f(m, model + 0x1100u + k * 4u) + load_f(m, table + 0x20u + k * 4u) + load_f(m, model + 0x200u + k * 4u);
            if (m.load8(model + 0x10F1u) >= 5u) {
                const std::uint32_t camera = m.load32(kActiveCamera);
                const float degrees = in_ram(camera) ? load_f(m, camera) : 0.0f;
                const float fov = degrees > 5.0f && degrees < 90.0f ? degrees : 30.0f;
                const float units = kViewerEye * std::tan(fov * 0.00872665f) / 136.0f;   // to a pixel of the game's
                pivot[0] = (static_cast<float>(g_seen.x0 + g_seen.x1) * 0.5f - 240.0f) * units;
                pivot[1] = (136.0f - static_cast<float>(g_seen.y0 + g_seen.y1) * 0.5f) * units;
            }
            const std::uint32_t roots = from == kPoseReturnFirst ? 1u : std::min<std::uint32_t>(m.load16(skeleton + 0x120u), 4u);
            for (std::uint32_t i = 0; i < roots; ++i) {
                const std::uint32_t node = m.load32(skeleton + 0x110u + i * 4u);
                if (!in_ram(node)) break;
                std::array<std::array<float, 3>, 4> rows{};
                for (std::uint32_t r = 0; r < 4u; ++r) for (std::uint32_t k = 0; k < 3u; ++k) rows[r][k] = load_f(m, node + 0x150u + r * 16u + k * 4u);
                turn_node(rows, pivot, g_turn);
                if (i == 0u && g_told != 1u && std::getenv("PSPRECOMP_INPUT_DIAG") != nullptr) {
                    g_told = 1u;
                    std::fprintf(stderr, "[model-viewer] %u part%s drawn turned\n", roots, roots == 1u ? "" : "s");
                }
                for (std::uint32_t r = 0; r < 4u; ++r) for (std::uint32_t k = 0; k < 3u; ++k) m.store32(node + 0x150u + r * 16u + k * 4u, std::bit_cast<std::uint32_t>(rows[r][k]));
            }
        }
    }
    g_pose(rt, ctx);
}

} // namespace

bool model_viewer_open() { return g_on && g_seen.open; }
bool model_viewer_stays() { return model_viewer_open() && g_seen.closes; }

void model_viewer_frame(GuestMemory &m) {
    if (!g_on) return;
    const Seen now = look(m);
    if (now.open != g_seen.open || now.what != g_seen.what || now.model != g_seen.model) {
        if (now.open != g_seen.open && std::getenv("PSPRECOMP_INPUT_DIAG") != nullptr) std::fprintf(stderr, "[model-viewer] %s\n", now.open ? "open" : "closed");
        g_turn = {};
        g_zoom_to = 1.0f;
        g_dragging = false;
        g_told = 0u;
        vcs::display_window_set_menu_drag(now.open);
    }
    g_seen = now;
    const vcs::HeldPointer p = vcs::display_window_menu_pointer();
    const float x = p.u * 480.0f, y = p.v * 272.0f;
    // A model that opens by itself (an option of the game's) leaves the wheel to
    // the list, but for the pointer on it. The hair's does not zoom.
    modern_controls_set_viewer(now.there, now.open, now.closes, now.open && !now.hair && (now.closes || g_dragging || on_model(x, y)));
    const bool new_press = p.presses != g_presses;
    g_presses = p.presses;
    if (!now.open) return;
    if (new_press && p.down && on_model(p.down_u * 480.0f, p.down_v * 272.0f)) {
        g_dragging = true;
        g_last_x = p.down_u * 480.0f;
        g_last_y = p.down_v * 272.0f;
        if (now.hair) g_hair_yaw = static_cast<float>(m.load32(now.model + 0x1F4u) & 0xFFFFu);
    }
    static const bool log = std::getenv("PSPRECOMP_INPUT_DIAG") != nullptr;
    if (!p.down) {
        if (g_dragging && log) std::fprintf(stderr, "[model-viewer] turned to %.2f, tilted %.2f\n", now.hair ? g_hair_yaw : g_turn.yaw, g_turn.pitch);
        g_dragging = false;
    }
    if (g_dragging) {
        const float dx = x - g_last_x, dy = y - g_last_y;
        g_last_x = x;
        g_last_y = y;
        if (now.hair) {
            g_hair_yaw = std::remainder(g_hair_yaw + dx * kYawPerPixel * 10430.378f, 65536.0f);   // 65536 a full circle
            m.store32(now.model + 0x1F4u, static_cast<std::uint32_t>(static_cast<std::int32_t>(g_hair_yaw)) & 0xFFFFu);
        } else {
            g_turn.yaw = std::remainder(g_turn.yaw + dx * kYawPerPixel, 6.2831853f);
            g_turn.pitch = std::clamp(g_turn.pitch + dy * kPitchPerPixel, -kMostPitch, kMostPitch);
        }
    }
    if (const int notches = modern_controls_take_viewer_wheel(); notches != 0 && !now.hair)
        g_zoom_to = std::clamp(g_zoom_to * std::pow(kNotch, static_cast<float>(notches)), kLeastZoom, kMostZoom);
    g_turn.zoom += (g_zoom_to - g_turn.zoom) * 0.4f;   // over a few frames
    if (g_turn.zoom != g_zoom_to && std::abs(g_turn.zoom - g_zoom_to) < 0.002f) {
        g_turn.zoom = g_zoom_to;
        if (log) std::fprintf(stderr, "[model-viewer] %.2f times as big\n", g_turn.zoom);
    }
}

bool model_viewer_pointer(float x, float y, bool click) {
    if (!model_viewer_open()) return false;
    if (g_dragging || on_model(x, y)) return true;
    // On its way to the model the pointer crosses the list; were it to choose
    // rows there, the model would close (one that opens by itself comes back).
    return !click && g_seen.closes;
}

int model_viewer_key(std::uint32_t from, PspButton button) {
    if (!model_viewer_open()) return 0;
    if (from == 0x09A85F34u && button == PspButton::Stick) return kDragTurn;
    if (from == 0x09A85FA0u && button == PspButton::L) return kWheelBoth;
    return 0;
}
const char *model_viewer_word(std::uint32_t from, const std::string &own) {
    if (!model_viewer_open()) return nullptr;
    if (from == 0x09A86018u) return own.starts_with("Zoom") ? "Zoom" : nullptr;   // "Zoom In", "Zoom +"
    if (from != 0x09A85F78u) return nullptr;
    if (own == "Move") return "Turn";
    if (own.starts_with("D") && own.ends_with("placer")) return "Tourner";
    if (own == "Bewegen") return "Drehen";
    if (own == "Muovi") return "Ruota";
    if (own == "Mover") return "Girar";
    return nullptr;
}

void install_model_viewer(Runtime &rt) {
    if (!modern_controls_enabled()) return;
    if (const char *e = std::getenv("PSPRECOMP_MHFU_MODEL_VIEWER"); e != nullptr && *e == '0') return;
    g_pose = rt.function_at(kPose);
    if (g_pose == nullptr) return;
    rt.register_function(kPose, &pose_hook, "mhfu_viewer_pose_hook");
    rt.set_guest_hook(kPose, true);
    g_on = true;
}

} // namespace mhfu
