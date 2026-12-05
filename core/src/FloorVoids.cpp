#include "plynth/core/FloorVoids.h"

namespace plynth {

// Checks a void's own values. Filled in with the voids themselves.
Status checkFloorVoidValues(const FloorVoid& floorVoid, const std::string& path)
{
    (void)floorVoid;
    (void)path;
    return {};
}

// Checks a void against its plan and floor.
Status checkFloorVoid(const FloorVoid& floorVoid, const Plan& plan, const Floor& floor)
{
    (void)plan;
    (void)floor;
    return checkFloorVoidValues(floorVoid, std::string());
}

// The holes the voids cut on one floor. None until voids are built.
FloorVoidHoles floorVoidHoles(const Plan& plan, std::size_t floorIndex, const std::vector<double>& levels)
{
    (void)plan;
    (void)floorIndex;
    (void)levels;
    return {};
}

}
