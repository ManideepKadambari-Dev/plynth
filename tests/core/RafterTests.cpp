#include <plynth/core/Rafters.h>

#include <catch2/catch_test_macros.hpp>

using namespace plynth;

TEST_CASE("the exposed rafter defaults are valid", "[core][rafters][contract433]")
{
    CHECK(checkExposedRaftersValues(ExposedRafters{}, "").ok());
    CHECK(ExposedRafters{}.spacing == 0.6);
}
