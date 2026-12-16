#pragma once

#include "Plan.h"
#include "Status.h"

#include <nlohmann/json.hpp>

#include <span>
#include <string_view>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

inline constexpr std::string_view kClipFormat = "plynth-clip";
inline constexpr int kClipVersion = 1;
// How far Paste on the floor a clip came from, and Duplicate, move the copies: metres along x and along y.
inline constexpr double kPasteOffset = 0.5;

// Copied plan objects (issue 306). plan holds one floor with the copied objects and, in its site, the copied site
// objects, and passes checkPlan. anchors are ids in plan that were not copied but that copied objects need (the wall
// of a copied opening, slat screen, awning, bay window or wall item; the stair of a step light strip; the deck under a
// railing): paste never adds them and puts the objects that need them on the object with the same id on the target
// floor, or leaves those objects out. fromFloor is the floor they were copied from.
struct PlanClip {
    Plan plan;
    std::vector<Id> anchors;
    Id fromFloor;

    bool operator==(const PlanClip&) const = default;
};

struct ClipBuild {
    Status status; // InvalidValue for an empty list or ids on two floors (site objects go with any), NotFound for an id that is no plan object
    PlanClip clip;
};

// Copies the named objects into a clip with what they need: a wall brings its two points, a room its walls and their
// points. An item's room and the item it stands on, and a light's room, are dropped when not copied. Never changes
// the plan.
ClipBuild copyObjects(const Plan& plan, std::span<const Id> ids);

// The file form, schema/clip.schema.json: {"format": "plynth-clip", "version": 1, "from_floor", "anchors": [ids],
// "plan": the plan.json form}. The app puts it on the clipboard as text; the CLI writes and reads it as a file.
Json clipToJson(const PlanClip& clip);

struct ClipRead {
    Status status; // BadFile when it is not a clip, UnsupportedVersion for a newer clip or plan format
    PlanClip clip; // an older plan format is migrated as plan.json is
};

ClipRead clipFromJson(const Json& json);

}
