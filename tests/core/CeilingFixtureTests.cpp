#include <plynth/core/CeilingFixtures.h>

#include <catch2/catch_test_macros.hpp>

using namespace plynth;

TEST_CASE("the fixture set defaults are valid", "[core][fixtures][contract433]")
{
    CHECK(checkFixtureSetValues(FixtureSet{}, "").ok());
    CHECK(FixtureSet{}.kind == "downlight");
    CHECK(findFixtureKind("No Such") == nullptr);
}
