#pragma once

#include <algorithm>
#include <cstdint>

namespace vcs {

// Where an ATRAC track starts, ends and loops, in the decoder's own samples.
//
// The decoder's first samples are not music: the encoder's lead-in (named in
// the file) and the codec's own delay come before it. The file counts its loop
// points from the lead-in. As the PSP does it (uOFW, libatrac3plus, MIT): every
// call decodes one block; the first and the last call give a part of one; when
// the block that holds the loop's last sample has been given, play goes on at
// the loop's first. What lies behind the loop is heard only once no loops are
// left.
struct AtracTimeline {
    std::uint32_t frame{1024u};     // samples in one block
    std::uint32_t delay{69u};       // the codec's own samples before any sound
    std::uint32_t first{};          // the music's first sample
    std::uint32_t end{};            // its last
    std::uint32_t loop_start{};
    std::uint32_t loop_end{};       // its last sample; 0: the track has no loop
    std::uint32_t position{};       // the next sample to give
    std::int32_t loops{};           // times still to go back; negative: always

    // lead_in, total: from the file's "fact" chunk, 0 when it names none;
    // long_fact: that chunk holds three numbers.
    // loop_begin, loop_last: the file's loop points, begin < 0 when it has none.
    static AtracTimeline from_file(bool atrac3plus, std::uint32_t lead_in, bool long_fact, std::uint32_t total,
                                   std::uint32_t blocks, std::int64_t loop_begin, std::int64_t loop_last) {
        AtracTimeline line;
        line.frame = atrac3plus ? 2048u : 1024u;
        line.delay = atrac3plus ? 368u : 69u;
        const std::uint32_t delay = line.delay;
        if (lead_in == 0u) lead_in = line.frame;
        if (long_fact && atrac3plus) {
            // These files are counted 184 samples earlier. A loop that would
            // then start before the file does is none.
            lead_in -= std::min(lead_in, 184u);
            if (loop_begin >= 0) { loop_begin -= 184; loop_last -= 184; }
        }
        line.first = lead_in + delay;
        const std::uint32_t held = blocks * line.frame;
        line.end = total != 0u ? line.first + total : held;
        if (held != 0u) line.end = std::min(line.end, held);
        line.end = line.end == 0u ? 0u : line.end - 1u;
        if (loop_begin >= 0 && loop_last > loop_begin && loop_begin + delay < line.end) {
            line.loop_start = static_cast<std::uint32_t>(loop_begin) + delay;
            line.loop_end = std::min(static_cast<std::uint32_t>(loop_last) + delay, line.end);
        }
        line.position = line.first;
        return line;
    }

    [[nodiscard]] bool has_loop() const { return loop_end != 0u; }
    [[nodiscard]] bool done() const { return position > end; }
    // Still inside the loop, or going back to it.
    [[nodiscard]] bool looping() const { return has_loop() && (loops != 0 || position <= loop_end); }

    // How many samples the next call gives: to the end of the block at most.
    [[nodiscard]] std::uint32_t next_samples() const {
        if (done()) return 0u;
        const std::uint32_t last_of_block = position / frame * frame + (frame - 1u);
        return std::min(last_of_block, end) - position + 1u;
    }

    // Whether the call that gives these samples is the last one. Ask before
    // advance: a counted loop's last repeat still has to be heard.
    [[nodiscard]] bool last_call(std::uint32_t samples) const {
        return loops == 0 && position + samples > end;
    }

    // Blocks that must be decoded and dropped before the one with `sample`.
    [[nodiscard]] std::uint32_t blocks_before(std::uint32_t sample) const {
        return std::min(sample / frame, sample % frame < delay ? 2u : 1u);
    }

    // The PSP's way to play from elsewhere: it forgets the loops.
    void restart_at(std::uint32_t sample) {
        position = sample;
        loops = 0;
    }

    // False when the track cannot loop (any more).
    [[nodiscard]] bool set_loops(std::int32_t count) {
        if (!has_loop() || (loops == 0 && position > loop_end)) return false;
        loops = count;
        return true;
    }

    // Moves past samples just given. True when play goes on elsewhere, at the
    // loop's start.
    bool advance(std::uint32_t samples) {
        position += samples;
        if (!has_loop() || loops == 0 || position <= loop_end) return false;
        position = loop_start;
        if (loops > 0) --loops;
        return true;
    }
};

} // namespace vcs
