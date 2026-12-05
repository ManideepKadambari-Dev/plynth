#include <plynth/core/LogWalls.h>

#include <catch2/catch_test_macros.hpp>

using namespace plynth;

TEST_CASE("the log wall defaults are valid", "[core][logwall][contract433]")
{
    CHECK(checkLogWallValues(LogWall{}, "").ok());
    CHECK(LogWall{}.profile == "round");
    CHECK(findLogProfile("No Such") == nullptr);
    CHECK(findLogNotch("No Such") == nullptr);
}
