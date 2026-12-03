#include <plynth/core/BelowGround.h>

#include <catch2/catch_test_macros.hpp>

using namespace plynth;

TEST_CASE("the BelowGround contract accepts a default object", "[core][below]")
{
    CHECK(checkLightWellValues(LightWell{}, "/test").ok());
}
