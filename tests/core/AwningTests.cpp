#include <plynth/core/Awnings.h>

#include <catch2/catch_test_macros.hpp>

using namespace plynth;

TEST_CASE("the Awning contract accepts a default object", "[core][awnings]")
{
    CHECK(checkAwningValues(Awning{}, "/test").ok());
}
