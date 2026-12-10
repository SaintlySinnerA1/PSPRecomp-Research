#pragma once
// Animation retargeting between two skeletons (mod_retarget.cpp).

#include "mod_assets.hpp"

#include <stdexcept>
#include <string>
#include <vector>

namespace vcs::mod {

struct RetargetPair {
    int target{-1};  // node in the target model
    int source{-1};  // node in the source model
};

// A source node with no counterpart in the target (a weapon hard point such
// as Dragon Age's Prop01) carried over as a new target node under one of
// the target's joints, animated so it keeps the source's grip and aim.
struct RetargetProp {
    int source{-1};         // node in the source model
    int target_parent{-1};  // node in the target model it hangs from
};

struct RetargetOptions {
    std::vector<RetargetPair> pairs;
    std::vector<RetargetProp> props;
    // Indices into pairs: the root (moves the model; default the first), and
    // the joints that say which way is up (root -> up) and left (right ->
    // left) in both rest poses.
    int root{-1}, up{-1}, left{-1}, right{-1};
    float fps{30.0f};
    std::string filter;   // only source animations whose name contains this
    std::string prefix;   // put in front of the new animations' names
    bool in_place{false}; // keep the root over its rest spot (no travel)
};

// Adds to `target` a copy of each of the source's animations, made for the
// target's skeleton (and any props as new nodes, named as in the source).
// Returns how many animations were added.
int retarget_animations(Model &target, const Model &source, const RetargetOptions &options);

} // namespace vcs::mod
