#include "optimize/LighterDetail.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace plynth::app;

TEST_CASE("The Detail slider runs from 2 mm to 0.05 mm with the default between", "[lighter]")
{
    CHECK(settingsForDetail(kDetailDefault) == plynth::LighterSettings{});
    CHECK(settingsForDetail(0).distanceMm == Catch::Approx(2.0));
    CHECK(settingsForDetail(kDetailMost).distanceMm == Catch::Approx(0.05));
    // A value past the ends stays at the end.
    CHECK(settingsForDetail(-5) == settingsForDetail(0));
    CHECK(settingsForDetail(400) == settingsForDetail(kDetailMost));
}

TEST_CASE("More detail never loosens a limit", "[lighter]")
{
    for (int detail = 1; detail <= kDetailMost; ++detail) {
        const plynth::LighterSettings before = settingsForDetail(detail - 1);
        const plynth::LighterSettings now = settingsForDetail(detail);
        INFO("detail " << detail);
        CHECK(now.distanceMm <= before.distanceMm);
        CHECK(now.normalDegrees <= before.normalDegrees);
        CHECK(now.uvShiftMm <= before.uvShiftMm);
        CHECK(now.normalDegrees > 0.0);
        CHECK(now.uvShiftMm > 0.0);
    }
}

TEST_CASE("The slider finds the place of the settings a copy was made with", "[lighter]")
{
    CHECK(detailForSettings(plynth::LighterSettings{}) == kDetailDefault);
    for (int detail = 0; detail <= kDetailMost; ++detail) {
        const plynth::LighterSettings made = settingsForDetail(detail);
        CHECK(settingsForDetail(detailForSettings(made)).distanceMm == Catch::Approx(made.distanceMm));
    }
    plynth::LighterSettings far;
    far.distanceMm = 50.0;
    CHECK(detailForSettings(far) == 0);
}

TEST_CASE("A triangle count is short enough for a mark on a picture", "[lighter]")
{
    CHECK(shortCount(812) == "812");
    CHECK(shortCount(970312) == "970 k");
    CHECK(shortCount(999499) == "999 k");
    CHECK(shortCount(999900) == "1.0 M");
    CHECK(shortCount(14131072) == "14.1 M");
}

TEST_CASE("Only a copy that fits the original can be used, and only one in use can be left", "[lighter]")
{
    CHECK(lighterActions(plynth::LighterState::None) == LighterActions{false, false});
    CHECK(lighterActions(plynth::LighterState::Made) == LighterActions{true, false});
    CHECK(lighterActions(plynth::LighterState::Accepted) == LighterActions{false, true});
    CHECK(lighterActions(plynth::LighterState::Stale) == LighterActions{false, false});
}
