// HLE for the MHFU imports the forked Coded Arms host did not cover and that
// need no scheduler state (those live in vcs_profile.cpp). Each NID's name was
// checked against its call site in BOOT.BIN.
#include "mhfu_draw_room.hpp"
#include "mhfu_hle.hpp"

#include "mod_hooks.hpp"
#include "psp_host_shared.hpp"
#include "psprecomp/runtime.hpp"

#include <cstdint>
#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>

namespace mhfu {
namespace {

using psprecomp::AllegrexContext;
using psprecomp::Runtime;

// On-screen keyboard (sceUtilityOsk*), used to name the hunter. No keyboard
// UI yet: the dialog accepts at once with MHFU_OSK_TEXT, else the game's
// initial text, else "Hunter". Statuses follow the common utility dialog:
// 0 none, 1 initialize, 2 running, 3 finished, 4 shutdown.
std::uint32_t osk_params = 0u;
std::uint32_t osk_status = 0u;

// SceUtilityOskParams: common (48 bytes), fieldCount @48, fields @52, state @56.
// SceUtilityOskData (52 bytes): intext @32, outtextlength @36, outtext @40,
// result @44, outtextlimit @48.
void osk_accept(Runtime &rt) {
    auto &memory = rt.memory();
    if (!memory.contains(osk_params, 64u)) return;
    const std::uint32_t count = memory.load32(osk_params + 48u);
    const std::uint32_t fields = memory.load32(osk_params + 52u);
    for (std::uint32_t i = 0u; i < count && i < 8u; ++i) {
        const std::uint32_t field = fields + i * 52u;
        if (!memory.contains(field, 52u)) break;
        std::u16string text;
        if (const char *env = std::getenv("MHFU_OSK_TEXT"); env != nullptr && *env != 0) {
            for (const char *c = env; *c; ++c) text.push_back(static_cast<unsigned char>(*c));
        } else if (const std::uint32_t intext = memory.load32(field + 32u); intext != 0u) {
            for (std::uint32_t a = intext; memory.contains(a, 2u) && text.size() < 256u; a += 2u) {
                const std::uint16_t ch = memory.load16(a);
                if (ch == 0u) break;
                text.push_back(ch);
            }
        }
        if (text.empty()) text = u"Hunter";
        const std::uint32_t length = memory.load32(field + 36u);  // units incl. terminator
        const std::uint32_t limit = memory.load32(field + 48u);
        std::size_t max_chars = length > 0u ? length - 1u : 0u;
        if (limit != 0u) max_chars = std::min<std::size_t>(max_chars, limit);
        if (text.size() > max_chars) text.resize(max_chars);
        const std::uint32_t outtext = memory.load32(field + 40u);
        if (length != 0u && memory.contains(outtext, length * 2u)) {
            for (std::size_t c = 0u; c < text.size(); ++c) memory.store16(outtext + static_cast<std::uint32_t>(c * 2u), text[c]);
            memory.store16(outtext + static_cast<std::uint32_t>(text.size() * 2u), 0u);
        }
        memory.store32(field + 44u, 2u);  // PSP_UTILITY_OSK_RESULT_CHANGED
    }
    memory.store32(osk_params + 28u, 0u);  // common.result
}

// sceKernelGetModuleId / ...ByAddress: one module, the game's own.
constexpr std::uint32_t kGameModuleUid = 0x00001001u;

// PSPRECOMP_GAME_PRINT=1: print the game's own debug messages. 0x0880D9EC is
// the game's printf (format in a0, arguments in a1..t3); retail builds send it
// nowhere. Found from the sound driver's "[PSP]" "(ERR)" "Unknown command
// '%08X'" calls (2026-12-10). Handles %d %i %u %x %X %s %c %p and widths.
constexpr std::uint32_t kGamePrintf = 0x0880D9ECu;

std::string read_guest_string(Runtime &rt, std::uint32_t address, std::size_t limit = 256u) {
    std::string out;
    for (std::size_t i = 0; i < limit && rt.memory().contains(address + i, 1u); ++i) {
        const char c = static_cast<char>(rt.memory().load8(address + static_cast<std::uint32_t>(i)));
        if (c == '\0') break;
        out.push_back(c);
    }
    return out;
}

bool on_game_print(Runtime &rt, AllegrexContext &ctx, vcs::mod::HookPhase phase) {
    if (phase != vcs::mod::HookPhase::before) return false;
    static int printed = 0;
    if (++printed > 2000) return false;
    const std::string format = read_guest_string(rt, ctx.gpr[4]);
    const std::uint32_t args[7] = {ctx.gpr[5], ctx.gpr[6], ctx.gpr[7], ctx.gpr[8], ctx.gpr[9], ctx.gpr[10], ctx.gpr[11]};
    std::size_t next = 0u;
    std::string out;
    for (std::size_t i = 0; i < format.size(); ++i) {
        if (format[i] != '%' || i + 1 >= format.size()) { out.push_back(format[i]); continue; }
        std::size_t j = i + 1;
        std::string spec = "%";
        while (j < format.size() && std::strchr("-+ #0123456789.l", format[j]) != nullptr) {
            if (format[j] != 'l') spec.push_back(format[j]);
            ++j;
        }
        if (j >= format.size()) break;
        const char conv = format[j];
        i = j;
        if (conv == '%') { out.push_back('%'); continue; }
        const std::uint32_t value = next < 7u ? args[next++] : 0u;
        char buffer[300];
        if (conv == 's') {
            const std::string text = read_guest_string(rt, value);
            std::snprintf(buffer, sizeof buffer, (spec + "s").c_str(), text.c_str());
        } else if (conv == 'd' || conv == 'i') {
            std::snprintf(buffer, sizeof buffer, (spec + "d").c_str(), static_cast<std::int32_t>(value));
        } else if (conv == 'u' || conv == 'x' || conv == 'X' || conv == 'c' || conv == 'o') {
            std::snprintf(buffer, sizeof buffer, (spec + conv).c_str(), value);
        } else if (conv == 'p') {
            std::snprintf(buffer, sizeof buffer, "0x%08X", value);
        } else {
            std::snprintf(buffer, sizeof buffer, "<%%%c?>", conv);
        }
        out += buffer;
    }
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    std::cerr << "[game-print] " << out << "  (ra=0x" << std::hex << ctx.gpr[31] << std::dec << ")\n";
    return false;
}

void install_game_print(Runtime &runtime) {
    const char *env = std::getenv("PSPRECOMP_GAME_PRINT");
    if (env == nullptr || *env == '\0' || *env == '0') return;
    try {
        vcs::mod::install_mod_hooks(runtime);
        vcs::mod::set_native_hook(runtime, kGamePrintf, on_game_print);
        std::cerr << "[game-print] hooked the game's printf\n";
    } catch (const std::exception &error) {
        std::cerr << "[game-print] cannot hook: " << error.what() << "\n";
    }
}

} // namespace

namespace {
// The game starts a frame by waiting, in a loop with no system call, for a
// byte its GE callback sets (0x08A62D65, read by sub_088597BC). On the PSP an
// interrupt runs the callback. With the GE on its own thread
// (PSPRECOMP_GE_ASYNC=1) the callback waits for the game's next system call,
// which that loop never makes: the game hung at boot (vblank 6). The hook
// finishes the GE work and starts its callbacks before the loop.
constexpr std::uint32_t kGeFlagWait = 0x088597BCu;
Runtime::RecompiledFunction g_ge_flag_wait = nullptr;

void ge_flag_wait_hook(Runtime &runtime, AllegrexContext &ctx) {
    ctx.pc = kGeFlagWait;
    if (vcs::host_ge_settle_for_poll(runtime, ctx)) return;
    g_ge_flag_wait(runtime, ctx);
}

// MHFU draws on its own GE thread by default (2026-12-21: the village's median
// picture 40.8 -> 37.1 ms, pictures unchanged, every MHFU test passes);
// PSPRECOMP_GE_ASYNC=0 turns it off. This runs before the first GE list, so
// the shared switch (read once, at the first list) sees the default.
void install_ge_flag_wait(Runtime &runtime) {
    if (const char *set = std::getenv("PSPRECOMP_GE_ASYNC"); set == nullptr || *set == 0)
        _putenv_s("PSPRECOMP_GE_ASYNC", "1");
    // MHFU also skins and lights its characters on the GPU (ge_renderer.cpp
    // gpu_skin_enabled); PSPRECOMP_GE_GPU_SKIN=0 decodes them on the CPU.
    if (const char *set = std::getenv("PSPRECOMP_GE_GPU_SKIN"); set == nullptr || *set == 0)
        _putenv_s("PSPRECOMP_GE_GPU_SKIN", "1");
    const char *async = std::getenv("PSPRECOMP_GE_ASYNC");
    if (async == nullptr || *async == '\0' || std::strcmp(async, "0") == 0) return;
    g_ge_flag_wait = runtime.function_at(kGeFlagWait);
    if (g_ge_flag_wait == nullptr) {
        std::fprintf(stderr, "[mhfu] GE flag wait 0x%08X not found; the GE thread may hang the game\n", kGeFlagWait);
        return;
    }
    runtime.register_function(kGeFlagWait, &ge_flag_wait_hook, "mhfu_ge_flag_wait_hook");
    // Callers in the same generated unit must leave it to reach the hook.
    runtime.set_guest_hook(kGeFlagWait, true);
}
} // namespace

void install_hle(Runtime &runtime) {
    install_ge_flag_wait(runtime);
    // Names for every MHFU import, so a missing one stops with its name.
#define MHFU_NID(library, nid, name) runtime.nids().add(library, nid, name);
#include "mhfu_nid_names.inc"
#undef MHFU_NID
    install_font_hle(runtime);
    // Infrastructure / HTTP / ad-hoc networking (the Download menu and online
    // play) is not emulated yet: every such import fails with a generic
    // "not available" error, so reaching those menus shows the game's own
    // network error instead of stopping the run. Registered first: anything
    // implemented later for the same NID simply replaces it.
    static constexpr struct { const char *library; std::uint32_t nid; } kUnavailableNetwork[] = {
{"sceHttp", 0x0282A3BDu},
        {"sceHttp", 0x0B12ABFBu},
        {"sceHttp", 0x1F0FC3E3u},
        {"sceHttp", 0x2255551Eu},
        {"sceHttp", 0x3EABA285u},
        {"sceHttp", 0x4CC7D78Fu},
        {"sceHttp", 0x5152773Bu},
        {"sceHttp", 0x87797BDDu},
        {"sceHttp", 0x8ACD1F73u},
        {"sceHttp", 0x9988172Du},
        {"sceHttp", 0x9B1F1F36u},
        {"sceHttp", 0xA4496DE5u},
        {"sceHttp", 0xA5512E01u},
        {"sceHttp", 0xAB1540D5u},
        {"sceHttp", 0xAB1ABE07u},
        {"sceHttp", 0xAE948FEEu},
        {"sceHttp", 0xB509B09Eu},
        {"sceHttp", 0xBB70706Fu},
        {"sceHttp", 0xC10B6BD9u},
        {"sceHttp", 0xCCBD167Au},
        {"sceHttp", 0xCDF8ECB9u},
        {"sceHttp", 0xD1C8945Eu},
        {"sceHttp", 0xDB266CCFu},
        {"sceHttp", 0xE4D21302u},
        {"sceHttp", 0xEDEEB999u},
        {"sceHttp", 0xF49934F6u},
        {"sceHttp", 0xF9D8EB63u},
        {"sceHttp", 0xFCF8C055u},
        {"sceNet", 0x50647530u},
        {"sceNetAdhoc", 0xB9685118u},
        {"sceNetAdhocDiscover", 0x52DE1B97u},
        {"sceNetAdhocDiscover", 0x941B3877u},
        {"sceNetAdhocDiscover", 0x944DDBC6u},
        {"sceNetAdhocDiscover", 0xA2246614u},
        {"sceNetAdhocDiscover", 0xA423A21Bu},
        {"sceNetAdhocctl", 0x81AEE1BEu},
        {"sceNetApctl", 0x24FE91A1u},
        {"sceNetApctl", 0x2BEFDF23u},
        {"sceNetApctl", 0x5963991Bu},
        {"sceNetApctl", 0x8ABADD51u},
        {"sceNetApctl", 0xB3EDD0ECu},
        {"sceNetApctl", 0xE2F91F9Bu},
        {"sceNetInet", 0x17943399u},
        {"sceNetInet", 0x1A33F9AEu},
        {"sceNetInet", 0x2FE71FE7u},
        {"sceNetInet", 0x410B34AAu},
        {"sceNetInet", 0x7AA671BCu},
        {"sceNetInet", 0x805502DDu},
        {"sceNetInet", 0x8B7B220Fu},
        {"sceNetInet", 0x8CA3A97Eu},
        {"sceNetInet", 0x8D7284EAu},
        {"sceNetInet", 0xA9ED66B9u},
        {"sceNetInet", 0xB3888AD4u},
        {"sceNetInet", 0xB75D5B0Au},
        {"sceNetInet", 0xCDA85C99u},
        {"sceNetInet", 0xD10A1A7Au},
        {"sceNetInet", 0xDB094E1Bu},
        {"sceNetInet", 0xE247B6D6u},
        {"sceSsl", 0x191CDEFFu},
        {"sceSsl", 0x957ECBE2u},
        {"sceUtility", 0x4DB1E739u},
    };
    for (const auto &import : kUnavailableNetwork)
        runtime.register_hle(import.library, import.nid, [](Runtime &, AllegrexContext &ctx) { ctx.set_gpr(2, 0x80410001u); });
    // WLAN: the game reads the MAC at character creation (hunter ID). Fixed,
    // locally administered address; the switch reads "off" so ad-hoc code
    // stays out of the way until networking exists.
    runtime.register_hle("sceWlanDrv", 0x0C622081u, [](Runtime &rt, AllegrexContext &ctx) {
        static constexpr std::uint8_t kMac[6] = {0x02, 0x4D, 0x48, 0x46, 0x55, 0x01};
        if (!rt.memory().contains(ctx.gpr[4], 6u)) { ctx.set_gpr(2, 0x80410D13u); return; }
        for (std::uint32_t i = 0; i < 6u; ++i) rt.memory().store8(ctx.gpr[4] + i, kMac[i]);
        ctx.set_gpr(2, 0u);
    });
    // PSPRECOMP_MHFU_WLAN_ON=1 (test): the switch reads "on", to see the
    // menus behind it (Training School Group Training). Ad-hoc calls still
    // fail as on a PSP with nobody near.
    runtime.register_hle("sceWlanDrv", 0xD7763699u, [](Runtime &, AllegrexContext &ctx) {
        static const bool on = [] { const char *v = std::getenv("PSPRECOMP_MHFU_WLAN_ON"); return v != nullptr && *v == '1'; }();
        ctx.set_gpr(2, on ? 1u : 0u);
    });

    // sceKernelPrintf(format, ...): libc's diagnostics ("libc:%s: should be
    // called from main thread"). The format is printed unexpanded.
    runtime.register_hle("SysMemUserForUser", 0x13A5ABEFu, [](Runtime &rt, AllegrexContext &ctx) {
        std::cerr << "[guest-printf] " << rt.memory().read_c_string(ctx.gpr[4], 256u) << '\n';
        ctx.set_gpr(2, 0u);
    });
    // sceKernelGetModuleId (exit path) and sceKernelGetModuleIdByAddress
    // (crt0, with &module_start).
    runtime.register_hle("ModuleMgrForUser", 0xF0A26395u, [](Runtime &, AllegrexContext &ctx) {
        ctx.set_gpr(2, kGameModuleUid);
    });
    runtime.register_hle("ModuleMgrForUser", 0xD8B73127u, [](Runtime &, AllegrexContext &ctx) {
        ctx.set_gpr(2, kGameModuleUid);
    });
    // sceKernelStopUnloadSelfModuleWithStatus: the game quit.
    runtime.register_hle("ModuleMgrForUser", 0x8F2DF740u, [](Runtime &rt, AllegrexContext &ctx) {
        ctx.set_gpr(2, 0u);
        rt.stop("game exited (sceKernelStopUnloadSelfModuleWithStatus " + std::to_string(ctx.gpr[4]) + ")");
    });
    // sceDmacMemcpy(dst, src, size): a DMA copy finishes before the caller
    // can observe it here.
    runtime.register_hle("sceDmac", 0x617F3FE6u, [](Runtime &rt, AllegrexContext &ctx) {
        const std::uint32_t dst = ctx.gpr[4], src = ctx.gpr[5], size = ctx.gpr[6];
        auto &memory = rt.memory();
        std::uint8_t *to = size != 0u ? memory.raw_pointer(dst, size) : nullptr;
        const std::uint8_t *from = size != 0u ? memory.raw_pointer(src, size) : nullptr;
        if (size != 0u && (to == nullptr || from == nullptr)) {
            ctx.set_gpr(2, 0x80000023u);  // SCE_KERNEL_ERROR_ILLEGAL_ADDR
            return;
        }
        if (size != 0u) std::memmove(to, from, size);
        // PSPRECOMP_DMAC_DIAG=1: log copies of 64 KB or more (frame-sized blocks).
        static const bool diag = std::getenv("PSPRECOMP_DMAC_DIAG") != nullptr;
        if (diag && size >= 0x10000u)
            std::cerr << "[dmac] dst=0x" << std::hex << dst << " src=0x" << src << " size=0x" << size
                      << " ra=0x" << ctx.gpr[31] << std::dec << "\n";
        ctx.set_gpr(2, 0u);
    });
    // __sceSasGetOutputmode(core): the host mixer always outputs stereo (0).
    runtime.register_hle("sceSasCore", 0xE175EF66u, [](Runtime &, AllegrexContext &ctx) { ctx.set_gpr(2, 0u); });
    runtime.register_hle("sceUtility", 0xF6269B82u, [](Runtime &, AllegrexContext &ctx) {  // OskInitStart
        osk_params = ctx.gpr[4];
        osk_status = 1u;
        ctx.set_gpr(2, 0u);
    });
    runtime.register_hle("sceUtility", 0xF3F76017u, [](Runtime &, AllegrexContext &ctx) {  // OskGetStatus
        const std::uint32_t status = osk_status;
        if (status == 1u) osk_status = 2u;
        else if (status == 4u) osk_status = 0u;
        ctx.set_gpr(2, status);
    });
    runtime.register_hle("sceUtility", 0x4B85C861u, [](Runtime &rt, AllegrexContext &ctx) {  // OskUpdate
        if (osk_status == 2u) {
            osk_accept(rt);
            osk_status = 3u;
        }
        ctx.set_gpr(2, 0u);
    });
    runtime.register_hle("sceUtility", 0x3DFAEBA9u, [](Runtime &, AllegrexContext &ctx) {  // OskShutdownStart
        if (osk_status == 3u) osk_status = 4u;
        ctx.set_gpr(2, 0u);
    });
    // sceUmdGetErrorStat: the virtual disc never errs.
    runtime.register_hle("sceUmdUser", 0x20628E6Fu, [](Runtime &, AllegrexContext &ctx) { ctx.set_gpr(2, 0u); });
    // sceUtilityLoadModule / sceUtilityUnloadModule(id): the modules (http,
    // ssl, ...) are HLE'd, so loading is bookkeeping only.
    runtime.register_hle("sceUtility", 0x2A2B3DE0u, [](Runtime &, AllegrexContext &ctx) { ctx.set_gpr(2, 0u); });
    runtime.register_hle("sceUtility", 0xE49BFE92u, [](Runtime &, AllegrexContext &ctx) { ctx.set_gpr(2, 0u); });
    // sceOpenPSIDGetOpenPSID(SceOpenPSID *): a fixed 16-byte console id.
    runtime.register_hle("sceOpenPSID", 0xC69BEBCEu, [](Runtime &rt, AllegrexContext &ctx) {
        static constexpr std::uint8_t kPsid[16] = {0x10, 0x02, 0x00, 0x01, 0x4D, 0x48, 0x46, 0x55,
                                                   0x50, 0x43, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01};
        if (ctx.gpr[4] != 0u) rt.memory().copy_in(ctx.gpr[4], kPsid);
        ctx.set_gpr(2, 0u);
    });
    install_draw_room(runtime);
    install_game_print(runtime);
}

} // namespace mhfu
