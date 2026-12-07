#pragma once

#include "BuildGeometry.h"
#include "Plan.h"
#include "Roofs.h"
#include "Status.h"

#include <string>
#include <vector>

namespace plynth {

// Exposed rafters (issue 137, plan 0.4.3; RoofSettings::rafters, "rafters" in plan.json, written only when set).
// Rafter ends seen under a roof's overhang: perpendicular to each eave edge at spacing, from the outer wall face out
// to the eave plus tail, under the underside and tilted with the pitch, stopping clear of hip lines. Beams in open
// ceilings wait for vaulted ceilings.
//
// The part maker "exposed_rafters" (order 52, kind "rafter", group "structure") builds them. The part asset host
// "rafters" has the role rafter (fit Box per rafter, tilted by PartAssetTarget::rotationX) and answers on the id
// "roof", on RoofSection ids and on Canopy ids.

// Checks the values of exposed rafters as plain sentences, with where starting at path (empty: no where). These are
// the rules of plan.json.
Status checkExposedRaftersValues(const ExposedRafters& rafters, const std::string& path);

// One rafter in world coordinates: the middle of its top edge at the wall face (foot) and at its outer end (tip).
struct RafterPlace {
    Vec3 foot;
    Vec3 tip;

    bool operator==(const RafterPlace&) const = default;
};

// Where the rafters of one section go, from its input and finished faces. Empty when it has no rafters.
std::vector<RafterPlace> rafterLayout(const RoofInput& input, const std::vector<RoofFace>& faces,
                                      const ExposedRafters& rafters);

}
