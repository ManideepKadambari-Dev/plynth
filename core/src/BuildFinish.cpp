#include "plynth/core/BuildFinish.h"

#include "plynth/core/Items.h"
#include "plynth/core/LightOutput.h"
#include "plynth/core/Rooms.h"
#include "plynth/core/SplitLevels.h"

#include <algorithm>

namespace plynth {

// The Blender power of a light of a kind in a room of so many square metres.
double lightPower(LightKind kind, double roomArea)
{
    return blenderWatts(markerLumens(kind, roomArea));
}

// The lights of a floor at a level. A light above the false ceiling of its room comes down by the drop, so it
// hangs below the false ceiling as it hung below the ceiling.
std::vector<LightBuild> floorLights(const Floor& floor, double elevation)
{
    std::vector<LightBuild> out;
    for (const LightMarker& marker : floor.lights) {
        const Vec2 world = planToWorld({marker.x, marker.y});
        // A light's z is measured from the floor of the room it stands in (SplitLevels.h), like an item's.
        double z = marker.z;
        const Room* room = marker.room ? findRoom(floor, *marker.room) : nullptr;
        const double lift = levelAt(floor, {marker.x, marker.y});
        const double underside = room ? roomCeilingUnderside(floor, *room) - roomLevel(floor, *room).floor : 0.0;
        // A ceiling light in a double height room (DoubleHeight.h) keeps its distance below the real ceiling.
        if (marker.kind == LightKind::Ceiling && usesSplitLevels(floor)) {
            const Room* holder = room ? room : findRoom(floor, roomAt(floor, {marker.x, marker.y}));
            if (holder && holder->ceilingHeight) z += std::max(0.0, roomLevel(floor, *holder).ceiling - floor.ceilingHeight);
        }
        if (room && room->falseCeiling && z > underside) z = std::max(0.0, z - room->falseCeiling->drop);
        const double area = room ? roomShape(floor, *room).area : 0.0;
        out.push_back({marker.id, marker.kind, {world.x, world.y, elevation + lift + z}, lightPower(marker.kind, area)});
    }
    return out;
}

// The object name of a floor's trim of a kind.
std::string trimObjectName(const Id& floor, TrimKind kind)
{
    std::string name(trimKindName(kind));
    if (!name.empty()) name[0] = static_cast<char>(name[0] - 'a' + 'A');
    return floor + "_" + name;
}

}
