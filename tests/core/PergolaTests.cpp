#include <plynth/core/Pergolas.h>

#include <catch2/catch_test_macros.hpp>

using namespace plynth;

TEST_CASE("the Pergola contract accepts a default object", "[core][pergolas]")
{
    CHECK(checkPergolaValues(Pergola{}, "/test").ok());
}
