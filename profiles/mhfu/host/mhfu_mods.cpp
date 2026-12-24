// The mods' folders and the restart (mhfu_mods.hpp).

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
std::filesystem::path g_folder;              // empty: none is looked at

void set_switch(const char *name, const char *value) {   // nullptr takes it away
#if defined(_WIN32)
    _putenv_s(name, value != nullptr ? value : "");
#else
    if (value != nullptr) setenv(name, value, 1);
    else unsetenv(name);
#endif
}

std::filesystem::path choose_folder() {
    if (const char *path = std::getenv("PSPRECOMP_MHFU_MODS_DIR"); path != nullptr && *path != '\0')
        return std::string(path) == "0" ? std::filesystem::path() : std::filesystem::path(path);
    return executable_folder() / "mods";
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

std::filesystem::path executable_folder() {
#if defined(_WIN32)
    wchar_t buffer[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    if (length != 0u && length < MAX_PATH) return std::filesystem::path(buffer).parent_path();
#endif
    return ".";
}

std::filesystem::path mod_folder(const std::string &id) {
    const int k = mod_index(id);
    if (g_folder.empty() || k < 0 || !g_mods.state[static_cast<std::size_t>(k)].installed) return {};
    return g_folder / id;
}

void mods_start() {
    wait_for_the_old_one();
    g_folder = choose_folder();
    g_mods = mods_by_default();
    if (g_folder.empty()) return;   // a test: only the switches it set
    std::error_code error;
    const bool first = !std::filesystem::is_directory(g_folder, error);
    for (std::size_t k = 0; k < g_mods.state.size(); ++k) {
        const std::filesystem::path folder = g_folder / mod_list()[k].id;
        if (first) std::filesystem::create_directories(folder, error);
        ModState &s = g_mods.state[k];
        s.installed = std::filesystem::is_directory(folder, error);
        if (!s.installed) continue;
        if (std::ifstream in(folder / "mod.ini", std::ios::binary); in) s.wanted = mod_ini_active({std::istreambuf_iterator<char>(in), {}}, s.wanted);
        else mod_save(static_cast<int>(k));
    }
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
        list += (list.empty() ? "" : ", ") + std::string(mod_list()[k].id) + (g_mods.state[k].fixed ? " (from outside)" : !g_mods.state[k].installed ? " (not installed)" : "");
    }
    std::fprintf(stderr, "[mods] active: %s; inactive: %s\n", on.empty() ? "none" : on.c_str(), off.empty() ? "none" : off.c_str());
}

Mods &mods_now() { return g_mods; }
bool mods_have_folder() { return !g_folder.empty(); }

bool mods_changed() {
    for (std::size_t k = 0; k < g_started.size(); ++k)
        if (mod_works(g_mods, static_cast<int>(k)) != g_started[k]) return true;
    return false;
}

void mod_save(int index) {
    if (g_folder.empty()) return;
    const ModInfo &mod = mod_list()[static_cast<std::size_t>(index)];
    // Written beside it and then moved there, so a stop halfway loses nothing.
    const std::filesystem::path file = g_folder / mod.id / "mod.ini", part = g_folder / mod.id / "mod.ini.part";
    std::error_code error;
    {
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        out << mod_ini_text(mod, g_mods.state[static_cast<std::size_t>(index)].wanted);
        if (!out) { std::fprintf(stderr, "[mods] cannot write %s\n", part.string().c_str()); return; }
    }
    std::filesystem::rename(part, file, error);
    if (error) std::fprintf(stderr, "[mods] cannot write %s: %s\n", file.string().c_str(), error.message().c_str());
}

bool mods_restart() {
#if defined(_WIN32)
    // The new game reads the folders itself: what this one set from it must not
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
