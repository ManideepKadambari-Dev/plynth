#include <plynth/core/LightOutput.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>

using namespace plynth;
using Catch::Matchers::WithinAbs;

TEST_CASE("ceiling lights grow with their room within a household bulb's range", "[core][lights]")
{
    CHECK(markerLumens(LightKind::Ceiling, 0.0) == kMinCeilingLumens);
    CHECK(markerLumens(LightKind::Ceiling, 12.0) == 800.0);
    CHECK(markerLumens(LightKind::Ceiling, 24.0) == 1200.0);
    CHECK(markerLumens(LightKind::Ceiling, 65.0) == kMaxCeilingLumens);
    CHECK(markerLumens(LightKind::Wall, 65.0) == 400.0);
    CHECK(markerLumens(LightKind::Standing, 0.0) == 800.0);
}

TEST_CASE("light strips give at most their kind's lumens a metre", "[core][lights]")
{
    // The modern villa's strips: 10 and 16 W a metre gave 1000 and 1600 lm a metre before.
    CHECK(stripLumensPerMetre(LightStripKind::Cove, 10.0) == 300.0);
    CHECK(stripLumensPerMetre(LightStripKind::Soffit, 16.0) == 300.0);
    CHECK(stripLumensPerMetre(LightStripKind::Edge, 1.5) == 150.0);
    CHECK(stripLumensPerMetre(LightStripKind::Step, 10.0) == 100.0);
    CHECK(stripLumensPerMetre(LightStripKind::Cove, 0.0) == 0.0);
}

TEST_CASE("the watts that reach a strip's most light follow from its lumens", "[core][lights]")
{
    CHECK_THAT(stripMaxWattsPerMetre(LightStripKind::Cove), WithinAbs(3.0, 1e-9));
    CHECK_THAT(stripMaxWattsPerMetre(LightStripKind::Soffit), WithinAbs(3.0, 1e-9));
    CHECK_THAT(stripMaxWattsPerMetre(LightStripKind::Edge), WithinAbs(3.0, 1e-9));
    CHECK_THAT(stripMaxWattsPerMetre(LightStripKind::Step), WithinAbs(1.0, 1e-9));
    for (const LightStripKind kind : {LightStripKind::Cove, LightStripKind::Soffit, LightStripKind::Edge, LightStripKind::Step}) {
        CHECK(stripLumensPerMetre(kind, stripMaxWattsPerMetre(kind)) == stripMaxLumensPerMetre(kind));
        CHECK(stripLumensPerMetre(kind, stripMaxWattsPerMetre(kind) * 10.0) == stripMaxLumensPerMetre(kind));
    }
    CHECK(kMaxFixtureWatts == 16.0);
}

TEST_CASE("ceiling fixtures share their room's light", "[core][lights]")
{
    CHECK(fixtureLumens(8.0, 0.0, 0) == 800.0);
    CHECK(fixtureLumens(8.0, 20.0, 4) == 750.0);
    CHECK(fixtureLumens(8.0, 4.0, 9) == kMinFixtureLumens);
    CHECK(fixtureLumens(500.0, 1000.0, 1) == kMaxFixtureLumens);
    CHECK(fixtureLumens(2.0, 20.0, 4) == 200.0);
}

TEST_CASE("Blender watts and lumens turn into each other at 60 W for 800 lm", "[core][lights]")
{
    CHECK(blenderWatts(800.0) == 60.0);
    CHECK(lumensOfBlenderWatts(60.0) == 800.0);
    CHECK(blenderWatts(900.0) == 67.5);
    CHECK_THAT(lumensOfBlenderWatts(blenderWatts(1234.5)), WithinAbs(1234.5, 1e-9));
}

TEST_CASE("a light's range is its reach, cut at the far corner of its room", "[core][lights]")
{
    CHECK(lightReach(0.0) == kMinLightReach);
    CHECK(lightReach(1e9) == kMaxLightReach);
    CHECK_THAT(lightReach(800.0), WithinAbs(std::sqrt(800.0 / 3.14159265358979323846 / kReachLux), 1e-9));
    CHECK(lightRange(800.0, std::nullopt) == lightReach(800.0));
    CHECK(lightRange(800.0, 3.0) == 3.0);
    CHECK(lightRange(800.0, 50.0) == lightReach(800.0));
    CHECK(lightRange(800.0, 0.2) == kMinLightReach);
}

TEST_CASE("strips along walls and slab edges cast shadows and step strips do not", "[core][lights]")
{
    CHECK(stripCastsShadows(LightStripKind::Cove));
    CHECK(stripCastsShadows(LightStripKind::Soffit));
    CHECK(stripCastsShadows(LightStripKind::Edge));
    CHECK_FALSE(stripCastsShadows(LightStripKind::Step));
}
