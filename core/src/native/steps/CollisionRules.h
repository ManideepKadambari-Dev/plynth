#pragma once

#include <string>
#include <string_view>
#include <vector>

// What each kind of building part gets for collision. A rule is a registry entry: a new kind adds its own with a
// CollisionRuleRegistrar in any file here, and a kind with no rule is treated as MadeCollision::Plan and
// AssetCollision::Follow, which never close an opening.
namespace plynth::nativecollision {

// The collision of a part Plynth builds itself.
enum class MadeCollision {
    Plan,  // the pieces and hulls its maker gives, else the part's own shape cut into convex pieces
    Shape, // the part's own shape even when its maker gives something coarser
    None,  // nothing: the part is paint, or too thin to feel
};

// The collision of a library asset placed as the part, when the asset brings no shapes of its own.
enum class AssetCollision {
    Box,    // one tight box
    Hull,   // one convex hull for each mesh: a slim piece with nothing to walk through
    Follow, // many convex shapes that follow the mesh, so the gaps in it stay open
};

struct CollisionRule {
    std::string kind; // plynth_kind
    MadeCollision made = MadeCollision::Plan;
    AssetCollision asset = AssetCollision::Follow;
    std::string why;
};

// Adds a rule. False, and it is dropped, when the kind is empty or has a rule already.
bool registerCollisionRule(CollisionRule rule);

// Registers rules while the program starts.
struct CollisionRuleRegistrar {
    explicit CollisionRuleRegistrar(std::vector<CollisionRule> rules);
};

// The rule of a kind, or null.
const CollisionRule* findCollisionRule(std::string_view kind);

}
