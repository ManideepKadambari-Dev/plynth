#include <plynth/core/FacadeTrim.h>

#include <catch2/catch_test_macros.hpp>

using namespace plynth;

TEST_CASE("the FacadeTrim contract accepts a default object", "[core][facade]")
{
    CHECK(checkBandValues(FacadeBand{}, "/test").ok());
}
