#pragma once
// Mod memory's blocks (mod_hooks.hpp): two parts, one for large blocks (whole
// maps) and one for the rest, so that a map leaves room for what comes after
// it. A part that is full takes from the other.
#include <algorithm>
#include <cstdint>
#include <map>

namespace vcs::mod {

class ModHeap {
public:
    // [low, split) for blocks of `large` bytes and more, [split, end) for the rest.
    // The gap below the split keeps the parts' free blocks from growing together.
    ModHeap(std::uint32_t low, std::uint32_t split, std::uint32_t end, std::uint32_t large)
        : whole_{{low, split - kGap - low}, {split, end - split}}, free_(whole_), split_(split), large_(large) {}

    static std::uint32_t rounded(std::uint32_t size) { return std::max<std::uint32_t>(16u, (size + 15u) & ~15u); }

    std::uint32_t take(std::uint32_t size) {   // 0: no room
        size = rounded(size);
        const auto fits = [size](const auto &block) { return block.second >= size; };
        auto it = std::find_if(size >= large_ ? free_.begin() : free_.lower_bound(split_), free_.end(), fits);
        if (it == free_.end()) it = std::find_if(free_.begin(), free_.end(), fits);
        if (it == free_.end()) return 0u;
        const auto [address, room] = *it;
        free_.erase(it);
        if (room != size) free_.emplace(address + size, room - size);
        used_.emplace(address, size);
        return address;
    }
    void give_back(std::uint32_t address) {
        const auto used = used_.find(address);
        if (used == used_.end()) return;
        std::uint32_t start = address, size = used->second;
        used_.erase(used);
        // Merge with free neighbours.
        auto next = free_.lower_bound(start);
        if (next != free_.end() && start + size == next->first) {
            size += next->second;
            next = free_.erase(next);
        }
        if (next != free_.begin()) {
            const auto before = std::prev(next);
            if (before->first + before->second == start) {
                start = before->first;
                size += before->second;
                free_.erase(before);
            }
        }
        free_.emplace(start, size);
    }
    void clear() { used_.clear(); free_ = whole_; }
    std::uint32_t used() const {
        std::uint32_t total = 0u;
        for (const auto &[address, size] : used_) total += size;
        return total;
    }

private:
    static constexpr std::uint32_t kGap = 0x100u;
    std::map<std::uint32_t, std::uint32_t> whole_, free_, used_;   // address -> size
    std::uint32_t split_, large_;
};

} // namespace vcs::mod
