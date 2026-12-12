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

// One sentence for each floor that has solid walls thinner than kUnrealMinLumenWallThickness.
std::vector<std::string> unrealLumenNotes(const Plan& plan)
{
    std::vector<std::string> notes;
    for (std::size_t i = 0; i < plan.floors.size(); ++i) {
        std::vector<std::string> ids;
        double thinnest = kUnrealMinLumenWallThickness;
        for (const Wall& wall : plan.floors[i].walls) {
            if (wall.kind != WallKind::Solid) continue;
            if (wall.thickness >= kUnrealMinLumenWallThickness - kThicknessTolerance) continue;
            ids.push_back(wall.id);
            thinnest = std::min(thinnest, wall.thickness);
        }
        if (ids.empty()) continue;
        const bool one = ids.size() == 1;
        const std::string limit = metres(kUnrealMinLumenWallThickness);
        std::string named;
        for (std::size_t n = 0; n < ids.size() && n < kNamedWalls; ++n) named += (n == 0 ? "" : ", ") + ids[n];
        if (ids.size() > kNamedWalls) named += " and " + std::to_string(ids.size() - kNamedWalls) + " more";
        notes.push_back("Floor " + std::to_string(i + 1) + " has " + std::to_string(ids.size()) + (one ? " wall" : " walls") +
                        " thinner than " + limit + " m (" + named + ", thinnest " + metres(thinnest) + " m): light may leak through " +
                        (one ? "it" : "them") + " in Unreal Engine. Make " + (one ? "it" : "them") + " at least " + limit + " m thick.");
    }
    return notes;
}

}
