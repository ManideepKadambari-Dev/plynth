#pragma once

#include "BuildGeometry.h"
#include "Plan.h"
#include "Roofs.h"
#include "Status.h"

#include <string>
#include <vector>

namespace plynth {

// Upturned eaves (issue 142, plan 0.4.3; RoofSettings::eaveLift and eaveCurve, "eave_lift" and "eave_curve" in
// plan.json, written only when eave_lift is not 0). The eaves rise toward the corners by eaveLift metres over
// eaveCurve of each eave edge, fading up the slope. Only types whose usesEaveLift is true are lifted (gable, hip and
// dutch_gable). floorRoofs (Roofs.h) calls applyEaveLift on the faces of each section after the type's build and
// before applyRoofCovering.

inline constexpr double kMaxEaveLift = 1.5;    // metres
inline constexpr double kMinEaveCurve = 0.1;   // share of an eave edge
inline constexpr double kMaxEaveCurve = 0.5;

// Checks the eave lift and curve of roof settings as plain sentences, with where starting at path (empty: no where).
// These are the rules of plan.json.
Status checkEaveLift(const RoofSettings& settings, const std::string& path);

// The faces of a section with its eaves lifted. Unchanged when the lift is 0 or the type does not use it.
std::vector<RoofFace> applyEaveLift(const RoofInput& input, std::vector<RoofFace> faces);

}
