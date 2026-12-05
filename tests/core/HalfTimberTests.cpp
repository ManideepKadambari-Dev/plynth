#include <plynth/core/HalfTimber.h>

#include <catch2/catch_test_macros.hpp>

using namespace plynth;

TEST_CASE("the half-timber defaults are valid", "[core][halftimber][contract433]")
{
    CHECK(checkHalfTimberValues(HalfTimber{}, "").ok());
    CHECK(HalfTimber{}.pattern == "braced");
    CHECK(kHalfTimberFlushDepth == 0.005);
    CHECK(findHalfTimberPattern("No Such") == nullptr);
}
