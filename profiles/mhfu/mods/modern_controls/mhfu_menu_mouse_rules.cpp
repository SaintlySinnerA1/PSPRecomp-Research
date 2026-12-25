// The rules of mhfu_menu_mouse.hpp, without the game (tests/menu_mouse_test.cpp).

#include "mhfu_menu_mouse.hpp"

#include <algorithm>
#include <cmath>

namespace mhfu {

bool MenuWindow::holds(float px, float py) const {
    return px >= static_cast<float>(x) && px < static_cast<float>(x + w) && py >= static_cast<float>(y) && py < static_cast<float>(y + h);
}

int menu_row_at(const MenuWindow &list, float px, float py) {
    if (list.step <= 0 || list.rows <= 0) return -1;
    constexpr float kBeside = 6.0f;
    if (px < static_cast<float>(list.bar_x) - kBeside || px >= static_cast<float>(list.bar_x + list.bar_w) + kBeside) return -1;
    // Each row owns half of the gap on either side of its bar.
    const float gap = static_cast<float>(list.step - list.bar_h) * 0.5f;
    const float row = std::floor((py - static_cast<float>(list.bar_y) + gap) / static_cast<float>(list.step));
    return row >= 0.0f && row < static_cast<float>(list.rows) ? static_cast<int>(row) : -1;
}

int menu_arrow_at(const MenuWindow &list, float px, float py) {
    if (!list.holds(px, py) || py >= static_cast<float>(list.bar_y)) return 0;
    const float from_left = px - static_cast<float>(list.x), from_right = static_cast<float>(list.x + list.w) - px;
    if (list.w >= 200) return from_right < 24.0f || from_right > 100.0f ? 0 : from_right > 62.0f ? -1 : 1;
    return from_left < 20.0f ? -1 : from_right < 20.0f ? 1 : 0;
}

QuantityPart quantity_part_at(float px, float py) {
    if (px < 8.0f || px >= 248.0f || py < 25.0f || py >= 103.0f) return QuantityPart::None;
    if (px < 212.0f) return QuantityPart::Take;
    return py < 63.0f ? QuantityPart::More : py >= 78.0f ? QuantityPart::Fewer : QuantityPart::Take;
}

bool menu_of_slabs(const std::vector<MenuWindow> &slabs, int cursor, int rows, MenuWindow &menu) {
    if (rows <= 0 || cursor < 0 || cursor >= rows) return false;
    for (std::size_t first = 0; first + static_cast<std::size_t>(rows) <= slabs.size(); ++first) {
        const MenuWindow &a = slabs[first];
        const auto beside = [&](const MenuWindow &o) { return o.x == a.x && o.w == a.w && o.h == a.h; };
        const int step = rows > 1 ? slabs[first + 1].y - a.y : a.h;
        bool even = a.w > 0 && a.h > 0 && step >= a.h;
        for (int k = 1; k < rows && even; ++k) {
            const MenuWindow &o = slabs[first + static_cast<std::size_t>(k)];
            even = beside(o) && o.y == a.y + step * k;
        }
        // One more of them: it is another menu's column.
        const std::size_t after = first + static_cast<std::size_t>(rows);
        if (!even || (after < slabs.size() && beside(slabs[after])) || (first > 0 && beside(slabs[first - 1]))) continue;
        menu = {};
        menu.x = menu.bar_x = a.x, menu.y = menu.bar_y = a.y, menu.w = menu.bar_w = a.w;
        menu.h = step * (rows - 1) + a.h, menu.bar_h = a.h, menu.step = step, menu.rows = rows, menu.cursor = cursor;
        return true;
    }
    return false;
}

namespace { bool among(const std::vector<std::uint32_t> &v, std::uint32_t r) { return std::find(v.begin(), v.end(), r) != v.end(); } }

ListSense::Known *ListSense::find(const MenuWindow &list) {
    for (Known &k : known_) if (k.list.same_place(list)) return &k;
    return nullptr;
}
void ListSense::Known::moves(std::uint32_t r) {
    if (!among(good, r)) good.push_back(r);
    std::erase(bad, r);
}
void ListSense::drawn(const MenuWindow &list, std::uint32_t reader, std::uint64_t frame) {
    constexpr std::uint64_t kGone = 3u;
    Known *k = find(list);
    if (k == nullptr) {
        known_.push_back({list, frame, reader, false, 0, {}, {}});
        return;
    }
    if (frame - k->seen > kGone) {   // opened again, perhaps by somebody else
        k->sure = false;
        k->rows = 0;
        k->bad.clear();
    }
    else if (list.cursor != k->list.cursor) {
        k->moves(reader);
        k->sure = true;
    }
    if (list.cursor >= k->rows || (k->rows == 1 && !k->sure && k->reader != reader)) k->rows = 0;   // it has more after all
    k->list = list;
    k->seen = frame;
    k->reader = reader;
}
void ListSense::refused(const MenuWindow &list, std::uint32_t reader, bool first) {
    Known *k = find(list);
    if (k == nullptr) return;
    if (first && (among(k->good, reader) || (!k->sure && !among(k->bad, reader)))) {
        k->rows = 1;
        return;
    }
    if (!among(k->bad, reader)) {
        std::erase(k->good, reader);
        k->bad.push_back(reader);
    }
}
void ListSense::taken(const MenuWindow &list, std::uint32_t reader) {
    if (Known *k = find(list); k != nullptr && !among(k->bad, reader) && (!k->sure || among(k->good, reader))) {
        k->moves(reader);
        k->sure = true;
    }
}
bool ListSense::listens(const MenuWindow &list, std::uint32_t reader) const {
    for (const Known &k : known_)
        if (k.list.same_place(list)) return among(k.good, reader) || (!k.sure && !among(k.bad, reader));
    return true;
}

void ListSense::has_rows(const MenuWindow &list, int rows) {
    if (Known *k = find(list)) k->rows = rows;
}
bool ListSense::has_row(const MenuWindow &list, int row) const {
    for (const Known &k : known_)
        if (k.list.same_place(list)) return k.rows == 0 || row < k.rows;
    return true;
}

void RowWalk::start(int row, bool confirm) {
    if (confirming() && !confirm) return;
    rows_found_ = 0;
    refused_ = false;
    if (active_ && row == row_) {
        confirm_ = confirm_ || confirm;
        return;
    }
    // A press under way is still waited for: its row is not known yet.
    row_ = row;
    confirm_ = confirm;
    if (!active_) pressed_ = false;
    active_ = true;
}

RowWalk::Press RowWalk::next(int cursor) {
    if (!active_) return Press::None;
    if (pressed_ && cursor == before_) {   // also on the row wanted: it is about to leave it
        if (++waited_ < kPatience) return Press::None;
        pressed_ = false;
        if (cursor != row_) {   // these presses do not move this list
            active_ = false;
            refused_ = true;
            return Press::None;
        }
    }
    if (cursor == row_) {
        active_ = false;
        return confirm_ ? Press::Confirm : Press::None;
    }
    if (pressed_ && (cursor > before_) != down_ && cursor != before_) {
        // The other way: round the end of the list (back to its last row then), or somewhere else altogether.
        active_ = false;
        if (!down_ || cursor != 0) return Press::None;
        rows_found_ = before_ + 1;
        return Press::Up;
    }
    before_ = cursor;
    waited_ = 0;
    pressed_ = true;
    down_ = cursor < row_;
    return down_ ? Press::Down : Press::Up;
}

}  // namespace mhfu
