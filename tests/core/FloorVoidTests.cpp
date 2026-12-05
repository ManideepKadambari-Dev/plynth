#include "SquareFixtures.h"

#include <plynth/core/BuildGeometry.h>
#include <plynth/core/FloorVoids.h>

#include <catch2/catch_test_macros.hpp>

using namespace plynth;

TEST_CASE("a plan without voids cuts no void holes", "[core][void][contract433]")
{
    const Project p = test::squareProjectWithWalls();
    CHECK(floorVoidHoles(p.plan, 0, floorElevations(p.plan)) == FloorVoidHoles{});
    CHECK(checkFloorVoidValues(FloorVoid{}, "").ok());
}
