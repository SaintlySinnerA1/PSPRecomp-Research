// The mod manager's file and the restart (mhfu_mods.hpp).

#include "mhfu_mods.hpp"

#include "display_window.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace mhfu {
namespace {

Mods g_mods;
std::vector<bool> g_started;                 // each mod as this run began
std::vector<std::string> g_set;              // the switches set here, not from outside
std::filesystem::path g_file;                // empty: no file

void set_switch(const char *name, const char *value) {   // nullptr takes it away
#if defined(_WIN32)
    _putenv_s(name, value != nullptr ? value : "");
#else
    if (value != nullptr) setenv(name, value, 1);
    else unsetenv(name);
#endif
}

std::filesystem::path choose_file() {
    if (const char *path = std::getenv("PSPRECOMP_MODS_FILE"); path != nullptr && *path != '\0')
        return std::string(path) == "0" ? std::filesystem::path() : std::filesystem::path(path);
#if defined(_WIN32)
    wchar_t buffer[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    if (length != 0u && length < MAX_PATH) return std::filesystem::path(buffer).parent_path() / "mods.ini";
#endif
    return "mods.ini";
}

// After a restart the old game may still be writing its files: wait for it.
void wait_for_the_old_one() {
    const char *text = std::getenv("PSPRECOMP_WAIT_FOR_PROCESS");
    if (text == nullptr) return;
#if defined(_WIN32)
    if (const HANDLE old = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(std::strtoul(text, nullptr, 10))); old != nullptr) {
        const DWORD result = WaitForSingleObject(old, 15000);
        CloseHandle(old);
        std::fprintf(stderr, "[mods] started again; the game before has %s\n", result == WAIT_OBJECT_0 ? "ended" : "not ended after 15 s");
    }
#endif
    set_switch("PSPRECOMP_WAIT_FOR_PROCESS", nullptr);
}

} // namespace

void mods_start() {
    wait_for_the_old_one();
    g_file = choose_file();
    std::string text;
    if (!g_file.empty())
        if (std::ifstream in(g_file, std::ios::binary); in) text.assign(std::istreambuf_iterator<char>(in), {});
    g_mods = mods_parse(text);
    if (g_file.empty()) return;   // a test: only the switches it set
    std::error_code error;
    if (!std::filesystem::exists(g_file, error)) mods_save();
    mods_fix(g_mods, [](const char *name) { return static_cast<const char *>(std::getenv(name)); });
    for (const auto &[name, value] : mods_switches(g_mods)) {
        if (const char *outside = std::getenv(name.c_str()); outside != nullptr && *outside != '\0') continue;   // one part, set by hand
        set_switch(name.c_str(), value.c_str());
        g_set.push_back(name);
    }
    std::string on, off;
    for (std::size_t k = 0; k < g_mods.state.size(); ++k) {
        const bool works = mod_works(g_mods, static_cast<int>(k));
        g_started.push_back(works);
        std::string &list = works ? on : off;
        list += (list.empty() ? "" : ", ") + std::string(mod_list()[k].id) + (g_mods.state[k].fixed ? " (from outside)" : "");
    }
    std::fprintf(stderr, "[mods] on: %s; off: %s\n", on.empty() ? "none" : on.c_str(), off.empty() ? "none" : off.c_str());
}

Mods &mods_now() { return g_mods; }
bool mods_have_file() { return !g_file.empty(); }

bool mods_changed() {
    for (std::size_t k = 0; k < g_started.size(); ++k)
        if (mod_works(g_mods, static_cast<int>(k)) != g_started[k]) return true;
    return false;
}

void mods_save() {
    if (g_file.empty()) return;
    // Written beside it and then moved there, so a stop halfway loses nothing.
    std::filesystem::path part = g_file;
    part += ".part";
    std::error_code error;
    {
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        out << mods_write(g_mods);
        if (!out) { std::fprintf(stderr, "[mods] cannot write %s\n", part.string().c_str()); return; }
    }
    std::filesystem::rename(part, g_file, error);
    if (error) std::fprintf(stderr, "[mods] cannot write %s: %s\n", g_file.string().c_str(), error.message().c_str());
}

bool mods_restart() {
#if defined(_WIN32)
    // The new game reads the file itself: what this one set from it must not
    // look as if it came from outside. A test's keys are not played again.
    for (const std::string &name : g_set) set_switch(name.c_str(), nullptr);
    set_switch("PSPRECOMP_MHFU_KEY_SCRIPT", nullptr);
    set_switch("PSPRECOMP_WAIT_FOR_PROCESS", std::to_string(GetCurrentProcessId()).c_str());
    std::wstring line = GetCommandLineW();
    STARTUPINFOW start{};
    start.cb = sizeof start;
    start.dwFlags = STARTF_USESTDHANDLES;   // the log goes on in the same file
    start.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    start.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    start.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION made{};
    std::fprintf(stderr, "[mods] starting the game again\n");
    std::fflush(nullptr);
    if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &start, &made)) {
        std::fprintf(stderr, "[mods] the game could not be started again (error %lu)\n", GetLastError());
        return false;
    }
    CloseHandle(made.hThread);
    CloseHandle(made.hProcess);
    vcs::display_window_request_close();
    return true;
#else
    return false;
#endif
}

} // namespace mhfu
