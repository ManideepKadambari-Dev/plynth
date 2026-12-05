#include <plynth/core/FalseCeilings.h>

#include <catch2/catch_test_macros.hpp>

using namespace plynth;

TEST_CASE("the false ceiling defaults are valid", "[core][falseceiling][contract433]")
{
    CHECK(checkFalseCeilingValues(FalseCeiling{}, "").ok());
    CHECK(FalseCeiling{}.style == "flat");
    CHECK(findFalseCeilingStyle("No Such") == nullptr);
}
