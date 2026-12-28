#include "host_check.hpp"
#include "psp/atrac_timeline.hpp"

using vcs::AtracTimeline;

int main() {
    // A looping track, with the numbers of a real one: 6345 blocks.
    AtracTimeline a = AtracTimeline::from_file(false, 1258u, 6494933u, 6345u, 598635, 6496186);
    check(a.first == 1327u && a.position == a.first, "music does not start after the lead-in and the delay");
    check(a.end == 6496259u && a.loop_start == 598704u && a.loop_end == 6496255u, "end or loop points off");
    check(a.next_samples() == 721u, "the first call gives the rest of its block");
    check(a.set_loops(-1), "a track with a loop refused to loop");
    std::uint64_t given = 0u;
    int jumps = 0;
    while (jumps < 3) {
        const std::uint32_t n = a.next_samples();
        check(n != 0u && n <= 1024u, "an endless track ran out");
        given += n;
        if (a.advance(n)) {
            ++jumps;
            check(a.position == a.loop_start && a.loops == -1, "went back to the wrong place");
        }
    }
    // This loop ends with a block, so it repeats without a gap or an extra sample.
    check(given == (6496256u - 1327u) + 2ull * (6496256u - 598704u), "a loop lost or gained samples");

    // Counted loops, then what lies behind the loop.
    AtracTimeline b = AtracTimeline::from_file(false, 0u, 10000u, 20u, 2000, 4000);
    check(b.set_loops(1), "counted loop refused");
    jumps = 0;
    std::uint32_t last = 0u;
    while (!b.done()) {
        last = b.next_samples();
        if (b.advance(last)) ++jumps;
    }
    check(jumps == 1 && b.position == b.end + 1u && b.end == 10068u, "counted loop did not play on to the end");
    check(last == 853u, "the last call gives only what is left");
    check(b.next_samples() == 0u && !b.set_loops(2) && !b.looping(), "a finished track looped again");

    // No loop in the file.
    AtracTimeline c = AtracTimeline::from_file(true, 2048u, 5000u, 8u, -1, -1);
    check(c.first == 2416u && c.end == 7415u && !c.has_loop() && !c.set_loops(-1), "a track without a loop");
    // No length in the file, and one longer than its blocks.
    check(AtracTimeline::from_file(false, 1024u, 0u, 4u, -1, -1).end == 4095u, "length from the blocks");
    check(AtracTimeline::from_file(false, 1024u, 99999u, 4u, -1, -1).end == 4095u, "length beyond the blocks");
    // A loop that makes no sense is no loop.
    check(!AtracTimeline::from_file(false, 1024u, 3000u, 5u, 900, 900).has_loop(), "an empty loop");
    return 0;
}
