#pragma once

#include "plynth/core/BuildProblem.h"
#include "plynth/core/Plan.h"
#include "plynth/core/Railings.h"

#include <cstddef>
#include <optional>
#include <vector>

namespace plynth::floorvoid {

// The floors a void opens, by index: the floor it is drawn on up to the highest it runs through.
struct Span {
    std::size_t bottom = 0;
    std::size_t top = 0;
};

// The floors a void drawn on the floor at floorIndex opens. Empty when it is not built: its values or outline are
// bad, or it is on the lowest floor. A toFloor that is gone or not above opens its own floor only.
std::optional<Span> voidSpan(const Plan& plan, std::size_t floorIndex, const FloorVoid& floorVoid);

// The railing style a void's rails use: its own, glass when that is not known, posts_rails as the last resort.
// Null only when no style is registered.
const RailingStyle* voidRailingStyle(const FloorVoid& floorVoid);

// The problems the build reports for the voids drawn on one floor, in void order (FloorVoids.h).
std::vector<BuildProblem> voidProblems(const Plan& plan, const Floor& floor);

}
