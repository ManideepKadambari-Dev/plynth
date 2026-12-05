#include <plynth/core/EaveLift.h>

#include <catch2/catch_test_macros.hpp>

using namespace plynth;

TEST_CASE("roof settings without a lift keep their faces", "[core][eaves][contract433]")
{
    RoofFace face;
    face.outline = {{0.0, 0.0, 3.0}, {1.0, 0.0, 3.0}, {1.0, 1.0, 3.0}};
    const std::vector<RoofFace> faces{face};
    CHECK(applyEaveLift(RoofInput{}, faces) == faces);
    CHECK(checkEaveLift(RoofSettings{}, "").ok());
    CHECK(kMaxEaveLift == 1.5);
}
