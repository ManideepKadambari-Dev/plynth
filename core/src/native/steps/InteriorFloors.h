#pragma once

#include "plynth/core/BuildJob.h"
#include "plynth/core/native/NativeScene.h"

#include <array>
#include <cstddef>
#include <map>
#include <string>
#include <string_view>
#include <vector>

// The inside of a tall building told apart by floor for an engine link (ExportShaping interiorFloors), so an engine can load
// and draw it floor by floor. Everything inside that stays on one floor gets the tag "Plynth.Floor:<part>", and the steps
// that join meshes never join two tags. What runs through several floors, such as a stair and the walls of its shaft, gets
// none, so the engine keeps it with the building.
namespace plynth::nativefloors {

inline constexpr std::string_view kFloorTag = "Plynth.Floor:";
// The most parts an inside is cut into. A taller building has several floors in each.
inline constexpr std::size_t kMostFloorParts = 20;

// The edges of the holes in the slabs that a floor looks into, by floor, in world X and Y.
using Shafts = std::map<Id, std::vector<std::array<Vec2, 2>>>;

// The floor tag of a placement, empty when it has none.
std::string floorTagOf(const NativeInstance& instance);

// Says whether the inside of a scene was told apart by floor.
bool floorsApart(const NativeScene& scene);

// The floors of a building in parts from the lowest up.
class FloorParts {
public:
    explicit FloorParts(const std::vector<NativeFloor>& floors);

    // The tag of the part a placement belongs to, empty when it stands on no floor or reaches out of its part.
    std::string tagFor(const NativeScene& scene, const NativeInstance& instance) const;
    // The place of a tag from the lowest part up, after the last one for no tag.
    std::size_t placeOf(const std::string& tag) const;

private:
    struct Part {
        std::string tag;
        double low = 0.0;
        double high = 0.0;
    };
    std::vector<Part> parts_;
    std::map<Id, std::size_t> partOf_;
};

// The edges of the stair wells and other openings in the slabs of a build plan. A courtyard is none.
Shafts shaftsOf(const BuildPlan& plan);

// Gives everything inside that stays on one floor the tag of its part. The faces of a shaft are cut from their meshes and
// left without one. Nothing happens in a scene whose inside was not set apart.
void tagFloors(NativeScene& scene, const Shafts& shafts);

}
