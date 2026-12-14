#pragma once

#include "plynth/core/InteriorStyles.h"
#include "plynth/core/Plan.h"
#include "plynth/core/Status.h"

#include <vector>

namespace plynth::detail {

// Who set the values of a room before a style is applied. earlier is the style named by Room::interiorStyle when it
// is known, earlierUnknown says the room names a style that cannot be found, so its values count as a style's.
// keepHandSet false counts every value as a style's.
struct InteriorOwner {
    bool keepHandSet = true;
    const InteriorStyle* earlier = nullptr;
    bool earlierUnknown = false;
};

// Puts a room's look on the planned lights of the light plan in that room (LightPlan.h): the colour temperature and the
// fixture swaps. earlierLook is what the room's earlier style gave it, null when there was none. A light the user
// changed by hand keeps its values and is listed in kept. Returns how many lights changed. Lights the user placed (not
// planned) are never touched.
int styleRoomLights(Floor& floor, const Room& room, const InteriorRoomLook& look, const InteriorRoomLook* earlierLook,
                    const InteriorOwner& owner, std::vector<InteriorKept>& kept);

// Puts a style's room type details (skirting and cornices on or off) on the plan's room type rules (ArchDetails.h).
// owner.earlier is the plan's earlier building style. A rule the user set by hand stays and is listed in kept.
void styleRoomTypeDetails(Plan& plan, const InteriorStyle& style, const InteriorOwner& owner, std::vector<InteriorKept>& kept);

// Says whether this build has the light plan and the room type details the two functions above work on.
bool interiorLightsBuilt();
bool interiorDetailsBuilt();

}
