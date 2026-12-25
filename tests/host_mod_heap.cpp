#include "mod/mod_heap.hpp"
#include "host_check.hpp"

using vcs::mod::ModHeap;

int main() {
    constexpr std::uint32_t kLow = 0x0A400000u, kSplit = 0x0B000000u, kEnd = 0x0BEC0000u, kLarge = 512u * 1024u;
    ModHeap heap(kLow, kSplit, kEnd, kLarge);
    const std::uint32_t map = heap.take(5u << 20u), person = heap.take(0x6001u);
    check(map == kLow, "a map goes to the lower part");
    check(person == kSplit && heap.take(1u) == kSplit + 0x6010u, "the rest goes to the upper part, in 16s");
    check(heap.used() == (5u << 20u) + 0x6010u + 16u, "used counts both");
    // Maps past the lower part's room take from the upper; then nothing is left for one.
    check(heap.take(10u << 20u) > kSplit, "a map that does not fit below goes above");
    check(heap.take(10u << 20u) == 0u, "no room is 0");
    // People past the upper part's room take from the lower.
    std::uint32_t last = 0u;
    while (const std::uint32_t at = heap.take(0x40000u)) last = at;
    check(last > kLow && last < kSplit, "a full upper part takes from the lower");
    heap.clear();
    // Given back, neighbours join; the two parts never do.
    const std::uint32_t a = heap.take(0x100u), b = heap.take(0x100u), c = heap.take(0x100u);
    heap.give_back(a);
    heap.give_back(c);
    heap.give_back(b);
    heap.give_back(b);   // twice is nothing
    check(heap.used() == 0u && heap.take(kEnd - kSplit) == kSplit, "all of the upper part is one block again");
    heap.clear();
    check(heap.take(kEnd - kLow - 0x100u) == 0u, "no block lies over the split");
    return 0;
}
