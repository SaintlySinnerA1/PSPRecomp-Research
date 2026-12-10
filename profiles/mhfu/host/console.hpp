#pragma once
// The developer console: a log, a command line and the commands behind it.
//
// Three parties share it. The display window's thread edits the command line
// and draws the log (console_ui_*); commands typed there wait in a queue until
// the game's main loop reaches its end-of-frame wait, where codedarms_console_tick
// runs them on the emulation thread -- between two game frames, the one place
// where reading and writing the game's objects cannot race the game itself.
// Game functions a command calls are queued on the main thread and start right
// after the tick (vcs::queue_guest_call).

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace psprecomp {
class Runtime;
}

namespace vcs {

// --- log (any thread) -------------------------------------------------------

// Appends a line (or several, split on '\n') to the console log, and echoes it
// to stderr as "[console] ...".
void console_print(const std::string &text);
void console_printf(const char *format, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;
void console_clear();
// The newest `count` lines, skipping the newest `skip` (for scrolling back),
// oldest first. `total` receives the number of lines held.
std::vector<std::string> console_lines(std::size_t count, std::size_t skip, std::size_t &total);
// Called (from whichever thread printed) after the log changes.
void console_set_log_listener(void (*listener)());

// --- commands ---------------------------------------------------------------

// Queues a command line for the next tick. Several commands may be separated
// by ';'. Any thread.
void console_submit(const std::string &line);
// The oldest queued line, for the tick. False when nothing is queued.
bool console_take_submitted(std::string &line);
// Names of the registered commands starting with prefix, sorted.
std::vector<std::string> console_command_names(const std::string &prefix);
// Words that complete the word being typed at the end of `line` (a command
// name, or for commands that take one, a guest symbol name).
std::vector<std::string> console_completions(const std::string &line);

// Runs a command line now (several commands with ';'). Emulation thread,
// between frames: the Lua function game.command uses it.
void console_execute(psprecomp::Runtime &runtime, const std::string &line);

// Runs queued commands and the per-frame toggles (god mode and the like).
// Called by the profile from the main loop's end-of-frame vblank wait.
void codedarms_console_tick(psprecomp::Runtime &runtime);

// --- window side (display window thread) ------------------------------------

// Creates the overlay for the game window. Windows only; elsewhere a no-op.
void console_ui_attach(void *window);
// True while the console is open: the game gets no keyboard input then.
bool console_ui_is_open() noexcept;
// Offers a window message to the console. True if it consumed it.
bool console_ui_message(void *window, unsigned message, std::uintptr_t wparam, std::intptr_t lparam);

} // namespace vcs
