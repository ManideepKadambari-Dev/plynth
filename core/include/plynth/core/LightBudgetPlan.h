#pragma once

#include "BudgetChoices.h"
#include "GameplayData.h"

#include <optional>
#include <string>
#include <vector>

namespace plynth {

// Issue 252. What the light budget makes of each light of a building, worked out from the gameplay data (the
// lights with the rooms that hold them). A light is one plan id: a marker, a light strip, a fixture set or a lamp
// item, with all its pieces. It takes the room of its first piece and the widest range of its pieces.
struct PlannedLight {
    Id id;
    std::optional<Id> room;
    LightRole role = LightRole::Main; // its own choice, else defaultLightRole
    bool real = true;                 // an Unreal Engine send makes a real light; false: glow only (issue 295)
    bool shadow = false;              // casts shadows in the export
    std::optional<double> range;      // metres; empty: the engine keeps its own range
    bool fitted = false;              // the range was fitted to the room, not chosen
    bool lostShadow = false;          // wanted shadows but the room already held its limit

    bool operator==(const PlannedLight&) const = default;
};

struct LightBudgetPlan {
    bool enabled = false;
    std::vector<PlannedLight> lights; // sorted by id; empty when the budget is off

    // The planned light of an id, or null.
    const PlannedLight* find(const Id& id) const;
    int shadowLights() const;
    int lostShadows() const;
    int fittedRanges() const;

    bool operator==(const LightBudgetPlan&) const = default;
};

// Issues 281 and 295: the rules of an Unreal Engine send, from the link's options (ExportGroups.h). unreal false is
// every other export, which the roles do not change.
struct LightRules {
    bool unreal = false;
    int shadowsPerRoom = 1;   // ExportGroups.h kDefaultShadowsPerRoom
    bool allShadows = false;  // every real light casts shadows with no limit, as before 0.6.1

    bool operator==(const LightRules&) const = default;
};

// A light below this many lumens casts no shadow unless its own choice says so: it gives too little light to show one.
inline constexpr double kMinShadowLumens = 100.0;

// The role a light has when it has no choice of its own: the role its plan marker names, else accent for a light strip,
// main for a ceiling marker and the downlights of a fixture set, task for wall and standing markers and the lights of
// lamp items.
LightRole defaultLightRole(const GameplayLight& light);

// Works out the plan. A light without a choice of its own casts shadows when the budget's default says so; when a
// room then holds more of them than shadowLightsPerRoom, main lights keep theirs first, then light markers, then the
// strongest (watts), then by id, and the rest lose them. A light with its own shadow choice of yes still counts
// against its room's limit. A light without its own range gets the distance to the far corner of its room when the
// budget fits ranges and the light is in a room, never below kMinFittedRange; a light outside every room keeps the
// engine's range. An off budget gives an empty plan.
//
// With rules.unreal the plan is never empty and also holds each light's role and whether it is real: a glow only
// light casts no shadow and takes no room's place. When the project budget is off the link's rules decide the
// shadows: with allShadows every real light casts them; otherwise in each room only the real main and task lights of
// at least kMinShadowLumens may, main lights first, at most shadowsPerRoom of them, and outside the rooms only main
// lights do. A light's own shadow choice always wins.
LightBudgetPlan planLightBudget(const GameplayData& data, const LightBudget& budget, const LightRules& rules = {});

// The plan in the export job's "light_budget": {"lights": {"<id>": {"shadow": bool, "range": metres}}}, the range
// left out when empty. Null for an empty plan.
Json lightBudgetPlanToJob(const LightBudgetPlan& plan);

// What the export report says about it: how many lights the budget handled, how many cast shadows, how many got a
// fitted range, and the lights that lost their shadows with their rooms.
struct LostShadow {
    Id light;
    std::optional<Id> room;

    bool operator==(const LostShadow&) const = default;
};

struct LightBudgetOutcome {
    bool enabled = false;
    int lights = 0;
    int shadowLights = 0;
    int fittedRanges = 0;
    std::vector<LostShadow> lost;

    bool operator==(const LightBudgetOutcome&) const = default;
};

LightBudgetOutcome lightBudgetOutcome(const LightBudgetPlan& plan);

// The outcome as the report's "light_budget": null when the budget was off.
Json lightBudgetOutcomeToJson(const LightBudgetOutcome& outcome);

// Reads it back. Null gives the off outcome; anything else wrong sets status to BadFile.
LightBudgetOutcome lightBudgetOutcomeFromJson(const Json& json, Status& status);

}
