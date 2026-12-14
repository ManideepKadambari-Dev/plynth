#include "plynth/core/UnrealLink.h"

#include <algorithm>
#include <cstdio>
#include <string>

namespace plynth {

namespace {

constexpr std::size_t kNamedWalls = 5;
constexpr double kThicknessTolerance = 1e-9;

// Writes a thickness in metres with two decimals, for example "0.06".
std::string metres(double value)
{
    char text[32];
    std::snprintf(text, sizeof text, "%.2f", value);
    return text;
}

}

// One sentence for each floor that has solid walls thinner than kUnrealMinLumenWallThickness, then one for its slab
// when that is thinner too.
std::vector<std::string> unrealLumenNotes(const Plan& plan)
{
    std::vector<std::string> notes;
    const std::string limit = metres(kUnrealMinLumenWallThickness);
    for (std::size_t i = 0; i < plan.floors.size(); ++i) {
        const Floor& floor = plan.floors[i];
        const std::string number = std::to_string(i + 1);
        std::vector<std::string> ids;
        double thinnest = kUnrealMinLumenWallThickness;
        for (const Wall& wall : floor.walls) {
            if (wall.kind != WallKind::Solid) continue;
            if (wall.thickness >= kUnrealMinLumenWallThickness - kThicknessTolerance) continue;
            ids.push_back(wall.id);
            thinnest = std::min(thinnest, wall.thickness);
        }
        if (!ids.empty()) {
            const bool one = ids.size() == 1;
            std::string named;
            for (std::size_t n = 0; n < ids.size() && n < kNamedWalls; ++n) named += (n == 0 ? "" : ", ") + ids[n];
            if (ids.size() > kNamedWalls) named += " and " + std::to_string(ids.size() - kNamedWalls) + " more";
            notes.push_back("Floor " + number + " has " + std::to_string(ids.size()) + (one ? " wall" : " walls") +
                            " thinner than " + limit + " m (" + named + ", thinnest " + metres(thinnest) +
                            " m): light may leak through " + (one ? "it" : "them") + " in Unreal Engine. Make " +
                            (one ? "it" : "them") + " at least " + limit + " m thick.");
        }
        if (floor.slabThickness < kUnrealMinLumenWallThickness - kThicknessTolerance) {
            notes.push_back("Floor " + number + " has a slab " + metres(floor.slabThickness) + " m thick above it, thinner than " +
                            limit + " m: light may leak through it in Unreal Engine. Make it at least " + limit + " m thick.");
        }
    }
    return notes;
}

}
