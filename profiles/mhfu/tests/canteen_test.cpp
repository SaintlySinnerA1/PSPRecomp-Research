// Who the wall between the Guild Hall and its dining room hides (mhfu_canteen_wall.hpp).
#include "mhfu_canteen_wall.hpp"

#include <cstdio>

int main() {
    int bad = 0;
    const auto expect = [&bad](bool want, float ex, float ey, float ez, float x, float y, float z, const char *what) {
        const float eye[3] = {ex, ey, ez};
        if (mhfu::canteen_wall_hides(eye, x, y, z) != want) { std::printf("wrong: %s\n", what); ++bad; }
    };
    expect(false, 4332, 300, 7000, 4332, 4, 5300, "through the doorway");
    expect(true, 4332, 300, 7000, 5900, 4, 5900, "behind the plaster east of the windows");
    expect(false, 5190, 200, 6500, 5190, 4, 5700, "through the windows");
    expect(true, 4750, 300, 7000, 4750, 4, 5700, "behind the plaster between the door and the windows");
    expect(false, 5190, 330, 7000, 5480, 4, 7190, "in the same room");
    expect(false, 4332, 300, 5000, 4332, 4, 6200, "from the hall, just inside the doorway");
    expect(true, 4332, 300, 5600, 5800, 4, 6920, "from the hall, by the hearth");
    expect(false, 5346, 299, 7594, 5250, 4, 6100, "within reach of the wall on this side");
    expect(false, 5346, 299, 7594, 5250, 4, 5950, "standing in it");
    expect(false, 9000, -500, 9000, 9300, -704, 5000, "in the village");
    // Whoever stands in a clear line through an opening is never hidden.
    int seen = 0;
    for (float ex = 3900; ex < 6000; ex += 150) for (float ez = 6150; ez < 7600; ez += 150)
        for (float x = 3900; x < 6000; x += 150) for (float z = 4500; z < 5900; z += 150) for (float up = 20; up < 200; up += 60) {
            const float t = (mhfu::kCanteenFrom - ez) / (z - ez), at = ex + (x - ex) * t, high = 300 + (4 + up - 300) * t;
            bool open = at > mhfu::kDoor0 && at < mhfu::kDoor1 && high < mhfu::kLintel;
            for (const mhfu::Opening &w : mhfu::kWindows) open = open || (at > w.a && at < w.b && high > mhfu::kSill && high < mhfu::kLintel);
            if (open) { ++seen; expect(false, ex, 300, ez, x, 4, z, "a clear line"); }
        }
    std::printf("%d clear lines, %d wrong\n", seen, bad);
    return bad == 0 && seen > 1000 ? 0 : 1;
}
