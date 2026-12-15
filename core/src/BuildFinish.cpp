#include "plynth/core/BuildFinish.h"

#include "plynth/core/Items.h"
#include "plynth/core/LightPlan.h"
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

// Where a marker's light is in the world. A light above the false ceiling of its room comes down by the drop, so it
// hangs below the false ceiling as it hung below the ceiling.
Vec3 lightMarkerPosition(const Floor& floor, const LightMarker& marker, double elevation)
{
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
    return {world.x, world.y, elevation + lift + z};
}

// The lights of a floor at a level, each as bright as its lumens at its level in the scene.
std::vector<LightBuild> floorLights(const Floor& floor, double elevation, const std::optional<std::string>& scene)
{
    std::vector<LightBuild> out;
    for (const LightMarker& marker : floor.lights) {
        if (marker.fixture) continue;
        const double level = sceneLevelIn(scene, marker);
        if (level <= 0.0) continue;
        const Room* room = marker.room ? findRoom(floor, *marker.room) : nullptr;
        const double area = room ? roomShape(floor, *room).area : 0.0;
        const double lumens = marker.lumens ? *marker.lumens : markerLumens(marker.kind, area);
        LightBuild light{marker.id, marker.kind, lightMarkerPosition(floor, marker, elevation), blenderWatts(lumens * level)};
        if (marker.kelvin) {
            const std::array<double, 3> c = kelvinColour(sceneKelvin(scene ? *scene : std::string(), *marker.kelvin));
            light.colour = {c[0], c[1], c[2]};
        }
        out.push_back(std::move(light));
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
