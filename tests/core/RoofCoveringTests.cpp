#include <plynth/core/RoofCoverings.h>

#include <catch2/catch_test_macros.hpp>

using namespace plynth;

TEST_CASE("a section without a covering keeps its faces", "[core][thatch][contract433]")
{
    RoofFace face;
    face.outline = {{0.0, 0.0, 3.0}, {1.0, 0.0, 3.0}, {1.0, 1.0, 3.0}};
    const std::vector<RoofFace> faces{face};
    CHECK(applyRoofCovering(RoofInput{}, faces) == faces);
    CHECK(checkRoofCoveringValues(RoofCovering{}, "").ok());
    CHECK(findRoofCoveringType("no_such_covering") == nullptr);
}
