// The Living World's life between visits (mods/living_world/mhfu_ecology.hpp), without the
// game. Areas 92..100 are day, 101..109 the same places at night.

#include "../../../tests/host_check.hpp"
#include "mhfu_ecology.hpp"

#include <algorithm>

using namespace mhfu;
using namespace mhfu::ecology;

namespace {

constexpr int kGiadrome = 77, kPopo = 70;

struct Run {
    Ecology eco;
    std::vector<Region> regions;
    int next_id = 1;
    std::vector<std::string> loud, quiet;
    Run() {
        regions = {Region{"north", "North"}, Region{"south", "South"}};
        for (const int area : {93, 96, 97, 100}) {
            const float at[3] = {1000.0f * static_cast<float>(area), 0.0f, 5.0f};
            ecology_learn(eco, kGiadrome, area, at);
        }
    }
    Individual &add(int region, int hp, int max_hp, int area, int kind = kGiadrome) {
        Individual i;
        i.id = next_id++;
        i.kind = kind;
        i.hp = hp;
        i.max_hp = max_hp;
        i.area = area;
        i.pos[0] = 1000.0f * static_cast<float>(area);
        i.alive = hp > 0;
        if (!i.alive) i.died = eco.time;
        regions[static_cast<std::size_t>(region)].roster.push_back(i);
        return regions[static_cast<std::size_t>(region)].roster.back();
    }
    void pass(int seconds, EcologyView view = {}) {
        ecology_pass(eco, regions, next_id, seconds, view, [](int a, int b) { return (a >= 101) == (b >= 101); },
                     [](int kind) { return kind == kPopo ? std::string("Popo") : "kind " + std::to_string(kind); },
                     [this](const std::string &text, bool is_loud) { (is_loud ? loud : quiet).push_back(text); });
    }
    std::string state() const {
        std::string s = std::to_string(eco.time) + " " + std::to_string(eco.dice);
        for (const Region &r : regions) {
            for (const Individual &i : r.roster)
                s += " m" + std::to_string(i.id) + ":" + std::to_string(i.hp) + "@" + std::to_string(i.area) + "," + std::to_string(i.next_move);
            for (const auto &[key, herd] : r.population) s += " h" + std::to_string(key.first) + ":" + std::to_string(herd.count) + "," + std::to_string(herd.since);
        }
        return s;
    }
};

void healing() {
    Run run;
    run.add(1, 100, 240, 97);
    run.regions[1].left_at = 0;
    run.pass(kRest - 10);
    check(run.regions[1].roster[0].hp == 100, "healed before the hunter was gone long enough");
    run.pass(610);
    check(run.regions[1].roster[0].hp == 100 + 11 * 12, "ten minutes and the first one: 5% of 240 each");
    run.pass(3600);
    check(run.regions[1].roster[0].hp == 240, "heals to full and no further");
}

void in_view_is_the_games() {
    Run run;
    run.add(0, 100, 240, 97);
    run.regions[0].population[{97, kPopo}] = {2, 5, 0};
    run.regions[0].population[{96, kPopo}] = {2, 5, 0};
    run.pass(3000, {0, 97, {run.regions[0].roster[0].id}});
    const Individual &i = run.regions[0].roster[0];
    check(i.hp == 100 && i.area == 97, "a large monster of the hunter's region was changed");
    check(run.regions[0].population[{97, kPopo}].count == 2, "the herd in the hunter's area was changed");
    check(run.regions[0].population[{96, kPopo}].count == 5, "a herd in the next area did not grow back");
    run.pass(kGrowEvery - 10, {0, 96});
    check(run.regions[0].population[{97, kPopo}].count == 2, "grew at once when he left: the wait starts then");
}

// One of the hunter's region that this quest did not bring lives on by itself, but
// takes nothing from the herd he is looking at.
void unseen_in_view() {
    Run run;
    run.add(0, 100, 240, 97);
    run.regions[0].population[{97, kPopo}] = {4, 5, 0};
    run.regions[0].population[{96, kPopo}] = {4, 5, 0};
    run.pass(3000, {0, 97, {99}});
    check(run.regions[0].roster[0].hp == 240, "one the game does not have did not heal");
    check(run.regions[0].population[{97, kPopo}].count == 4, "one the game does not have ate in the hunter's sight");
}

void moving() {
    Run run;
    run.add(1, 240, 240, 97);
    std::set<int> seen;
    for (int k = 0; k < 600; ++k) {
        run.pass(60);
        const Individual &i = run.regions[1].roster[0];
        seen.insert(i.area);
        check(i.pos[0] == 1000.0f * static_cast<float>(i.area), "area and place do not belong together");
    }
    check(seen == std::set<int>({93, 96, 97, 100}), "visits every place its kind has stood in, and no other");
    Run night;
    night.add(1, 240, 240, 106);
    night.pass(7200);
    check(night.regions[1].roster[0].area == 106, "crossed from night to day");
    Run stranger;
    stranger.add(1, 240, 240, 95, 12);
    stranger.pass(7200);
    check(stranger.regions[1].roster[0].area == 95, "went where its kind has never been seen");
}

void herds() {
    Run run;
    run.regions[1].population[{99, kPopo}] = {3, 5, 0};
    run.pass(kGrowEvery - 10);
    check(run.regions[1].population[{99, kPopo}].count == 3, "grew too early");
    run.pass(10);
    check(run.regions[1].population[{99, kPopo}].count == 4, "did not grow");
    run.pass(36000);
    check(run.regions[1].population[{99, kPopo}].count == 5, "grew past what the game puts there");
    run.regions[1].population[{99, kPopo}] = {0, 5, run.eco.time};
    run.pass(kReturnAfter - 10);
    check(run.regions[1].population[{99, kPopo}].count == 0 && run.loud.empty(), "an emptied area filled too early");
    run.pass(10);
    check(run.regions[1].population[{99, kPopo}].count == 1 && run.loud.size() == 1, "nobody came back, or without a word");
}

void feeding() {
    Run run;
    run.eco.spots.clear();  // stays where it is
    run.add(1, 240, 240, 97);
    run.regions[1].population[{97, kPopo}] = {4, 4, 0};
    int least = 4;
    for (int k = 0; k < 1000; ++k) {
        run.pass(60);
        least = std::min(least, run.regions[1].population[{97, kPopo}].count);
        check(least >= 1, "hunted a herd out");
    }
    check(least < 4, "never fed");
}

// A kind that lives on two maps keeps to its own (the Khezu's: the Snowy Mountains and the Swamp).
void other_maps() {
    Run run;
    Region swamp{"swamp", "Swamp"};
    swamp.map = 3;
    run.regions.push_back(swamp);
    for (const int area : {154, 156}) {
        const float at[3] = {1000.0f * static_cast<float>(area), 0.0f, 5.0f};
        ecology_learn(run.eco, kGiadrome, area, at);
    }
    run.add(2, 240, 240, 154);
    run.add(0, 0, 240, 97);
    std::set<int> seen;
    for (int k = 0; k < 600; ++k) {
        run.pass(60);
        seen.insert(run.regions[2].roster[0].area);
        check(run.regions[0].roster[0].area <= 100, "one of the first map's turned up on another");
    }
    check(seen == std::set<int>({154, 156}), "left its map, or never went to the other place on it");
    check(run.regions[0].roster[0].alive, "no newcomer on the first map");
}

void words() {
    Run run;
    Region swamp{"swamp", "Swamp"};
    swamp.map = 3;
    run.regions.push_back(swamp);
    const auto told = [&] { return ecology_words(run.eco, run.regions, [](int kind) { return std::to_string(kind); }); };
    run.add(0, 240, 240, 97);
    check(told().empty(), "nothing to say of one that is well");
    run.add(2, 100, 240, 154);
    check(told().size() == 1u && told()[0].what == WildWord::What::Hurt && told()[0].map == 3, "hurt");
    run.regions[0].roster[0].alive = false;
    run.regions[0].roster[0].died = run.eco.time = 500;
    check(told().size() == 2u && told()[0].what == WildWord::What::Gone && told()[0].map == 0, "gone, and that is newer");
    run.add(0, 240, 240, 97);
    check(told().size() == 1u, "not gone while another of its kind lives there");
    run.regions[0].roster.pop_back();
    run.add(1, 240, 240, 97);
    check(told().size() == 1u && told()[0].map == 3, "nor while one lives in another region of that map");
    run.regions[1].roster.clear();
    run.regions[2].roster[0].shared = true;
    check(told().size() == 1u && told()[0].map == 0, "nothing of one the hunters were at");
    run.regions[2].roster.clear();
    run.pass(kNewcomerAfter + 20);
    check(told().size() == 1u && told()[0].what == WildWord::What::Came, "another has come");
    run.pass(kNewcomerAfter);
    check(told().empty(), "that is old news");
}

void newcomer() {
    Run run;
    run.add(0, 0, 240, 97);
    run.pass(kNewcomerAfter - 10, {0, 96});
    check(run.regions[0].roster.size() == 1 && !run.regions[0].roster[0].alive, "came too early");
    run.pass(20, {0, 96});
    check(run.regions[0].roster.size() == 1, "one in, one record out");
    const Individual &i = run.regions[0].roster[0];
    check(i.alive && i.id == 2 && i.hp == 240 && i.area != 96, "a new animal, whole, not in front of the hunter");
    check(run.loud.size() == 1 && run.loud[0].find("#1 died") != std::string::npos, "the journal says who it follows");
    run.pass(36000, {0, 96});
    check(run.regions[0].roster.size() == 1, "a second newcomer");
    Run nowhere;
    nowhere.add(1, 0, 240, 97, 12);
    nowhere.pass(36000);
    check(!nowhere.regions[1].roster[0].alive, "came although nobody knows a place for its kind");
}

void fighting() {
    Run run;
    run.add(1, 240, 240, 97);
    run.add(1, 150, 240, 97);
    run.pass(170);  // before either moves on by itself
    check(run.regions[1].roster[0].hp < 240 && run.regions[1].roster[1].hp < 150, "two in one area did not fight");
    for (int k = 0; k < 2000; ++k) {
        run.pass(60);
        for (const Individual &i : run.regions[1].roster) check(i.alive && i.hp >= 240 * (kFleePercent - kFightPercent) / 100, "fought on past enough");
    }
    Run cornered;
    cornered.eco.spots.clear();
    cornered.add(1, 240, 240, 97);
    cornered.add(1, 240, 240, 97);
    cornered.pass(36000);
    for (const Individual &i : cornered.regions[1].roster) check(i.hp == 240, "with nowhere to go they keep apart");
}

void steps_do_not_matter() {
    const auto make = [] {
        Run run;
        run.add(0, 90, 240, 97);
        run.add(1, 120, 240, 97);
        run.add(1, 240, 240, 93);
        run.add(1, 0, 300, 93, 5);
        run.regions[1].population[{97, kPopo}] = {2, 5, 0};
        return run;
    };
    Run once = make(), often = make();
    once.pass(20011);
    for (int k = 0; k < 20011; ++k) often.pass(1);
    check(once.state() == often.state(), "the same time in one step and in many gave two worlds");
}

void learning() {
    Ecology eco;
    const float a[3] = {0, 0, 0}, b[3] = {100, 0, 0}, c[3] = {3000, 0, 0}, d[3] = {6000, 0, 0}, e[3] = {9000, 0, 0};
    for (const float *p : {a, b, c, d, e}) ecology_learn(eco, kGiadrome, 97, p);
    check(eco.spots.size() == 3, "three places an area, apart from each other");
    ecology_learn(eco, kGiadrome, 96, a);
    ecology_learn(eco, 12, 97, a);
    check(eco.spots.size() == 5, "each kind and area has its own");
}

}  // namespace

int main() {
    healing();
    in_view_is_the_games();
    unseen_in_view();
    moving();
    herds();
    feeding();
    other_maps();
    words();
    newcomer();
    fighting();
    steps_do_not_matter();
    learning();
    std::puts("ecology: all checks passed");
    return 0;
}
