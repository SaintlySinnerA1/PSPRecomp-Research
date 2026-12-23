// What the hunters know of the monsters' moves. See mhfu_moves.hpp.

#include "mhfu_moves.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <sstream>

namespace mhfu {
namespace {

constexpr float kTurn = 2.0f * std::numbers::pi_v<float>;
constexpr float kWay = kTurn / static_cast<float>(kMoveWays);
constexpr const char *kMagic = "mhfu-moves 1";

// Each cell a round thing at that place touches.
template <typename Do>
void cells(float angle, float away, float r, Do &&go) {
    const float wide = away <= r ? kTurn : std::asin(std::min(1.0f, r / away));
    for (std::size_t band = 0; band + 1 < kMoveBands.size(); ++band) {
        if (away + r < kMoveBands[band] || away - r >= kMoveBands[band + 1]) continue;
        for (int way = 0; way < kMoveWays; ++way)
            if (std::fabs(std::remainder(angle - static_cast<float>(way) * kWay, kTurn)) <= wide + kWay * 0.5f) go(static_cast<int>(band) * kMoveWays + way);
    }
}

}  // namespace

const Move *MoveBook::find(int kind, int motion) const {
    const auto at = moves.find({kind, motion});
    return at == moves.end() ? nullptr : &at->second;
}

bool MoveBook::knows(int kind) const {
    const auto at = moves.lower_bound({kind, 0});
    return at != moves.end() && at->first.first == kind;
}

float MoveBook::struck(int kind, int motion, int after, int lead, int into, float pace) {
    Move &m = moves[{kind, motion}];
    into = std::max(into, 1);
    ++m.seen;
    lead = std::max(1, static_cast<int>(std::lround(static_cast<float>(lead) / pace)));
    if (m.after != after || m.most == 0) m.least = m.most = lead;
    m.least = std::min(m.least, lead);
    m.most = std::max(m.most, lead);
    m.after = after;
    changed = true;
    if (m.hits == 0) {
        m.hits = std::max(1, static_cast<int>(std::lround(static_cast<float>(into) / pace)));
        return pace;
    }
    if (m.hits < 20) return pace;   // too short to tell a pace by
    const float ratio = static_cast<float>(into) / static_cast<float>(m.hits);
    if (ratio < 0.6f || ratio > 1.7f) return pace;   // another move of the same number
    if (ratio <= 1.05f) return ratio > 0.95f ? 1.0f : ratio;
    // Slower than ever seen: what is written was its quick form.
    for (std::uint8_t &w : m.when) if (w != 0u) w = static_cast<std::uint8_t>(std::min(255.0f, static_cast<float>(w) * ratio));
    m.over = static_cast<int>(static_cast<float>(m.over) * ratio);
    m.hits = into;
    return 1.0f;
}

void MoveBook::reaches(int kind, int motion, float angle, float away, float r, int vblank) {
    Move &m = moves[{kind, motion}];
    m.over = std::max(m.over, vblank);
    const auto now = static_cast<std::uint8_t>(std::clamp(vblank / 2 + 1, 1, 255));
    cells(angle, away, r, [&](int c) {
        std::uint8_t &w = m.when[static_cast<std::size_t>(c)];
        if (w == 0u || now < w) { w = now; changed = true; }
    });
}

int move_told(const Move &move, int before) {
    return before == move.after && move.seen >= 2 && move.least >= 12 && move.most - move.least <= 8 ? move.least : 0;
}

int move_comes(const Move &move, float angle, float away, float margin) {
    int first = 0;
    cells(angle, away, margin, [&](int c) {
        const int w = move.when[static_cast<std::size_t>(c)];
        if (w != 0 && (first == 0 || w < first)) first = w;
    });
    return first == 0 ? -1 : (first - 1) * 2;
}

std::string moves_write(const MoveBook &book) {
    std::ostringstream out;
    out << kMagic << '\n';
    for (const auto &[key, m] : book.moves) {
        if (m.hits == 0) continue;
        out << key.first << ' ' << key.second << ' ' << m.hits << ' ' << m.over << ' ' << m.after << ' ' << m.seen << ' ' << m.least << ' ' << m.most << ' ';
        for (const std::uint8_t w : m.when) out << "0123456789abcdef"[w >> 4] << "0123456789abcdef"[w & 15];
        out << '\n';
    }
    return out.str();
}

bool moves_read(const std::string &text, MoveBook &book) {
    std::istringstream file(text);
    std::string line;
    if (!std::getline(file, line) || line.rfind(kMagic, 0) != 0) return false;
    const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    bool any = false;
    while (std::getline(file, line)) {
        std::istringstream in(line);
        int kind = 0, motion = 0;
        Move m;
        std::string when;
        if (!(in >> kind >> motion >> m.hits >> m.over >> m.after >> m.seen >> m.least >> m.most >> when) || m.hits <= 0 || when.size() != m.when.size() * 2) continue;
        bool good = true;
        for (std::size_t c = 0; c < m.when.size(); ++c) {
            const int hi = digit(when[c * 2]), lo = digit(when[c * 2 + 1]);
            good = good && hi >= 0 && lo >= 0;
            m.when[c] = static_cast<std::uint8_t>(std::max(0, hi) * 16 + std::max(0, lo));
        }
        if (!good) continue;
        book.moves[{kind, motion}] = m;
        any = true;
    }
    return any;
}

}  // namespace mhfu
