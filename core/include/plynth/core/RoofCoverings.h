#pragma once

#include "BuildParts.h"
#include "Plan.h"
#include "Roofs.h"
#include "Status.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Roof coverings (issue 143, plan 0.4.3; RoofSettings::covering, "covering" in plan.json, written only when set). A
// covering replaces the plain covering and fascia a roof type builds; the underside stays. Coverings are registry
// entries (RoofCoveringType): one file each in core/src/roofs/coverings/ with a RoofCoveringTypeRegistrar at namespace
// scope. Built in: "thatch". It works on every roof type.
//
// floorRoofs (Roofs.h) calls applyRoofCovering on the faces of each section after the type's build (and after
// applyEaveLift) and before the faces are tidied, and sets RoofBuild::covering to the covering's type. The part maker
// "roof_coverings" (order 51, kind "roof_thatch", group "surfaces") builds each covering's parts from the faces.
// The cone roof (core/src/roofs/types/ConeRoof.cpp, sort key 86) needs no header of its own.

// One kind of roof covering.
class RoofCoveringType {
public:
    virtual ~RoofCoveringType() = default;

    // Stable lower case id stored in plan.json, for example "thatch".
    virtual std::string_view id() const = 0;
    // Short name for the app, for example "Thatch".
    virtual std::string_view name() const = 0;
    // Coverings are listed by this key, then by id.
    virtual int sortKey() const = 0;
    // The roof faces left once this covering takes over: the type's faces less the ones it replaces.
    virtual std::vector<RoofFace> covering(const RoofInput& input, const std::vector<RoofFace>& faces) const = 0;
    // The parts of the covering over a section's faces (as the type built them), named from object.
    virtual std::vector<BuildPart> parts(const RoofInput& input, const std::vector<RoofFace>& faces,
                                         const std::string& object) const = 0;
};

// Adds a covering. False, and it is dropped, when its id is taken or not a well formed lower case name.
bool registerRoofCoveringType(std::unique_ptr<RoofCoveringType> type);

// Registers a covering while the program starts.
struct RoofCoveringTypeRegistrar {
    explicit RoofCoveringTypeRegistrar(std::unique_ptr<RoofCoveringType> type);
};

// The covering with this id. Null when there is none.
const RoofCoveringType* findRoofCoveringType(std::string_view id);

// Every registered covering, sorted by sortKey and then id.
std::vector<const RoofCoveringType*> allRoofCoveringTypes();

// Checks the values of a covering as plain sentences, with where starting at path (empty: no where). These are the
// rules of plan.json.
Status checkRoofCoveringValues(const RoofCovering& covering, const std::string& path);

// The faces of a section once its covering (input.settings.covering) takes over. Unchanged when it has none.
std::vector<RoofFace> applyRoofCovering(const RoofInput& input, std::vector<RoofFace> faces);

}
