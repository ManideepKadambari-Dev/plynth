#include "CollisionRules.h"

#include <map>
#include <mutex>
#include <utility>

namespace plynth::nativecollision {

namespace {

struct RuleRegistry {
    std::mutex mutex;
    std::map<std::string, CollisionRule, std::less<>> rules;
};

// The one rule registry, made on first use so registrars in any file can use it while the program starts.
RuleRegistry& ruleRegistry()
{
    static RuleRegistry instance;
    return instance;
}

}

bool registerCollisionRule(CollisionRule rule)
{
    if (rule.kind.empty()) return false;
    RuleRegistry& registry = ruleRegistry();
    std::lock_guard<std::mutex> lock(registry.mutex);
    std::string kind = rule.kind;
    return registry.rules.emplace(std::move(kind), std::move(rule)).second;
}

CollisionRuleRegistrar::CollisionRuleRegistrar(std::vector<CollisionRule> rules)
{
    for (CollisionRule& rule : rules) registerCollisionRule(std::move(rule));
}

const CollisionRule* findCollisionRule(std::string_view kind)
{
    RuleRegistry& registry = ruleRegistry();
    std::lock_guard<std::mutex> lock(registry.mutex);
    const auto found = registry.rules.find(kind);
    return found == registry.rules.end() ? nullptr : &found->second;
}

namespace {

using Made = MadeCollision;
using Asset = AssetCollision;

// The rules of the kinds Plynth has.
const CollisionRuleRegistrar registrar({
    {"item", Made::Plan, Asset::Box, "furniture: one tight box, as the user guide says"},
    {"stair", Made::Plan, Asset::Follow, "steps to walk up; a straight asset stair gets the plan's slope instead"},
    {"level_step", Made::Plan, Asset::Follow, "steps at a door to walk up"},

    {"railing", Made::Plan, Asset::Hull, "nobody walks through a post or a panel"},
    {"guard", Made::Plan, Asset::Hull, "the same as a railing"},
    {"void_railing", Made::Plan, Asset::Hull, "the same as a railing"},

    {"cladding", Made::Plan, Asset::Follow, "a panel with the doors and windows cut out of it"},
    {"false_ceiling", Made::Plan, Asset::Follow, "boards with holes for stair wells, voids and lamps"},
    {"surround", Made::Plan, Asset::Follow, "runs round a doorway"},
    {"frame", Made::Plan, Asset::Follow, "a portal people walk through"},
    {"trim", Made::Plan, Asset::Follow, "skirting, cornices, casings and sills follow the walls and doors"},
    {"details", Made::Plan, Asset::Follow, "an asset as trim; a casing runs round a doorway"},
    {"band", Made::Plan, Asset::Hull, "short straight pieces on the outside of a wall"},
    {"slab_edge", Made::Plan, Asset::Hull, "the same as a band"},
    {"coping", Made::Plan, Asset::Hull, "lies on a parapet, one piece for each side"},
    {"overhang", Made::Plan, Asset::Follow, "a board round the edge of a floor"},
    {"half_timber", Made::Plan, Asset::Hull, "timbers on a wall; an asset fills one closed bay"},

    {"column", Made::Plan, Asset::Hull, "a post"},
    {"corner_post", Made::Plan, Asset::Hull, "a post"},
    {"beam", Made::Plan, Asset::Hull, "a straight beam over an open wall"},
    {"rafter", Made::Plan, Asset::Hull, "a straight member under the eaves"},
    {"rubble", Made::Plan, Asset::Hull, "a heap to climb over"},
    {"log_wall", Made::Plan, Asset::Hull, "an asset covers one corner of logs"},
    {"jali", Made::Plan, Asset::Hull, "a screen that closes its opening"},
    {"slat_screen", Made::Plan, Asset::Hull, "a closed screen"},
    {"curtain_wall", Made::Plan, Asset::Hull, "single mullions and panes; the plan leaves the doors open"},
    {"gate", Made::Plan, Asset::Hull, "a closed leaf"},

    {"awning", Made::Plan, Asset::Follow, "people stand under it"},
    {"canopy", Made::Plan, Asset::Follow, "people stand under it"},
    {"pergola", Made::Plan, Asset::Follow, "people walk between its posts"},
    {"bay_window", Made::Shape, Asset::Follow, "open to the room, so its floor can be walked on; the plan's solid block closed it"},
    {"dormer", Made::Shape, Asset::Follow, "open to the attic; the plan's solid block closed it"},
    {"roof_thatch", Made::Shape, Asset::Follow, "a covering with holes and corners, which one hull a face would fill"},

    {"deck", Made::Plan, Asset::Follow, "a floor outside"},
    {"foundation", Made::Plan, Asset::Follow, "a band round the building"},
    {"site", Made::Plan, Asset::Follow, "ground, paths, fences and walls"},
    {"light_well", Made::Plan, Asset::Hull, "an asset is the flat grating to walk on"},
    {"lift_shaft", Made::Plan, Asset::Follow, "doors, and a car to stand in"},
    {"shell", Made::Plan, Asset::Follow, "a dome or cone with its doors left open"},
    {"shell_floor", Made::Plan, Asset::Follow, "a floor"},

    {"ceiling_fixture", Made::Plan, Asset::Hull, "a small lamp"},
    {"light_fixture", Made::Plan, Asset::Hull, "a lamp, some of which stand on the floor"},
    {"light", Made::None, Asset::Hull, "the housing of a light strip: a centimetre or two under a step or along a wall"},
    {"decal", Made::None, Asset::Hull, "a picture on a surface"},
});

}

}
