#include "plynth/core/Dormers.h"

#include "parts/DormerShape.h"

#include <optional>

namespace plynth {

// Works out the floor's roofs and where the dormer stands on them.
DormerPlacement dormerPlacement(const Plan& plan, const Floor& floor, const Dormer& dormer,
                                const std::vector<double>& levels)
{
    std::vector<RoofBuild> roofs;
    if (const std::optional<std::size_t> index = floorIndex(plan, floor.id)) roofs = dormers::shapingRoofs(plan, *index, levels, nullptr);
    const dormers::Shape shape = dormers::shapeOf(dormer, floor.id, roofs, roofAreasOf(plan, floor.id));

    DormerPlacement out;
    out.status = shape.status;
    out.roofIndex = shape.roofIndex;
    out.front = shape.front;
    out.facing = {-shape.back.x, -shape.back.y};
    out.footZ = shape.footZ;
    if (shape.slope > 0.0) out.footprint = shape.atRing(shape.footprint);
    return out;
}

// Works out the floor's roofs once and lists what the build would say about each of its dormers.
std::vector<BuildProblem> dormerProblems(const Plan& plan, const Floor& floor)
{
    std::vector<BuildProblem> out;
    if (floor.dormers.empty()) return out;
    std::vector<RoofBuild> roofs;
    if (const std::optional<std::size_t> index = floorIndex(plan, floor.id)) {
        roofs = dormers::shapingRoofs(plan, *index, floorElevations(plan), nullptr);
    }
    const std::vector<dormers::Shape> shapes = dormers::floorShapes(floor, roofs, roofAreasOf(plan, floor.id));
    for (std::size_t i = 0; i < shapes.size(); ++i) {
        if (!shapes[i].code.empty()) out.push_back(dormers::leftOut(shapes[i], floor, floor.dormers[i]));
    }
    return out;
}

// Checks the dormer by itself on an empty plan, so the rules and sentences are checkPlan's own.
Status checkDormer(const Dormer& dormer)
{
    Plan plan = makeEmptyPlan();
    Dormer copy = dormer;
    copy.id = std::string(kDormerIdPrefix) + "1";
    plan.floors.front().dormers.push_back(copy);
    Status status = checkPlan(plan);
    status.where.clear();
    return status;
}

}
