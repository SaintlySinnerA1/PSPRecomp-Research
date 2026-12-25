#pragma once
// The pointer in the game's own menus: the row under it is the row chosen, and
// a click takes that row. mhfu_menu_mouse.cpp says how.

#include <cstdint>
#include <vector>

namespace psprecomp {
class Runtime;
class GuestMemory;
}

namespace mhfu {

// ---- The rules (mhfu_menu_mouse_rules.cpp), without the game ----

// A window of the game's as it was drawn, in the picture's 480 x 272. cursor is
// the row its bar is on, -1 for a window without one.
struct MenuWindow {
    int x{}, y{}, w{}, h{};
    int bar_x{}, bar_y{}, bar_w{}, bar_h{};   // the bar on row 0
    int step{};                               // from row to row
    int rows{};
    int cursor{-1};
    bool grey{};   // its bar is grey: another menu is open over it
    bool holds(float px, float py) const;
    bool same_place(const MenuWindow &o) const { return x == o.x && y == o.y && w == o.w && h == o.h; }
};
// The row at a place, or -1.
int menu_row_at(const MenuWindow &list, float px, float py);
// The page arrow at a place in a list's title: -1 left, 1 right, 0 none. They
// are at the title's two ends in a narrow list, and round the "1/7" near the
// right end in a wide one (the shops').
int menu_arrow_at(const MenuWindow &list, float px, float py);
// The shops' "How many" (lobby_task): what a click there presses. Its number has
// an arrow above and one below; the rest of the window takes the number.
enum class QuantityPart { None, More, Fewer, Take };
QuantityPart quantity_part_at(float px, float py);
// The menu a frame's slabs make: `rows` of one size in a column, evenly apart.
bool menu_of_slabs(const std::vector<MenuWindow> &slabs, int cursor, int rows, MenuWindow &menu);

// Takes the game's cursor to a row by presses, one a frame of the game, each
// after the one before has shown, and then confirms if it was a click. A click
// under way is kept: only another click takes its place.
class RowWalk {
public:
    enum class Press { None, Up, Down, Confirm };
    void start(int row, bool confirm);
    void stop() { active_ = false; }
    bool active() const { return active_; }
    bool confirming() const { return active_ && confirm_; }
    int row() const { return row_; }
    // The last walk went off the end: the list has this many rows, fewer than drawn. 0: it did not.
    int rows_found() const { return rows_found_; }
    // The last walk's presses did nothing.
    bool refused() const { return refused_; }
    // And it was Down on the first row: so it is with a list of one row, too.
    bool refused_first() const { return refused_ && down_ && before_ == 0; }
    Press next(int cursor);
private:
    static constexpr int kPatience = 5;   // frames for a press to show
    int row_{}, before_{}, waited_{}, rows_found_{};
    bool confirm_{}, active_{}, pressed_{}, down_{}, refused_{};
};

// Whether a drawn list still takes presses. A shop's list stays on the screen
// while the shop asks how many, and Down then changes the number. What the game
// is asking is told by who reads the pad that frame (the reader): once a list
// has moved under one reader, another one means it is waiting behind a question.
class ListSense {
public:
    void drawn(const MenuWindow &list, std::uint32_t reader, std::uint64_t frame);
    // A press did not move it. `first`: Down on its first row, so it may only
    // have that one; a click there is taken all the same.
    void refused(const MenuWindow &list, std::uint32_t reader, bool first = false);
    void taken(const MenuWindow &list, std::uint32_t reader);     // about to confirm on it
    bool listens(const MenuWindow &list, std::uint32_t reader) const;
    void has_rows(const MenuWindow &list, int rows);   // on the page it shows
    bool has_row(const MenuWindow &list, int row) const;
    void page_turned() { for (Known &k : known_) k.rows = 0; }
private:
    struct Known {
        MenuWindow list;
        std::uint64_t seen{};
        std::uint32_t reader{};
        bool sure{};   // it has moved or been chosen from since it opened
        int rows{};    // fewer than drawn, 0 unknown
        std::vector<std::uint32_t> good, bad;
        void moves(std::uint32_t r);
    };
    std::vector<Known> known_;
    Known *find(const MenuWindow &list);
};

// ---- In the game ----
void install_menu_mouse(psprecomp::Runtime &rt);
void menu_mouse_overlay_loaded(psprecomp::GuestMemory &memory);
// The pointer at x, y of the picture (480 x 272). False: no menu this knows is there.
bool menu_mouse_pointer(psprecomp::GuestMemory &memory, float x, float y, bool click);
// A button for the game's next reading of the pad, pressed for that one frame.
void menu_mouse_press(std::uint32_t buttons);
// A list is drawn with its bar, but waits behind a question.
bool menu_mouse_list_waits();
// Such a press is on its way or has only just gone in.
bool menu_mouse_choosing();
// Counts the game's readings of the pad: one a frame of the game.
std::uint64_t menu_mouse_frame();

}  // namespace mhfu
