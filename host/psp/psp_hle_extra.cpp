// PSP imports Coded Arms (ULUS-10019) uses that the VCS-derived HLE in
// vcs_profile.cpp does not provide. Behaviour follows PPSSPP's HLE
// (Core/HLE/sceIo.cpp, sceUtility.cpp, sceImpose.cpp, ...), simplified where
// the host makes an operation instantaneous.
//
// Where an existing synchronous HLE already does the work (sceIoOpen,
// sceIoRead, ...), the asynchronous variant invokes it on a scratch context
// with the post-import hook paused, so pending guest callbacks are only ever
// started on the real context.
#include "psp_hle_extra.hpp"
#include "vcs_profile.hpp"

#include "psprecomp/common.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <iostream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace psprecomp {
using RuntimePostImportHook = void (*)(Runtime &, AllegrexContext &);
void set_runtime_post_import_hook(RuntimePostImportHook hook) noexcept;
RuntimePostImportHook runtime_post_import_hook() noexcept;
} // namespace psprecomp

namespace psphle {
namespace {

using psprecomp::AllegrexContext;
using psprecomp::Runtime;

constexpr std::uint32_t kErrorFileNotFound = 0x80010002u;
constexpr std::uint32_t kErrorFileExists = 0x80010011u;
constexpr std::uint32_t kErrorBadFd = 0x80020323u;
constexpr std::uint32_t kErrorNoAsync = 0x8002032Au;
constexpr std::uint32_t kErrorInvalidSystemParamId = 0x80110103u;
constexpr std::uint32_t kErrorAdhocNotInitialized = 0x80410712u;
constexpr std::uint32_t kErrorAdhocctlNotInitialized = 0x80410B08u;
constexpr std::uint32_t kErrorAdhocctlWlanSwitchOff = 0x80410B03u;
constexpr std::uint32_t kErrorAdhocctlTooManyHandlers = 0x80410B12u;

constexpr std::uint32_t kLanguageEnglish = 1u;
constexpr std::uint32_t kButtonCrossConfirm = 1u;

// Pending asynchronous I/O, keyed by fd. The host performs the operation at
// once, but (as PPSSPP's async I/O thread does) the result only becomes
// visible at ready_us on the guest clock: sceIoPollAsync reports busy until
// then and sceIoWaitAsync* blocks. Coded Arms' resource loader polls once per
// frame, and completing within the same call reorders its font tasks.
struct AsyncOperation {
    std::uint64_t result{};
    std::uint64_t ready_us{};
};
std::unordered_map<std::int32_t, AsyncOperation> async_results;

std::uint32_t impose_language = kLanguageEnglish;
std::uint32_t impose_button = kButtonCrossConfirm;

enum class DialogStatus : std::uint32_t { None = 0, Initialize = 1, Running = 2, Finished = 3, Shutdown = 4 };
DialogStatus msg_dialog_status = DialogStatus::None;
std::uint32_t msg_dialog_params = 0u;

void set_result(AllegrexContext &ctx, std::uint32_t value) { ctx.set_gpr(2, value); }

// Runs an already-registered HLE on a copy of the caller's context and returns
// that copy, so its argument registers and results never leak into the guest.
// Simulated I/O latency is off meanwhile: it would block (thread-switch) the
// scratch context instead of the caller.
AllegrexContext call_hle(Runtime &rt, const AllegrexContext &caller, const char *library,
                         std::uint32_t nid, std::initializer_list<std::uint32_t> args) {
    AllegrexContext scratch = caller;
    std::uint32_t reg = 4u;
    for (const std::uint32_t value : args) scratch.set_gpr(reg++, value);
    const auto hook = psprecomp::runtime_post_import_hook();
    psprecomp::set_runtime_post_import_hook(nullptr);
    vcs::set_io_timing_suppressed(true);
    rt.invoke_import(library, nid, scratch);
    vcs::set_io_timing_suppressed(false);
    psprecomp::set_runtime_post_import_hook(hook);
    return scratch;
}

void log_once(const std::string &message) {
    static std::unordered_set<std::string> seen;
    if (seen.insert(message).second) std::cerr << "[codedarms-hle] " << message << "\n";
}

bool async_io_diag() {
    static const bool enabled = std::getenv("PSPRECOMP_ASYNC_IO_DIAG") != nullptr;
    return enabled;
}

// Delays follow PPSSPP's I/O timing: UMD open 4 ms, read max(n/100, 100) us.
constexpr std::uint32_t kAsyncOpenUmdUs = 4000u;
constexpr std::uint32_t kAsyncSmallOpUs = 100u;
std::uint32_t async_read_us(std::uint32_t bytes) { return std::max<std::uint32_t>(bytes / 100u, 100u); }

void complete_async(AllegrexContext &ctx, std::int32_t fd, std::uint64_t result, std::uint32_t delay_us) {
    const std::uint64_t ready = vcs::guest_time_us() + (vcs::io_timing_enabled() ? delay_us : 0u);
    if (async_io_diag())
        std::cerr << "[async-io] start fd=" << fd << " result=" << psprecomp::hex32(static_cast<std::uint32_t>(result))
                  << " ready_in=" << (ready - vcs::guest_time_us()) << "us ra=" << psprecomp::hex32(ctx.gpr[31]) << "\n";
    async_results[fd] = AsyncOperation{result, ready};
    set_result(ctx, 0u);
}

// sceIoPollAsync (blocking=false) / sceIoWaitAsyncCB (blocking=true).
void collect_async(Runtime &rt, AllegrexContext &ctx, bool blocking) {
    const auto fd = static_cast<std::int32_t>(ctx.gpr[4]);
    const std::uint32_t result_address = ctx.gpr[5];
    const auto found = async_results.find(fd);
    if (found == async_results.end()) {
        if (async_io_diag()) std::cerr << "[async-io] collect fd=" << fd << " none\n";
        set_result(ctx, kErrorNoAsync);
        return;
    }
    const std::uint64_t now = vcs::guest_time_us();
    const bool busy = now < found->second.ready_us;
    if (async_io_diag())
        std::cerr << "[async-io] " << (blocking ? "wait" : "poll") << " fd=" << fd
                  << (busy ? " busy" : " done") << " ra=" << psprecomp::hex32(ctx.gpr[31]) << "\n";
    if (busy && !blocking) {
        set_result(ctx, 1u);
        return;
    }
    if (result_address != 0u && rt.memory().contains(result_address, 8u)) {
        rt.memory().store32(result_address, static_cast<std::uint32_t>(found->second.result));
        rt.memory().store32(result_address + 4u, static_cast<std::uint32_t>(found->second.result >> 32u));
    }
    const std::uint64_t remaining = busy ? found->second.ready_us - now : 0u;
    async_results.erase(found);
    if (remaining != 0u &&
        vcs::block_current_thread(rt, ctx, static_cast<std::uint32_t>(remaining), 0u)) return;
    set_result(ctx, 0u);
}

std::uint32_t filesystem_result(const std::error_code &error, bool ok) {
    if (ok) return 0u;
    if (error == std::errc::no_such_file_or_directory) return kErrorFileNotFound;
    if (error == std::errc::file_exists) return kErrorFileExists;
    return kErrorFileNotFound;
}

void install_io(Runtime &runtime) {
    // sceIoOpenAsync(path, flags, mode): the open happens now; the fd is both
    // the return value and the async result.
    runtime.register_hle("IoFileMgrForUser", 0x89AA9906u, [](Runtime &rt, AllegrexContext &ctx) {
        const auto opened = call_hle(rt, ctx, "IoFileMgrForUser", 0x109F50BCu,
                                     {ctx.gpr[4], ctx.gpr[5], ctx.gpr[6]});
        const std::uint32_t fd = opened.gpr[2];
        if (async_io_diag())
            std::cerr << "[async-io] open \"" << rt.memory().read_c_string(ctx.gpr[4]) << "\" -> "
                      << psprecomp::hex32(fd) << "\n";
        if ((fd & 0x80000000u) != 0u) {
            set_result(ctx, fd);
            return;
        }
        complete_async(ctx, static_cast<std::int32_t>(fd), fd, kAsyncOpenUmdUs);
        set_result(ctx, fd);
    });
    // sceIoReadAsync(fd, data, size)
    runtime.register_hle("IoFileMgrForUser", 0xA0B5A7C2u, [](Runtime &rt, AllegrexContext &ctx) {
        const auto read = call_hle(rt, ctx, "IoFileMgrForUser", 0x6A638D83u,
                                   {ctx.gpr[4], ctx.gpr[5], ctx.gpr[6]});
        const std::uint32_t bytes = read.gpr[2];
        if ((bytes & 0x80000000u) != 0u) {
            set_result(ctx, bytes);
            return;
        }
        complete_async(ctx, static_cast<std::int32_t>(ctx.gpr[4]),
                       static_cast<std::uint64_t>(static_cast<std::int64_t>(static_cast<std::int32_t>(bytes))),
                       async_read_us(bytes));
    });
    // sceIoLseekAsync(fd, offset_lo/hi in a2/a3, whence in t0)
    runtime.register_hle("IoFileMgrForUser", 0x71B19E77u, [](Runtime &rt, AllegrexContext &ctx) {
        AllegrexContext scratch = ctx;
        const auto hook = psprecomp::runtime_post_import_hook();
        psprecomp::set_runtime_post_import_hook(nullptr);
        rt.invoke_import("IoFileMgrForUser", 0x27EB27B8u, scratch);
        psprecomp::set_runtime_post_import_hook(hook);
        const std::uint64_t position = static_cast<std::uint64_t>(scratch.gpr[2]) |
            (static_cast<std::uint64_t>(scratch.gpr[3]) << 32u);
        complete_async(ctx, static_cast<std::int32_t>(ctx.gpr[4]), position, kAsyncSmallOpUs);
    });
    // sceIoCloseAsync(fd)
    runtime.register_hle("IoFileMgrForUser", 0xFF5940B6u, [](Runtime &rt, AllegrexContext &ctx) {
        const auto closed = call_hle(rt, ctx, "IoFileMgrForUser", 0x810C4BC3u, {ctx.gpr[4]});
        if (closed.gpr[2] != 0u) {
            set_result(ctx, closed.gpr[2]);
            return;
        }
        complete_async(ctx, static_cast<std::int32_t>(ctx.gpr[4]), 0u, kAsyncSmallOpUs);
    });
    // sceIoWaitAsyncCB(fd, result*) blocks until the operation is ready;
    // sceIoPollAsync(fd, result*) returns 1 while it is still in flight.
    runtime.register_hle("IoFileMgrForUser", 0x35DBD746u,
                         [](Runtime &rt, AllegrexContext &ctx) { collect_async(rt, ctx, true); });
    runtime.register_hle("IoFileMgrForUser", 0x3251EA56u,
                         [](Runtime &rt, AllegrexContext &ctx) { collect_async(rt, ctx, false); });

    // sceIoWrite(fd, data, size): stdout/stderr go to the host log.
    runtime.register_hle("IoFileMgrForUser", 0x42EC03ACu, [](Runtime &rt, AllegrexContext &ctx) {
        const auto fd = static_cast<std::int32_t>(ctx.gpr[4]);
        const std::uint32_t data = ctx.gpr[5];
        const std::uint32_t size = ctx.gpr[6];
        if (fd == 1 || fd == 2) {
            if (rt.memory().contains(data, size)) {
                std::string text(size, '\0');
                for (std::uint32_t i = 0; i < size; ++i) text[i] = static_cast<char>(rt.memory().load8(data + i));
                std::cerr << "[guest " << (fd == 1 ? "stdout" : "stderr") << "] " << text;
                if (text.empty() || text.back() != '\n') std::cerr << '\n';
            }
            set_result(ctx, size);
            return;
        }
        log_once("sceIoWrite to fd " + std::to_string(fd) + " is not implemented");
        set_result(ctx, kErrorBadFd);
    });

    // Memory-stick path operations map onto the host filesystem.
    runtime.register_hle("IoFileMgrForUser", 0xF27A9C51u, [](Runtime &rt, AllegrexContext &ctx) {
        std::error_code error;
        const bool ok = std::filesystem::remove(rt.translate_path(rt.memory().read_c_string(ctx.gpr[4])), error);
        set_result(ctx, filesystem_result(error, ok));
    });
    runtime.register_hle("IoFileMgrForUser", 0x06A70004u, [](Runtime &rt, AllegrexContext &ctx) {
        std::error_code error;
        const bool ok = std::filesystem::create_directory(rt.translate_path(rt.memory().read_c_string(ctx.gpr[4])), error);
        set_result(ctx, ok ? 0u : (error ? filesystem_result(error, false) : kErrorFileExists));
    });
    runtime.register_hle("IoFileMgrForUser", 0x1117C65Fu, [](Runtime &rt, AllegrexContext &ctx) {
        std::error_code error;
        const bool ok = std::filesystem::remove(rt.translate_path(rt.memory().read_c_string(ctx.gpr[4])), error);
        set_result(ctx, filesystem_result(error, ok));
    });
    runtime.register_hle("IoFileMgrForUser", 0x779103A0u, [](Runtime &rt, AllegrexContext &ctx) {
        std::error_code error;
        std::filesystem::rename(rt.translate_path(rt.memory().read_c_string(ctx.gpr[4])),
                                rt.translate_path(rt.memory().read_c_string(ctx.gpr[5])), error);
        set_result(ctx, filesystem_result(error, !error));
    });
    // sceIoChdir: paths the game passes are absolute device paths, so the
    // current directory is not tracked yet.
    runtime.register_hle("IoFileMgrForUser", 0x55F4717Du, [](Runtime &rt, AllegrexContext &ctx) {
        log_once("sceIoChdir(\"" + rt.memory().read_c_string(ctx.gpr[4]) + "\") ignored");
        set_result(ctx, 0u);
    });

    // StdioForUser: PPSSPP's fixed descriptors.
    runtime.register_hle("StdioForUser", 0x172D316Eu, [](Runtime &, AllegrexContext &ctx) { set_result(ctx, 0u); });
    runtime.register_hle("StdioForUser", 0xA6BAB2E9u, [](Runtime &, AllegrexContext &ctx) { set_result(ctx, 1u); });
    runtime.register_hle("StdioForUser", 0xF78BA90Au, [](Runtime &, AllegrexContext &ctx) { set_result(ctx, 2u); });
}

void install_kernel(Runtime &runtime) {
    // Kernel_Library: interrupts are not modelled per CPU; report "were enabled".
    runtime.register_hle("Kernel_Library", 0x092968F4u, [](Runtime &, AllegrexContext &ctx) { set_result(ctx, 1u); });
    runtime.register_hle("Kernel_Library", 0x5F10D406u, [](Runtime &, AllegrexContext &ctx) { set_result(ctx, 0u); });

    // sceKernelExitGame
    runtime.register_hle("LoadExecForUser", 0x05572A5Fu, [](Runtime &rt, AllegrexContext &) {
        rt.stop("game called sceKernelExitGame");
    });

    // sceKernelLoadModule(path, flags, option): the PRX modules on the disc are
    // Sony libraries that are emulated as HLE, so loading only has to confirm
    // the file exists and hand out a module uid (via sceKernelLoadModuleByID).
    runtime.register_hle("ModuleMgrForUser", 0x977DE386u, [](Runtime &rt, AllegrexContext &ctx) {
        const std::string path = rt.memory().read_c_string(ctx.gpr[4]);
        const auto opened = call_hle(rt, ctx, "IoFileMgrForUser", 0x109F50BCu, {ctx.gpr[4], 1u, 0u});
        const std::uint32_t fd = opened.gpr[2];
        if ((fd & 0x80000000u) != 0u) {
            log_once("sceKernelLoadModule(\"" + path + "\") failed to open");
            set_result(ctx, fd);
            return;
        }
        const auto loaded = call_hle(rt, ctx, "ModuleMgrForUser", 0xB7F46618u, {fd, ctx.gpr[5], ctx.gpr[6]});
        (void)call_hle(rt, ctx, "IoFileMgrForUser", 0x810C4BC3u, {fd});
        log_once("sceKernelLoadModule(\"" + path + "\") -> " + psprecomp::hex32(loaded.gpr[2]));
        set_result(ctx, loaded.gpr[2]);
    });
    // sceKernelSelfStopUnloadModule(exit_status, ...): the caller is the module
    // start thread finishing; exit and delete it.
    runtime.register_hle("ModuleMgrForUser", 0xD675EBB8u, [](Runtime &rt, AllegrexContext &ctx) {
        rt.invoke_import("ThreadManForUser", 0x809CE29Bu, ctx);
    });

    // sceKernelTotalFreeMemSize: approximated by the largest free block.
    runtime.register_hle("SysMemUserForUser", 0xF919F628u, [](Runtime &rt, AllegrexContext &ctx) {
        set_result(ctx, call_hle(rt, ctx, "SysMemUserForUser", 0xA291F107u, {}).gpr[2]);
    });

    // sceKernelTerminateThread(uid): implemented as terminate-and-delete.
    // TODO: keep the thread dormant so it can be restarted or deleted later.
    runtime.register_hle("ThreadManForUser", 0x616403BAu, [](Runtime &rt, AllegrexContext &ctx) {
        log_once("sceKernelTerminateThread is treated as sceKernelTerminateDeleteThread");
        rt.invoke_import("ThreadManForUser", 0x383F7BCCu, ctx);
    });

    // UtilsForUser libc time helpers.
    // sceKernelLibcClock: microseconds of guest time (sceKernelGetSystemTimeLow).
    runtime.register_hle("UtilsForUser", 0x91E4F6A7u, [](Runtime &rt, AllegrexContext &ctx) {
        set_result(ctx, call_hle(rt, ctx, "ThreadManForUser", 0x369ED59Du, {}).gpr[2]);
    });
    // sceKernelLibcTime(time_t *)
    runtime.register_hle("UtilsForUser", 0x27CC57F0u, [](Runtime &rt, AllegrexContext &ctx) {
        const auto now = static_cast<std::uint32_t>(std::time(nullptr));
        if (ctx.gpr[4] != 0u && rt.memory().contains(ctx.gpr[4], 4u)) rt.memory().store32(ctx.gpr[4], now);
        set_result(ctx, now);
    });
    // sceKernelLibcGettimeofday(timeval *, timezone *)
    runtime.register_hle("UtilsForUser", 0x71EC4271u, [](Runtime &rt, AllegrexContext &ctx) {
        const auto since_epoch = std::chrono::system_clock::now().time_since_epoch();
        const auto micros = std::chrono::duration_cast<std::chrono::microseconds>(since_epoch).count();
        if (ctx.gpr[4] != 0u && rt.memory().contains(ctx.gpr[4], 8u)) {
            rt.memory().store32(ctx.gpr[4], static_cast<std::uint32_t>(micros / 1000000));
            rt.memory().store32(ctx.gpr[4] + 4u, static_cast<std::uint32_t>(micros % 1000000));
        }
        set_result(ctx, 0u);
    });
}

void install_utility(Runtime &runtime) {
    // sceUtilityGetSystemParamInt(id, int *): PPSSPP defaults for a US system.
    runtime.register_hle("sceUtility", 0xA5DA2406u, [](Runtime &rt, AllegrexContext &ctx) {
        std::uint32_t value = 0u;
        switch (ctx.gpr[4]) {
        case 2u: value = 0u; break;                    // ADHOC_CHANNEL: automatic
        case 3u: value = 0u; break;                    // WLAN_POWERSAVE: off
        case 4u: value = 0u; break;                    // DATE_FORMAT: YYYYMMDD
        case 5u: value = 0u; break;                    // TIME_FORMAT: 24 hour
        case 6u: value = 0u; break;                    // TIMEZONE: UTC offset in minutes
        case 7u: value = 0u; break;                    // DAYLIGHTSAVINGS: standard
        case 8u: value = kLanguageEnglish; break;      // LANGUAGE
        case 9u: value = kButtonCrossConfirm; break;   // BUTTON_PREFERENCE
        case 10u: value = 0u; break;                   // LOCK_PARENTAL_LEVEL
        default:
            set_result(ctx, kErrorInvalidSystemParamId);
            return;
        }
        if (rt.memory().contains(ctx.gpr[5], 4u)) rt.memory().store32(ctx.gpr[5], value);
        set_result(ctx, 0u);
    });

    // Message dialog: there is no dialog UI yet, so the message is logged and
    // answered "yes" on the first update.
    runtime.register_hle("sceUtility", 0x2AD8E239u, [](Runtime &rt, AllegrexContext &ctx) {
        msg_dialog_params = ctx.gpr[4];
        msg_dialog_status = DialogStatus::Initialize;
        if (rt.memory().contains(msg_dialog_params, 572u)) {
            const std::uint32_t type = rt.memory().load32(msg_dialog_params + 52u);
            if (type == 0u)
                std::cerr << "[msgdialog] error " << psprecomp::hex32(rt.memory().load32(msg_dialog_params + 56u)) << "\n";
            else
                std::cerr << "[msgdialog] \"" << rt.memory().read_c_string(msg_dialog_params + 60u) << "\" options="
                          << psprecomp::hex32(rt.memory().load32(msg_dialog_params + 572u))
                          << " ra=" << psprecomp::hex32(ctx.gpr[31])
                          << " sp+0xC=" << psprecomp::hex32(rt.memory().contains(ctx.gpr[29] + 12u, 4u) ? rt.memory().load32(ctx.gpr[29] + 12u) : 0u) << "\n";
        }
        set_result(ctx, 0u);
    });
    runtime.register_hle("sceUtility", 0x9A1C91D7u, [](Runtime &, AllegrexContext &ctx) {
        const DialogStatus status = msg_dialog_status;
        if (status == DialogStatus::Initialize) msg_dialog_status = DialogStatus::Running;
        else if (status == DialogStatus::Shutdown) msg_dialog_status = DialogStatus::None;
        set_result(ctx, static_cast<std::uint32_t>(status));
    });
    runtime.register_hle("sceUtility", 0x95FC253Bu, [](Runtime &rt, AllegrexContext &ctx) {
        if (msg_dialog_status == DialogStatus::Running) {
            if (rt.memory().contains(msg_dialog_params, 48u)) {
                const std::uint32_t size = rt.memory().load32(msg_dialog_params);
                rt.memory().store32(msg_dialog_params + 28u, 0u);         // common.result
                if (size >= 580u && rt.memory().contains(msg_dialog_params, 580u))
                    rt.memory().store32(msg_dialog_params + 576u, 1u);     // buttonPressed: YES
            }
            msg_dialog_status = DialogStatus::Finished;
        }
        set_result(ctx, 0u);
    });
    runtime.register_hle("sceUtility", 0x67AF3428u, [](Runtime &, AllegrexContext &ctx) {
        if (msg_dialog_status == DialogStatus::Finished) msg_dialog_status = DialogStatus::Shutdown;
        set_result(ctx, 0u);
    });

    // Netconf (infrastructure network setup) is never brought up: idle status.
    for (const std::uint32_t nid : {0xF88155F6u, 0x91E70E35u, 0x6332AA39u})
        runtime.register_hle("sceUtility", nid, [](Runtime &, AllegrexContext &ctx) { set_result(ctx, 0u); });

    // sceImposeSetLanguageMode / sceImposeGetLanguageMode
    runtime.register_hle("sceImpose", 0x36AA6E91u, [](Runtime &, AllegrexContext &ctx) {
        impose_language = ctx.gpr[4];
        impose_button = ctx.gpr[5];
        set_result(ctx, 0u);
    });
    runtime.register_hle("sceImpose", 0x24FD7BCFu, [](Runtime &rt, AllegrexContext &ctx) {
        if (rt.memory().contains(ctx.gpr[4], 4u)) rt.memory().store32(ctx.gpr[4], impose_language);
        if (rt.memory().contains(ctx.gpr[5], 4u)) rt.memory().store32(ctx.gpr[5], impose_button);
        set_result(ctx, 0u);
    });
}

void install_media(Runtime &runtime) {
    // sceGeBreak / sceGeContinue: the GE list runs to completion on the host.
    runtime.register_hle("sceGe_user", 0xB448EC0Du, [](Runtime &, AllegrexContext &ctx) { set_result(ctx, 0u); });
    runtime.register_hle("sceGe_user", 0x4C06E472u, [](Runtime &, AllegrexContext &ctx) { set_result(ctx, 0u); });
    // sceMpegAvcDecodeMode lives in vcs_profile.cpp beside the decoder state.
}

// Ad-hoc multiplayer is not supported. As on a PSP with its WLAN switch off
// (sceWlanGetSwitchState says off): the libraries initialise and terminate
// cleanly and take event handlers, the controller is idle, and a connect or
// scan is accepted but answered with an ERROR event (WLAN switch off) to every
// handler -- the game's Host Game / Find Game screens wait for that event. Everything else reports that the module is not initialised.
struct AdhocctlHandler {
    std::uint32_t function{};
    std::uint32_t argument{};
};
std::vector<AdhocctlHandler> adhocctl_handlers;

void install_network(Runtime &runtime) {
    adhocctl_handlers.clear();
    const auto ok = [](Runtime &, AllegrexContext &ctx) { set_result(ctx, 0u); };
    for (const std::uint32_t nid : {0x39AF39A6u, 0x281928A9u})                   // sceNetInit/Term
        runtime.register_hle("sceNet", nid, ok);
    for (const std::uint32_t nid : {0x89360950u, 0x0BF0A3AEu})                   // EtherNtostr, GetLocalEtherAddr
        runtime.register_hle("sceNet", nid, [](Runtime &, AllegrexContext &ctx) { set_result(ctx, kErrorAdhocNotInitialized); });

    runtime.register_hle("sceNetAdhocctl", 0xE26F226Eu, ok);                   // sceNetAdhocctlInit
    runtime.register_hle("sceNetAdhocctl", 0x9D689E13u, [](Runtime &, AllegrexContext &ctx) {  // Term
        adhocctl_handlers.clear();
        set_result(ctx, 0u);
    });
    // sceNetAdhocctlAddHandler(handler, arg) -> id; DelHandler(id).
    runtime.register_hle("sceNetAdhocctl", 0x20B317A0u, [](Runtime &, AllegrexContext &ctx) {
        constexpr std::size_t kMaxHandlers = 4u;
        std::size_t id = 0u;
        while (id < adhocctl_handlers.size() && adhocctl_handlers[id].function != 0u) ++id;
        if (id >= kMaxHandlers) { set_result(ctx, kErrorAdhocctlTooManyHandlers); return; }
        if (id == adhocctl_handlers.size()) adhocctl_handlers.emplace_back();
        adhocctl_handlers[id] = AdhocctlHandler{ctx.gpr[4], ctx.gpr[5]};
        set_result(ctx, static_cast<std::uint32_t>(id));
    });
    runtime.register_hle("sceNetAdhocctl", 0x6402490Bu, [](Runtime &, AllegrexContext &ctx) {
        if (ctx.gpr[4] < adhocctl_handlers.size()) adhocctl_handlers[ctx.gpr[4]] = AdhocctlHandler{};
        set_result(ctx, 0u);
    });
    // sceNetAdhocctlGetState: idle (disconnected). Failing it left the Host
    // Game screen polling it for good.
    runtime.register_hle("sceNetAdhocctl", 0x75ECD386u, [](Runtime &rt, AllegrexContext &ctx) {
        if (rt.memory().contains(ctx.gpr[4], 4u)) rt.memory().store32(ctx.gpr[4], 0u);
        set_result(ctx, 0u);
    });
    // sceNetAdhocctlConnect / Scan: accepted, and each handler hears the
    // WLAN-off ERROR event (0) afterwards, at the thread's next callback point
    // -- not during the call: the game only listens once the call has returned
    // and it has marked itself connecting. With no handler to tell, the call
    // itself fails with that error.
    for (const std::uint32_t nid : {0x0AD043EDu, 0x08FFF7A0u})
        runtime.register_hle("sceNetAdhocctl", nid, [](Runtime &, AllegrexContext &ctx) {
            bool told = false;
            for (const AdhocctlHandler &handler : adhocctl_handlers) {
                if (handler.function == 0u) continue;
                vcs::queue_guest_call(vcs::GuestCall{handler.function, 0u, kErrorAdhocctlWlanSwitchOff, handler.argument});
                told = true;
            }
            set_result(ctx, told ? 0u : kErrorAdhocctlWlanSwitchOff);
        });
    // sceNetAdhocctlDisconnect: done, and each handler hears DISCONNECT (2)
    // the same way. (The game waits for it after the error above.)
    runtime.register_hle("sceNetAdhocctl", 0x34401D65u, [](Runtime &, AllegrexContext &ctx) {
        for (const AdhocctlHandler &handler : adhocctl_handlers)
            if (handler.function != 0u)
                vcs::queue_guest_call(vcs::GuestCall{handler.function, 2u, 0u, handler.argument});
        set_result(ctx, 0u);
    });
    for (const std::uint32_t nid : {0xE162CB14u, 0xDED9D28Eu, 0xCF8E084Du})
        runtime.register_hle("sceNetAdhocctl", nid,
                             [](Runtime &, AllegrexContext &ctx) { set_result(ctx, kErrorAdhocctlNotInitialized); });

    for (const std::uint32_t nid : {0xE1D621D7u, 0xA62C6F57u})                   // sceNetAdhocInit/Term
        runtime.register_hle("sceNetAdhoc", nid, ok);
    for (const std::uint32_t nid : {0x6F92741Bu, 0xABED3790u, 0xDFE53E03u, 0x7F27BB5Eu, 0x877F6D66u,
                                    0xFC6FC07Bu, 0xE08BDAC1u, 0x9DF81198u, 0x4DA4C788u, 0x8BEA2B3Eu,
                                    0x9AC2EEACu, 0x157E6225u})
        runtime.register_hle("sceNetAdhoc", nid,
                             [](Runtime &, AllegrexContext &ctx) { set_result(ctx, kErrorAdhocNotInitialized); });
}

} // namespace

void install_extra_hle(psprecomp::Runtime &runtime) {
    async_results.clear();
    impose_language = kLanguageEnglish;
    impose_button = kButtonCrossConfirm;
    msg_dialog_status = DialogStatus::None;
    msg_dialog_params = 0u;
    install_io(runtime);
    install_kernel(runtime);
    install_utility(runtime);
    install_media(runtime);
    install_network(runtime);
}

} // namespace psphle
