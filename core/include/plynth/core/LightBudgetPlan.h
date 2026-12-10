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

// Works out the plan. A light without a choice of its own casts shadows when the budget's default says so; when a
// room then holds more of them than shadowLightsPerRoom, light markers keep theirs first, then the strongest
// (watts), then by id, and the rest lose them. A light with its own shadow choice of yes still counts against its
// room's limit. A light without its own range gets the distance to the far corner of its room when the budget fits
// ranges and the light is in a room, never below kMinFittedRange; a light outside every room keeps the engine's
// range. An off budget gives an empty plan.
LightBudgetPlan planLightBudget(const GameplayData& data, const LightBudget& budget);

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
