#pragma once
// Hooks into the game's code for mods (scripts reach them through
// console_lua.cpp):
//
//  * Function hooks: any game function, by address. A "before" handler runs
//    when the function is called -- it can change the arguments in ctx, or
//    skip the function and supply its return value. An "after" handler runs
//    when it returns and can change v0/f0. Generated code checks a hook
//    bitmap at same-unit calls, jumps and returns (Runtime::set_guest_hook),
//    so every call reaches the hook.
//  * Object overrides: one object gets its own handler for a vtable slot (its
//    vtable is copied to mod memory and the slot pointed at a trampoline) or
//    for its per-frame state function (the PTMF at obj+0x68, called by
//    ObjMgr_Update). Other objects of the class are untouched.
//  * Mod memory: a heap in guest RAM above everything the game uses
//    (0x0A400000-0x0BEBFFFF) for vectors, vtable copies and mod data.
//
// Everything here runs on the emulation thread.

#include "psprecomp/runtime.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace vcs::mod {

enum class HookPhase { before, after };

// The one callback every function hook reports to (the Lua host). For
// `before`, return true to skip the game's function (set ctx v0/f0 first).
// For `after`, the return value is ignored; ctx holds the results.
using FunctionHookCallback = bool (*)(psprecomp::Runtime &, psprecomp::AllegrexContext &, std::uint32_t address,
                                      HookPhase phase);
void set_function_hook_callback(FunctionHookCallback callback);

// Installs (or updates) the hook at a function's entry. `after` asks for the
// after phase too. Throws std::runtime_error if there is no code there.
void hook_function(psprecomp::Runtime &runtime, std::uint32_t address, bool after);
void unhook_function(psprecomp::Runtime &runtime, std::uint32_t address);
// Functions the Lua host hooked (native hooks are not listed).
std::vector<std::uint32_t> hooked_functions();

// Native (C++) hooks: one handler per address, run before the Lua callback
// in both phases, with the same contract (before: return true to skip the
// game's function). They survive remove_all_hooks. nullptr removes it.
using NativeHook = bool (*)(psprecomp::Runtime &, psprecomp::AllegrexContext &, HookPhase phase);
void set_native_hook(psprecomp::Runtime &runtime, std::uint32_t address, NativeHook handler);

// Object overrides report to this callback with the object, the vtable slot
// (-1 for the state function) and where the game's own code for it is.
// Return true to skip the game's code (the handler returns to the caller
// with ctx v0/f0 as set); false runs it.
using ObjectHookCallback = bool (*)(psprecomp::Runtime &, psprecomp::AllegrexContext &, std::uint32_t object,
                                    int slot, std::uint32_t original);
void set_object_hook_callback(ObjectHookCallback callback);

// slot: vtable slot (message n is slot n + 5; see re/engine_notes.md).
void override_object_method(psprecomp::Runtime &runtime, std::uint32_t object, int slot);
void override_object_state(psprecomp::Runtime &runtime, std::uint32_t object);
// Removes one override (slot -1 = the state function) or, with all, every
// override of the object (and puts its own vtable back if it still lives).
void restore_object(psprecomp::Runtime &runtime, std::uint32_t object, int slot, bool all);
// Once per frame: forgets objects that died, and re-points a state override
// the game replaced (GameObject_SetState) at the trampoline again, keeping the
// game's new state function as the "original".
void object_hooks_frame(psprecomp::Runtime &runtime);

// Every hook and override removed, mod memory freed (Lua reset).
void remove_all_hooks(psprecomp::Runtime &runtime);

// Mod memory in guest RAM: 16-byte aligned, zero-filled. 0 when full.
inline constexpr std::uint32_t kModMemoryBase = 0x0A400000u;   // nothing of a game's is at or above this
std::uint32_t mod_alloc(psprecomp::Runtime &runtime, std::uint32_t size);
void mod_free(std::uint32_t address);
std::uint32_t mod_memory_used();

// Installs the trampolines (once, at startup).
void install_mod_hooks(psprecomp::Runtime &runtime);

} // namespace vcs::mod
