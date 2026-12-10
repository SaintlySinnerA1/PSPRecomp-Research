// Hooks into the game's code for mods. See mod_hooks.hpp.

#include "mod_hooks.hpp"
#include "game_adapter.hpp"

#include "codedarms_game.hpp"
#include "console.hpp"
#include "vcs_profile.hpp"
#include "psprecomp/common.hpp"

#include <algorithm>
#include <cstring>
#include <map>
#include <stdexcept>
#include <unordered_map>

namespace vcs::mod {
using psprecomp::GuestMemory;
namespace {

// Host-only addresses (below guest RAM, so only the outer dispatcher's map
// holds them): where a hooked function returns to for its after phase, and
// the trampolines object overrides point at.
constexpr std::uint32_t kHookReturn = 0x00000F10u;
constexpr std::uint32_t kObjectTrampolineBase = 0x00001000u;
constexpr std::uint32_t kObjectTrampolineCount = 2048u;

constexpr std::uint32_t kModHeapBase = 0x0B000000u;
constexpr std::uint32_t kModHeapEnd = 0x0BEC0000u;  // then the host-call stack (vcs_profile.cpp); 0x0BF00000+ is the console's scratch

constexpr std::uint32_t kVtableOffset = 0xC0u;
constexpr std::uint32_t kStateFunctionOffset = 0x70u;  // function word of the PTMF at +0x68
constexpr std::uint32_t kVtableCopySlots = 48u;
constexpr std::uint32_t kVtableCopyBytes = 8u + kVtableCopySlots * 4u;

FunctionHookCallback g_function_callback = nullptr;
ObjectHookCallback g_object_callback = nullptr;

struct FunctionHook {
    psprecomp::Runtime::RecompiledFunction original{nullptr};
    std::string original_name;
    bool after{false};
    bool lua{false};             // hooked by the Lua host
    NativeHook native{nullptr};  // C++ handler
};
std::map<std::uint32_t, FunctionHook> g_function_hooks;

struct AfterFrame {
    std::uint32_t address;
    std::uint32_t return_address;
};
std::unordered_map<std::int32_t, std::vector<AfterFrame>> g_after_frames;

struct Trampoline {
    bool used{false};
    std::uint32_t object{0u};
    int slot{-1};
    std::uint32_t original{0u};
};
Trampoline g_trampolines[kObjectTrampolineCount];

struct ObjectOverrides {
    std::uint32_t id{0u};
    std::uint32_t own_vtable{0u};   // the class vtable it had
    std::uint32_t vtable_copy{0u};  // ours, in mod memory (0 = none yet)
    std::map<int, std::uint32_t> trampolines;  // slot (-1 = state) -> trampoline address
};
std::map<std::uint32_t, ObjectOverrides> g_objects;

std::map<std::uint32_t, std::uint32_t> g_heap_used;  // address -> size
std::map<std::uint32_t, std::uint32_t> g_heap_free{{kModHeapBase, kModHeapEnd - kModHeapBase}};

struct BaseGuard {
    psprecomp::AllegrexContext *saved;
    explicit BaseGuard(psprecomp::AllegrexContext &ctx) : saved(host_call_base()) { set_host_call_base(&ctx); }
    ~BaseGuard() { set_host_call_base(saved); }
};

bool run_function_callback(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx, std::uint32_t address,
                           HookPhase phase) {
    if (g_function_callback == nullptr) return false;
    BaseGuard base(ctx);
    try {
        return g_function_callback(runtime, ctx, address, phase);
    } catch (const std::exception &error) {
        console_print(std::string("hook error: ") + error.what());
        return false;
    }
}

void function_trampoline(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    const std::uint32_t address = runtime.memory().canonical(ctx.pc);
    const auto found = g_function_hooks.find(address);
    if (found == g_function_hooks.end()) {
        runtime.stop("mod hook trampoline reached at " + psprecomp::hex32(address) + " with no hook there");
        return;
    }
    // Copy: a handler may unhook (and erase the entry) while it runs.
    const FunctionHook hook = found->second;
    bool skip = false;
    if (hook.native != nullptr) {
        BaseGuard base(ctx);
        skip = hook.native(runtime, ctx, HookPhase::before);
    }
    if (!skip && hook.lua) skip = run_function_callback(runtime, ctx, address, HookPhase::before);
    if (skip) {
        ctx.pc = ctx.gpr[31];
        return;
    }
    if (hook.after || hook.native != nullptr) {
        auto &frames = g_after_frames[psprecomp::runtime_thread_uid()];
        // A function that never returns (a thread's entry) would pile frames
        // up; past this, calls just skip their after phase.
        if (frames.size() < 512u) {
            frames.push_back(AfterFrame{address, ctx.gpr[31]});
            ctx.set_gpr(31, kHookReturn);
        }
    }
    ctx.pc = address;
    hook.original(runtime, ctx);
}

void hook_return(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    auto found = g_after_frames.find(psprecomp::runtime_thread_uid());
    if (found == g_after_frames.end() || found->second.empty()) {
        runtime.stop("a hooked function returned on a thread with no hook frame");
        return;
    }
    const AfterFrame frame = found->second.back();
    found->second.pop_back();
    ctx.set_gpr(31, frame.return_address);
    const auto hook = g_function_hooks.find(frame.address);
    if (hook != g_function_hooks.end()) {
        const NativeHook native = hook->second.native;
        const bool lua = hook->second.lua;
        if (native != nullptr) {
            BaseGuard base(ctx);
            native(runtime, ctx, HookPhase::after);
        }
        if (lua) run_function_callback(runtime, ctx, frame.address, HookPhase::after);
    }
    ctx.pc = frame.return_address;
}

void object_trampoline(psprecomp::Runtime &runtime, psprecomp::AllegrexContext &ctx) {
    const std::uint32_t index = (ctx.pc - kObjectTrampolineBase) / 4u;
    if (index >= kObjectTrampolineCount || !g_trampolines[index].used) {
        runtime.stop("object override trampoline " + psprecomp::hex32(ctx.pc) + " called after it was released");
        return;
    }
    const Trampoline trampoline = g_trampolines[index];
    bool skip = false;
    if (g_object_callback != nullptr) {
        BaseGuard base(ctx);
        try {
            skip = g_object_callback(runtime, ctx, trampoline.object, trampoline.slot, trampoline.original);
        } catch (const std::exception &error) {
            console_print(std::string("override error: ") + error.what());
        }
    }
    // The game's own code for it runs with the registers as they were (or as
    // the handler changed them), returning straight to the caller.
    ctx.pc = skip ? ctx.gpr[31] : trampoline.original;
}

std::uint32_t take_trampoline(std::uint32_t object, int slot, std::uint32_t original) {
    for (std::uint32_t i = 0; i < kObjectTrampolineCount; ++i) {
        if (g_trampolines[i].used) continue;
        g_trampolines[i] = Trampoline{true, object, slot, original};
        return kObjectTrampolineBase + i * 4u;
    }
    throw std::runtime_error("too many object overrides at once (2048)");
}

void release_trampoline(std::uint32_t address) {
    const std::uint32_t index = (address - kObjectTrampolineBase) / 4u;
    if (index < kObjectTrampolineCount) g_trampolines[index] = Trampoline{};
}

Trampoline &trampoline_at(std::uint32_t address) { return g_trampolines[(address - kObjectTrampolineBase) / 4u]; }

bool object_alive(GuestMemory &memory, std::uint32_t object, std::uint32_t id) {
    return game::find_object(memory, id) == object;
}

ObjectOverrides &overrides_for(psprecomp::Runtime &runtime, std::uint32_t object) {
    GuestMemory &memory = runtime.memory();
    auto found = g_objects.find(object);
    const std::uint32_t id = memory.load32(object + game::kObjId);
    if (found != g_objects.end() && found->second.id != id) {
        // Same address, a new object: the old one's overrides are stale.
        restore_object(runtime, object, -1, true);
        found = g_objects.end();
    }
    if (found == g_objects.end()) {
        if (!object_alive(memory, object, id)) throw std::runtime_error("not a live object: " + psprecomp::hex32(object));
        found = g_objects.emplace(object, ObjectOverrides{id}).first;
    }
    return found->second;
}

void drop_object(psprecomp::Runtime &runtime, std::uint32_t object, bool alive) {
    auto found = g_objects.find(object);
    if (found == g_objects.end()) return;
    GuestMemory &memory = runtime.memory();
    ObjectOverrides &o = found->second;
    for (const auto &[slot, trampoline] : o.trampolines) {
        if (alive && slot < 0 && memory.load32(object + kStateFunctionOffset) == trampoline)
            memory.store32(object + kStateFunctionOffset, trampoline_at(trampoline).original);
        release_trampoline(trampoline);
    }
    if (o.vtable_copy != 0u) {
        if (alive && memory.load32(object + kVtableOffset) == o.vtable_copy) memory.store32(object + kVtableOffset, o.own_vtable);
        mod_free(o.vtable_copy);
    }
    g_objects.erase(found);
}

} // namespace

void set_function_hook_callback(FunctionHookCallback callback) { g_function_callback = callback; }
void set_object_hook_callback(ObjectHookCallback callback) { g_object_callback = callback; }

namespace {
FunctionHook &install_hook(psprecomp::Runtime &runtime, std::uint32_t c) {
    auto found = g_function_hooks.find(c);
    if (found != g_function_hooks.end()) return found->second;
    if (!host::game().hook_range().contains(c) || (c & 3u) != 0u)
        throw std::runtime_error("not a game code address: " + psprecomp::hex32(c));
    FunctionHook hook;
    hook.original = runtime.function_at(c);
    if (hook.original == nullptr) throw std::runtime_error("no game code starts at " + psprecomp::hex32(c));
    hook.original_name = runtime.function_name_at(c);
    FunctionHook &stored = g_function_hooks.emplace(c, hook).first->second;
    runtime.register_function(c, function_trampoline, "mod_hook_" + psprecomp::hex32(c));
    runtime.set_guest_hook(c, true);
    return stored;
}

void release_hook(psprecomp::Runtime &runtime, std::uint32_t c) {
    const auto found = g_function_hooks.find(c);
    if (found == g_function_hooks.end() || found->second.lua || found->second.native != nullptr) return;
    runtime.set_guest_hook(c, false);
    runtime.register_function(c, found->second.original,
                              found->second.original_name.empty() ? "recomp_unit_restored" : found->second.original_name);
    // Calls already inside it still return through kHookReturn; their frames
    // see no hook any more and just return.
    g_function_hooks.erase(found);
}
} // namespace

void set_native_hook(psprecomp::Runtime &runtime, std::uint32_t address, NativeHook handler) {
    const std::uint32_t c = runtime.memory().canonical(address);
    if (handler != nullptr) {
        install_hook(runtime, c).native = handler;
        return;
    }
    const auto found = g_function_hooks.find(c);
    if (found == g_function_hooks.end()) return;
    found->second.native = nullptr;
    release_hook(runtime, c);
}

void hook_function(psprecomp::Runtime &runtime, std::uint32_t address, bool after) {
    const std::uint32_t c = runtime.memory().canonical(address);
    auto found = g_function_hooks.find(c);
    if (found != g_function_hooks.end() && found->second.lua) {
        found->second.after = found->second.after || after;
        return;
    }
    FunctionHook &hook = install_hook(runtime, c);
    hook.lua = true;
    hook.after = after;
}

void unhook_function(psprecomp::Runtime &runtime, std::uint32_t address) {
    const std::uint32_t c = runtime.memory().canonical(address);
    const auto found = g_function_hooks.find(c);
    if (found == g_function_hooks.end()) return;
    found->second.lua = false;
    found->second.after = false;
    release_hook(runtime, c);
}

std::vector<std::uint32_t> hooked_functions() {
    std::vector<std::uint32_t> list;
    for (const auto &[address, hook] : g_function_hooks)
        if (hook.lua) list.push_back(address);
    return list;
}

void override_object_method(psprecomp::Runtime &runtime, std::uint32_t object, int slot) {
    if (slot < 0 || static_cast<std::uint32_t>(slot) >= kVtableCopySlots)
        throw std::runtime_error("vtable slot out of range (0-" + std::to_string(kVtableCopySlots - 1u) + ")");
    GuestMemory &memory = runtime.memory();
    ObjectOverrides &o = overrides_for(runtime, object);
    if (o.trampolines.count(slot) != 0u) return;
    if (o.vtable_copy == 0u) {
        const std::uint32_t vtable = memory.load32(object + kVtableOffset);
        if (vtable < 0x08800000u || vtable >= 0x0A000000u) throw std::runtime_error("object has no vtable: " + psprecomp::hex32(object));
        const std::uint32_t copy = mod_alloc(runtime, kVtableCopyBytes);
        if (copy == 0u) throw std::runtime_error("mod memory full");
        for (std::uint32_t i = 0; i < kVtableCopyBytes; i += 4u) memory.store32(copy + i, memory.load32(vtable + i));
        o.own_vtable = vtable;
        o.vtable_copy = copy;
        memory.store32(object + kVtableOffset, copy);
    }
    const std::uint32_t entry = o.vtable_copy + 8u + static_cast<std::uint32_t>(slot) * 4u;
    const std::uint32_t trampoline = take_trampoline(object, slot, memory.load32(entry));
    o.trampolines[slot] = trampoline;
    memory.store32(entry, trampoline);
}

void override_object_state(psprecomp::Runtime &runtime, std::uint32_t object) {
    GuestMemory &memory = runtime.memory();
    ObjectOverrides &o = overrides_for(runtime, object);
    if (o.trampolines.count(-1) != 0u) return;
    const std::uint32_t current = memory.load32(object + kStateFunctionOffset);
    const std::uint32_t trampoline = take_trampoline(object, -1, current);
    o.trampolines[-1] = trampoline;
    memory.store32(object + kStateFunctionOffset, trampoline);
}

void restore_object(psprecomp::Runtime &runtime, std::uint32_t object, int slot, bool all) {
    auto found = g_objects.find(object);
    if (found == g_objects.end()) return;
    GuestMemory &memory = runtime.memory();
    const bool alive = object_alive(memory, object, found->second.id);
    if (all) {
        drop_object(runtime, object, alive);
        return;
    }
    ObjectOverrides &o = found->second;
    const auto entry = o.trampolines.find(slot);
    if (entry == o.trampolines.end()) return;
    const std::uint32_t trampoline = entry->second;
    const std::uint32_t original = trampoline_at(trampoline).original;
    if (alive) {
        if (slot < 0) {
            if (memory.load32(object + kStateFunctionOffset) == trampoline) memory.store32(object + kStateFunctionOffset, original);
        } else if (o.vtable_copy != 0u) {
            memory.store32(o.vtable_copy + 8u + static_cast<std::uint32_t>(slot) * 4u, original);
        }
    }
    release_trampoline(trampoline);
    o.trampolines.erase(entry);
    if (o.trampolines.empty()) drop_object(runtime, object, alive);
}

void object_hooks_frame(psprecomp::Runtime &runtime) {
    GuestMemory &memory = runtime.memory();
    std::vector<std::uint32_t> dead;
    for (auto &[object, o] : g_objects) {
        if (!object_alive(memory, object, o.id)) {
            dead.push_back(object);
            continue;
        }
        const auto state = o.trampolines.find(-1);
        if (state != o.trampolines.end()) {
            const std::uint32_t current = memory.load32(object + kStateFunctionOffset);
            if (current != state->second) {
                trampoline_at(state->second).original = current;
                memory.store32(object + kStateFunctionOffset, state->second);
            }
        }
    }
    for (const std::uint32_t object : dead) drop_object(runtime, object, false);
}

void remove_all_hooks(psprecomp::Runtime &runtime) {
    for (const std::uint32_t address : hooked_functions()) unhook_function(runtime, address);
    std::vector<std::uint32_t> objects;
    for (const auto &[object, o] : g_objects) objects.push_back(object);
    for (const std::uint32_t object : objects) restore_object(runtime, object, -1, true);
    g_heap_used.clear();
    g_heap_free = {{kModHeapBase, kModHeapEnd - kModHeapBase}};
}

std::uint32_t mod_alloc(psprecomp::Runtime &runtime, std::uint32_t size) {
    size = std::max<std::uint32_t>(16u, (size + 15u) & ~15u);
    for (auto it = g_heap_free.begin(); it != g_heap_free.end(); ++it) {
        if (it->second < size) continue;
        const std::uint32_t address = it->first;
        const std::uint32_t remaining = it->second - size;
        g_heap_free.erase(it);
        if (remaining != 0u) g_heap_free.emplace(address + size, remaining);
        g_heap_used.emplace(address, size);
        for (std::uint32_t i = 0; i < size; i += 4u) runtime.memory().store32(address + i, 0u);
        return address;
    }
    return 0u;
}

void mod_free(std::uint32_t address) {
    const auto used = g_heap_used.find(address);
    if (used == g_heap_used.end()) return;
    std::uint32_t start = address;
    std::uint32_t size = used->second;
    g_heap_used.erase(used);
    // Merge with free neighbours.
    auto next = g_heap_free.lower_bound(start);
    if (next != g_heap_free.end() && start + size == next->first) {
        size += next->second;
        next = g_heap_free.erase(next);
    }
    if (next != g_heap_free.begin()) {
        auto previous = std::prev(next);
        if (previous->first + previous->second == start) {
            start = previous->first;
            size += previous->second;
            g_heap_free.erase(previous);
        }
    }
    g_heap_free.emplace(start, size);
}

std::uint32_t mod_memory_used() {
    std::uint32_t total = 0u;
    for (const auto &[address, size] : g_heap_used) total += size;
    return total;
}

void install_mod_hooks(psprecomp::Runtime &runtime) {
    runtime.register_function(kHookReturn, hook_return, "mod_hook_return");
    for (std::uint32_t i = 0; i < kObjectTrampolineCount; ++i)
        runtime.register_function(kObjectTrampolineBase + i * 4u, object_trampoline, "mod_object_trampoline");
}

} // namespace vcs::mod
