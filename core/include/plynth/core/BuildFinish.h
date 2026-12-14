#pragma once

#include "BuildGeometry.h"
#include "FinishSettings.h"
#include "OpeningAssets.h"
#include "Plan.h"
#include "StairRailings.h"
#include "Trim.h"

#include <optional>
#include <string>
#include <vector>

namespace plynth {

// The finishing parts of a build (DESIGN.md sections 7.13 steps 6, 9 and 10, and 7.13a): trim, catalog doors
// and windows and lights. Kept beside FloorBuild (BuildGeometry.h), one FloorFinish per floor.

// The warm white colour of the point lights.
inline constexpr Vec3 kLightColour{1.0, 0.9, 0.8};

// The Blender power in watts of a light of a kind in a room of so many square metres (LightOutput.h).
double lightPower(LightKind kind, double roomArea);

// One light as the build makes it: Light_<floor>_<id> at location (world, the floor's level plus z).
struct LightBuild {
    Id id;
    LightKind kind = LightKind::Ceiling;
    Vec3 location;
    double power = 0.0;
    Vec3 colour = kLightColour; // 0.6.1: the colour of the marker's colour temperature in the scene, when it has one

    bool operator==(const LightBuild&) const = default;
};

// The lights of a floor at a level, in marker order. scene is the plan's light scene (LightPlan.h): each light's power
// is its lumens times its level there, and a light at level 0 is left out. A marker with a fixture is left out too:
// the part maker light_fixtures gives its light.
std::vector<LightBuild> floorLights(const Floor& floor, double elevation, const std::optional<std::string>& scene = std::nullopt);

// Where a light marker's place is in the world: plan x and y turned to world, z from the floor of its room at the
// floor's level, moved down under a false ceiling and up in a double height room as the build does for its light.
Vec3 lightMarkerPosition(const Floor& floor, const LightMarker& marker, double elevation);

// The catalog asset fitted into one opening.
struct OpeningAssetPlacement {
    Id opening;
    OpeningAssetBuild build;
    // The other copies of a repeat fit, after build, left to right (openingAssetBuilds). Empty for other fits.
    std::vector<OpeningAssetBuild> repeats;

    bool operator==(const OpeningAssetPlacement&) const = default;
};

// Everything finishing makes on one floor. trimMaterial is the trim's catalog id (empty: the neutral look) and
// trimSlot its slot.
struct FloorFinish {
    Id floor;
    std::vector<TrimBuild> trim;
    std::string trimMaterial;
    std::string trimSlot;
    std::vector<OpeningAssetPlacement> openingAssets;
    std::vector<LightBuild> lights;
    // The railings of stairs on this floor and the guards round holes of stairs arriving here, with their
    // material and slot.
    std::vector<StairRailing> railings;
    std::string railingMaterial;
    std::string railingSlot;

    bool operator==(const FloorFinish&) const = default;
};

// The object name of a floor's trim of a kind: <floor>_Skirting, _Cornice, _Casing or _Sill.
std::string trimObjectName(const Id& floor, TrimKind kind);

}
