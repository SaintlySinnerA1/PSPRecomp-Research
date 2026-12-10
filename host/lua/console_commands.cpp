// The console's command engine and its game-neutral commands. Every command
// runs on the emulation thread between two game frames (console_tick, called
// by the game adapter at the game's end-of-frame wait); game functions they
// call are queued with queue_guest_call and run right after the tick, in order.
// A game adds its own commands with console_add_commands (Coded Arms:
// profiles/codedarms/host/codedarms_console.cpp).

#include "console.hpp"
#include "console_lua.hpp"
#include "codedarms_game.hpp"   // generic helpers (parse_*, hex, fail, call_guest); to be split (phase 2)
#include "game_adapter.hpp"
#include "guest_symbols.hpp"

#include "psprecomp/guest_memory.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace vcs {

namespace game {
std::filesystem::path executable_directory() {
#if defined(_WIN32)
    wchar_t buffer[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    if (length != 0u && length < MAX_PATH) return std::filesystem::path(buffer).parent_path();
#endif
    return std::filesystem::current_path();
}
} // namespace game

namespace {

using namespace game;
using Runtime = psprecomp::Runtime;

int g_exec_depth = 0;

void execute_line(Runtime &rt, const std::string &line);

// --- parsing ----------------------------------------------------------------

ConsoleArgs tokenize(const std::string &text) {
    ConsoleArgs words;
    std::string word;
    bool quoted = false, any = false;
    for (const char c : text) {
        if (c == '"') {
            quoted = !quoted;
            any = true;
        } else if (!quoted && (c == ' ' || c == '\t')) {
            if (any) words.push_back(word);
            word.clear();
            any = false;
        } else {
            word += c;
            any = true;
        }
    }
    if (any) words.push_back(word);
    return words;
}

// Commands separated by ';' (not inside quotes).
std::vector<std::string> split_commands(const std::string &line) {
    std::vector<std::string> commands;
    std::string current;
    bool quoted = false;
    for (const char c : line) {
        if (c == '"') quoted = !quoted;
        if (c == ';' && !quoted) {
            commands.push_back(current);
            current.clear();
        } else {
            current += c;
        }
    }
    commands.push_back(current);
    return commands;
}

// --- registry ---------------------------------------------------------------

std::vector<const ConsoleCommand *> &registry();

const ConsoleCommand *find_command(const std::string &name) {
    for (const ConsoleCommand *command : registry())
        if (name == command->name) return command;
    return nullptr;
}

// --- game-neutral commands --------------------------------------------------

void cmd_help(Runtime &, const ConsoleArgs &args) {
    if (args.size() >= 2u) {
        const ConsoleCommand *command = find_command(args[1]);
        if (command == nullptr) {
            for (const auto &[name, help] : lua_console_commands()) {
                if (name != args[1]) continue;
                console_printf("%s (added by a script)", name.c_str());
                console_printf("  %s", help.c_str());
                return;
            }
            fail("unknown command: " + args[1]);
        }
        console_printf("%s %s", command->name, command->usage);
        console_printf("  %s", command->help);
        return;
    }
    for (const ConsoleCommand *command : registry())
        console_printf("%-9s %-34s %s", command->name, command->usage, command->help);
    for (const auto &[name, help] : lua_console_commands())
        console_printf("%-9s %-34s %s", name.c_str(), "(script)", help.c_str());
    console_print("Commands can be chained with ';'. Up/Down: history, Tab: complete, PgUp/PgDn: scroll, Esc: close.");
}

void cmd_clear(Runtime &, const ConsoleArgs &) { console_clear(); }

void cmd_echo(Runtime &, const ConsoleArgs &args) {
    std::string text;
    for (std::size_t i = 1; i < args.size(); ++i) text += (i > 1 ? " " : "") + args[i];
    console_print(text);
}

void run_file(Runtime &rt, const std::filesystem::path &path, bool quiet_if_missing) {
    std::ifstream in(path);
    if (!in) {
        if (!quiet_if_missing) fail("cannot open " + path.string());
        return;
    }
    if (g_exec_depth >= 8) fail("exec nested too deep");
    ++g_exec_depth;
    std::string line;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#' || line.rfind("//", 0) == 0) continue;
        execute_line(rt, line);
    }
    --g_exec_depth;
}

void cmd_exec(Runtime &rt, const ConsoleArgs &args) {
    if (args.size() < 2u) fail("usage: exec <file>");
    if (std::filesystem::path(args[1]).extension() == ".lua") return lua_console_run_file(args[1]);
    std::filesystem::path path(args[1]);
    if (path.is_relative() && !std::filesystem::exists(path)) path = executable_directory() / path;
    run_file(rt, path, false);
}

void cmd_peek(Runtime &rt, const ConsoleArgs &args) {
    GuestMemory &memory = rt.memory();
    if (args.size() < 2u) fail("usage: peek <address|symbol> [count] [b|h|w|f|s]");
    const std::uint32_t address = parse_address(args[1]);
    const std::uint32_t count = args.size() >= 3u ? static_cast<std::uint32_t>(std::clamp<std::int64_t>(parse_int(args[2]), 1, 256)) : 1u;
    const std::string kind = args.size() >= 4u ? args[3] : "w";
    if (kind == "s") {
        require_range(memory, address, 1u);
        console_printf("%s: \"%s\"", hex(address).c_str(), memory.read_c_string(address, 512u).c_str());
        return;
    }
    const std::uint32_t size = kind == "b" ? 1u : kind == "h" ? 2u : (kind == "w" || kind == "f") ? 4u : 0u;
    if (size == 0u) fail("type is b, h, w, f or s");
    require_range(memory, address, count * size);
    const std::uint32_t per_row = 16u / size;
    for (std::uint32_t row = 0; row < count; row += per_row) {
        std::string text = hex(address + row * size) + ":";
        for (std::uint32_t i = row; i < count && i < row + per_row; ++i) {
            const std::uint32_t at = address + i * size;
            char cell[32];
            if (kind == "b") std::snprintf(cell, sizeof(cell), " %02X", memory.load8(at));
            else if (kind == "h") std::snprintf(cell, sizeof(cell), " %04X", memory.load16(at));
            else if (kind == "w") std::snprintf(cell, sizeof(cell), " %08X", memory.load32(at));
            else std::snprintf(cell, sizeof(cell), " %g", static_cast<double>(load_float(memory, at)));
            text += cell;
        }
        if (row == 0u)
            if (const std::string name = guest_symbol(address); !name.empty()) text += "   <" + name + ">";
        console_print(text);
    }
}

void cmd_poke(Runtime &rt, const ConsoleArgs &args) {
    GuestMemory &memory = rt.memory();
    if (args.size() < 3u) fail("usage: poke <address|symbol> <value> [b|h|w|f]");
    const std::uint32_t address = parse_address(args[1]);
    std::string kind = args.size() >= 4u ? args[3] : "";
    if (kind.empty()) kind = args[2].find('.') != std::string::npos ? "f" : "w";
    const std::uint32_t size = kind == "b" ? 1u : kind == "h" ? 2u : (kind == "w" || kind == "f") ? 4u : 0u;
    if (size == 0u) fail("type is b, h, w or f");
    require_range(memory, address, size);
    if (kind == "f") store_float(memory, address, parse_float(args[2]));
    else {
        const auto value = static_cast<std::uint32_t>(parse_int(args[2]));
        if (size == 1u) memory.store8(address, static_cast<std::uint8_t>(value));
        else if (size == 2u) memory.store16(address, static_cast<std::uint16_t>(value));
        else memory.store32(address, value);
    }
    console_printf("%s <- %s (%s)", hex(address).c_str(), args[2].c_str(), kind.c_str());
}

void cmd_call(Runtime &, const ConsoleArgs &args) {
    if (args.size() < 2u || args.size() > 8u) fail("usage: call <function> [up to 6 integer arguments]");
    const std::uint32_t function = parse_address(args[1]);
    if (!host::game().code_range().contains(function) || (function & 3u) != 0u)
        fail(hex(function) + " is not in the game's code");
    std::uint32_t a[6] = {};
    for (std::size_t i = 2; i < args.size(); ++i) a[i - 2u] = static_cast<std::uint32_t>(parse_address(args[i]));
    call_guest(function, a[0], a[1], a[2], a[3], a[4], a[5]);
    const std::string name = guest_symbol(function);
    console_printf("queued %s%s", hex(function).c_str(), name.empty() ? "" : (" <" + name + ">").c_str());
}

void cmd_sym(Runtime &, const ConsoleArgs &args) {
    if (args.size() != 2u) fail("usage: sym <name prefix>");
    const std::vector<std::string> names = guest_symbol_names_with_prefix(args[1], 61u);
    for (std::size_t i = 0; i < names.size() && i < 60u; ++i) {
        std::uint32_t address = 0u;
        guest_symbol_address(names[i], address);
        console_printf("%s  %s", hex(address).c_str(), names[i].c_str());
    }
    if (names.size() > 60u) console_print("... (more; type a longer prefix)");
    if (names.empty()) console_print("none");
}

void cmd_where(Runtime &, const ConsoleArgs &args) {
    if (args.size() != 2u) fail("usage: where <address>");
    const std::uint32_t address = parse_address(args[1]);
    const std::string name = guest_symbol(address);
    console_printf("%s  %s", hex(address).c_str(), name.empty() ? "(unknown)" : name.c_str());
}

void cmd_lua(Runtime &, const ConsoleArgs &) {
    // Reached only for a bare "lua": execute_line hands "lua <code>" over whole.
    fail("usage: lua <code>   (or =<expression>)");
}

void cmd_luafile(Runtime &, const ConsoleArgs &args) {
    if (args.size() != 2u) fail("usage: luafile <script>   (from " + lua_console_directory().string() + ")");
    lua_console_run_file(args[1]);
}

void cmd_lua_reset(Runtime &rt, const ConsoleArgs &) {
    lua_console_start(rt, true);
    console_print("lua: restarted (scripts in " + lua_console_directory().string() + ")");
}

void cmd_mods(Runtime &, const ConsoleArgs &) {
    const auto mods = lua_console_mods();
    console_print("mods in " + lua_mods_directory().string() +
                  (lua_console_autoreload() ? "  (reloaded when a script changes)" : ""));
    if (mods.empty()) console_print("  none -- a mod is a folder there with a mod.lua in it");
    for (const LuaModInfo &mod : mods)
        console_printf("  %-20s %s", mod.name.c_str(),
                       !mod.enabled ? "disabled" : mod.loaded ? "loaded" : mod.error.empty() ? "enabled (not loaded yet)" : mod.error.c_str());
}

void set_mod(Runtime &rt, const ConsoleArgs &args, bool enabled) {
    if (args.size() != 2u) fail(std::string("usage: ") + (enabled ? "mod_enable" : "mod_disable") + " <name>");
    lua_console_set_mod_enabled(args[1], enabled);
    lua_console_start(rt, true);
    console_print("lua: " + args[1] + (enabled ? " enabled" : " disabled") + "; scripts reloaded");
}
void cmd_mod_enable(Runtime &rt, const ConsoleArgs &args) { set_mod(rt, args, true); }
void cmd_mod_disable(Runtime &rt, const ConsoleArgs &args) { set_mod(rt, args, false); }

void cmd_mod_autoreload(Runtime &, const ConsoleArgs &args) {
    lua_console_set_autoreload(console_parse_switch(args, lua_console_autoreload()));
    console_printf("mod_autoreload %s", lua_console_autoreload() ? "on" : "off");
}

const ConsoleCommand kSharedCommands[] = {
    {"help", "[command]", "lists the commands, or explains one", cmd_help, false},
    {"clear", "", "clears the console (also Ctrl+L)", cmd_clear, false},
    {"echo", "<text>", "prints text", cmd_echo, false},
    {"exec", "<file>", "runs the commands in a file (autoexec.cfg runs at start)", cmd_exec, false},
    {"peek", "<addr|symbol> [n] [b|h|w|f|s]", "reads guest memory", cmd_peek, true},
    {"poke", "<addr|symbol> <value> [b|h|w|f]", "writes guest memory", cmd_poke, true},
    {"call", "<function> [args...]", "calls a game function (integer args only)", cmd_call, true},
    {"sym", "<prefix>", "lists named symbols", cmd_sym, true},
    {"where", "<address>", "names the function or data at an address", cmd_where, true},
    {"lua", "<code>", "runs Lua; =<expression> prints a value (=game.pos())", cmd_lua, false},
    {"luafile", "<script>", "runs a script from the lua folder", cmd_luafile, false},
    {"lua_reset", "", "restarts Lua: reruns lua/autorun and the mods", cmd_lua_reset, false},
    {"mods", "", "lists the mods and whether they loaded", cmd_mods, false},
    {"mod_enable", "<name>", "turns a mod on (and reloads the scripts)", cmd_mod_enable, false},
    {"mod_disable", "<name>", "turns a mod off (and reloads the scripts)", cmd_mod_disable, false},
    {"mod_autoreload", "[on|off]", "reloads the scripts when one changes on disk", cmd_mod_autoreload, false},
};

std::vector<const ConsoleCommand *> &registry() {
    static std::vector<const ConsoleCommand *> commands = [] {
        std::vector<const ConsoleCommand *> list;
        for (const ConsoleCommand &command : kSharedCommands) list.push_back(&command);
        return list;
    }();
    return commands;
}

// --- running ----------------------------------------------------------------

void execute_command(Runtime &rt, const std::string &text) {
    const ConsoleArgs args = tokenize(text);
    if (args.empty()) return;
    const ConsoleCommand *command = find_command(args[0]);
    if (command == nullptr) {
        if (!lua_console_command(args)) console_print("unknown command: " + args[0] + " (help lists them)");
        return;
    }
    try {
        command->run(rt, args);
    } catch (const std::exception &error) {
        console_print(std::string("error: ") + error.what());
    }
}

void execute_line(Runtime &rt, const std::string &line) {
    // Lua is handed the rest of the line whole: its ';' and quotes are its own.
    const std::string whole = trim(line);
    if (whole.rfind("lua ", 0) == 0 || whole.rfind("=", 0) == 0) {
        console_print("] " + whole);
        try {
            lua_console_eval(whole[0] == '=' ? "return " + whole.substr(1) : whole.substr(4));
        } catch (const std::exception &error) {
            console_print(std::string("error: ") + error.what());
        }
        return;
    }
    for (const std::string &part : split_commands(line)) {
        const std::string command = trim(part);
        if (command.empty()) continue;
        console_print("] " + command);
        execute_command(rt, command);
    }
}

// PSPRECOMP_CONSOLE_FILE=<path>: commands written to that file are run and the
// file deleted -- for scripted tests without a keyboard.
void poll_command_file(Runtime &rt) {
    static const char *path = std::getenv("PSPRECOMP_CONSOLE_FILE");
    static unsigned ticks = 0u;
    if (path == nullptr || *path == '\0' || ++ticks % 10u != 0u) return;
    std::ifstream in(path);
    if (!in) return;
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(in, line)) lines.push_back(line);
    in.close();
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
    for (const std::string &text : lines)
        if (!trim(text).empty() && trim(text)[0] != '#') execute_line(rt, text);
}

} // namespace

