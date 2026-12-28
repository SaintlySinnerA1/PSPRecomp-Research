#include "host_check.hpp"
#include "psp/atrac_timeline.hpp"

using vcs::AtracTimeline;

int main() {
    // A looping track, with the numbers of a real one: 6345 blocks.
    AtracTimeline a = AtracTimeline::from_file(false, 1258u, false, 6494933u, 6345u, 598635, 6496186);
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
    AtracTimeline b = AtracTimeline::from_file(false, 1024u, false, 10000u, 20u, 2000, 4000);
    check(b.set_loops(1), "counted loop refused");
    jumps = 0;
    std::uint32_t last = 0u;
    int finishes = 0;
    while (!b.done()) {
        last = b.next_samples();
        finishes += b.last_call(last) ? 1 : 0;
        if (b.advance(last)) ++jumps;
    }
    check(jumps == 1 && b.position == b.end + 1u && b.end == 11092u, "counted loop did not play on to the end");
    check(last == 853u && finishes == 1, "the last call gives only what is left, and only it is the last");
    check(b.next_samples() == 0u && !b.set_loops(2) && !b.looping(), "a finished track looped again");

    // No loop in the file.
    AtracTimeline c = AtracTimeline::from_file(true, 2048u, false, 5000u, 8u, -1, -1);
    check(c.first == 2416u && c.end == 7415u && !c.has_loop() && !c.set_loops(-1), "a track without a loop");
    // No length in the file, and one longer than its blocks.
    check(AtracTimeline::from_file(false, 1024u, false, 0u, 4u, -1, -1).end == 4095u, "length from the blocks");
    check(AtracTimeline::from_file(false, 1024u, false, 99999u, 4u, -1, -1).end == 4095u, "length beyond the blocks");
    // A loop that makes no sense is no loop.
    check(!AtracTimeline::from_file(false, 1024u, false, 3000u, 5u, 900, 900).has_loop(), "an empty loop");

    // A loop that ends with the track, once more: the end is reached twice, and
    // only the second time is the last call.
    AtracTimeline d = AtracTimeline::from_file(false, 1024u, false, 4000u, 5u, 1024 + 500, 1024 + 3999);
    check(d.loop_end == d.end && d.set_loops(1), "a loop to the very end");
    finishes = jumps = 0;
    int early = 0;
    while (!d.done()) {
        const std::uint32_t n = d.next_samples();
        const bool finish = d.last_call(n);
        finishes += finish ? 1 : 0;
        if (d.advance(n)) { ++jumps; early += finish ? 1 : 0; }
    }
    check(jumps == 1 && finishes == 1 && early == 0, "the last repeat was cut off");

    // The "fact" chunk: no lead-in named means one block; three numbers in an
    // ATRAC3+ file move everything 184 samples.
    check(AtracTimeline::from_file(true, 0u, false, 5000u, 8u, -1, -1).first == 2416u &&
              AtracTimeline::from_file(false, 0u, false, 5000u, 8u, -1, -1).first == 1093u, "default lead-in");
    const AtracTimeline e = AtracTimeline::from_file(true, 2048u, true, 9000u, 8u, 3000, 9000);
    check(e.first == 2232u && e.loop_start == 3184u && e.loop_end == 9184u, "the 184 samples");
    check(AtracTimeline::from_file(true, 0u, true, 5000u, 8u, -1, -1).first == 2232u, "184 off the default");
    check(!AtracTimeline::from_file(true, 2048u, true, 9000u, 8u, 183, 9000).has_loop(), "a loop before the file");
    check(AtracTimeline::from_file(false, 1024u, true, 9000u, 12u, 183, 9000).loop_start == 252u, "ATRAC3 is not moved");

    // Starting elsewhere forgets the loops.
    a.restart_at(a.first + 5000u);
    check(a.loops == 0 && a.position == a.first + 5000u, "loops outlived a restart");
    check(a.blocks_before(1024u * 5u + 68u) == 2u && a.blocks_before(1024u * 5u + 69u) == 1u &&
              a.blocks_before(10u) == 0u, "blocks to decode before a sample");
    return 0;
}
