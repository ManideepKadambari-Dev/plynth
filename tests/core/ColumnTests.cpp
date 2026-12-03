#include <plynth/core/Columns.h>

#include <catch2/catch_test_macros.hpp>

using namespace plynth;

TEST_CASE("the Column contract accepts a default object", "[core][columns]")
{
    CHECK(checkColumnValues(Column{}, "/test").ok());
}
