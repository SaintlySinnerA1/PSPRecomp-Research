#pragma once

#include "psprecomp/decoder.hpp"

#include <string_view>

namespace psprecomp::codegen {

// VCRS.T is VMUL.T with fixed selectors S.yzx and T.zxy. Only the
// first three selectors change. The multiply reads both inputs before
// writeback and consumes the prefixes, even for a masked destination.
inline constexpr std::string_view vcrs_prefix =
    "    ctx.vfpu_ctrl[0] = (ctx.vfpu_ctrl[0] & ~0x3Fu) | 0x09u;\n"
    "    ctx.vfpu_ctrl[1] = (ctx.vfpu_ctrl[1] & ~0x3Fu) | 0x12u;\n";

// VDET.P is VDOT.P with T.yx and the opposite sign on the second
// prefixed S lane. Toggle its negate bit so a guest negate cancels it.
inline constexpr std::string_view vdet_prefix =
    "    ctx.vfpu_ctrl[0] ^= 0x20000u;\n"
    "    ctx.vfpu_ctrl[1] = (ctx.vfpu_ctrl[1] & ~0x0Fu) | 0x01u;\n";

// PSP cache-maintenance instructions operate on a cache that does not exist in
// the native host mapping.  Guest RAM is already coherent, so CACHE is only a
// hint here and must not become a host synchronization point.  SYNC remains a
// real ordering operation.
[[nodiscard]] constexpr std::string_view memory_ordering_statement(OpcodeKind kind) noexcept {
    switch (kind) {
    case OpcodeKind::Sync:
        return "    rt.memory().memory_barrier();\n";
    case OpcodeKind::Cache:
        return "    // PSP CACHE is a no-op in coherent host memory.\n";
    default:
        return {};
    }
}

} // namespace psprecomp::codegen