void console_add_commands(const ConsoleCommand *commands, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) registry().push_back(&commands[i]);
}

bool console_parse_switch(const ConsoleArgs &args, bool current) {
    if (args.size() < 2u) return !current;
    const std::string &word = args[1];
    if (word == "1" || word == "on" || word == "true") return true;
    if (word == "0" || word == "off" || word == "false") return false;
    fail("expected on or off, got " + word);
}

std::vector<std::string> console_command_names(const std::string &prefix) {
    std::vector<std::string> names;
    for (const ConsoleCommand *command : registry())
        if (std::string(command->name).rfind(prefix, 0) == 0) names.emplace_back(command->name);
    for (const auto &[name, help] : lua_console_commands())
        if (name.rfind(prefix, 0) == 0) names.push_back(name);
    std::sort(names.begin(), names.end());
    return names;
}

std::vector<std::string> console_completions(const std::string &line) {
    const std::vector<std::string> commands = split_commands(line);
    const std::string current = commands.empty() ? std::string{} : commands.back();
    const std::size_t start = current.find_first_not_of(' ');
    if (start == std::string::npos) return console_command_names("");
    const std::string text = current.substr(start);
    const std::size_t space = text.find(' ');
    if (space == std::string::npos) return console_command_names(text);
    const ConsoleCommand *command = find_command(text.substr(0u, space));
    if (command == nullptr || !command->symbol_argument) return {};
    const std::size_t word_start = text.find_last_of(' ') + 1u;
    const std::string word = text.substr(word_start);
    if (word.empty()) return {};
    return guest_symbol_names_with_prefix(word, 200u);
}

void console_tick(Runtime &runtime) {
    static bool started = false;
    if (!started) {
        started = true;
        console_print(std::string(host::game().title()) + " console. ` or F1 opens it; help lists the commands.");
        // Scripts first, so autoexec.cfg can use the commands they add.
        lua_console_start(runtime);
        std::filesystem::path autoexec = executable_directory() / "autoexec.cfg";
        if (const char *custom = std::getenv("PSPRECOMP_CONSOLE_AUTOEXEC"); custom != nullptr && *custom != '\0')
            autoexec = custom;
        try {
            run_file(runtime, autoexec, true);
        } catch (const std::exception &error) {
            console_print(std::string("error: ") + error.what());
        }
    }
    poll_command_file(runtime);
    std::string line;
    for (int budget = 64; budget > 0 && console_take_submitted(line); --budget) execute_line(runtime, line);
    lua_console_frame(runtime);
}

void console_execute(Runtime &runtime, const std::string &line) {
    execute_line(runtime, line);
}

} // namespace vcs
