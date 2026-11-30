#include "SampleProject.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>

using namespace plynth::cli;
using namespace plynth::cli::testing;
using Catch::Matchers::WithinAbs;

namespace {

// A room with a door o1 and a window o2 on its walls.
void doorAndWindow(const Sample& sample) {
    sample.drawRoomSquare();
    REQUIRE(sample.run({"opening", "add", "--wall", "w2", "--offset", "2", "--type", "door"}).exitCode == kExitOk);
    REQUIRE(sample.run({"opening", "add", "--wall", "w3", "--offset", "2", "--type", "window"}).exitCode == kExitOk);
}

}

TEST_CASE("a new opening shows the default fit, trim and no depth", "[cli][opening][fit]") {
    const Sample sample("fit-default");
    doorAndWindow(sample);
    const auto shown = sample.run({"opening", "show", "o1"});
    REQUIRE(shown.exitCode == kExitOk);
    const auto& o = shown.answer.at("result");
    CHECK(o.at("id") == "o1");
    CHECK(o.at("fit") == "stretch");
    CHECK(o.at("plynth_frame") == false);
    CHECK(o.at("trim").at("frame").is_null());
    CHECK(o.at("trim").at("casing").is_null());
    CHECK(o.at("trim").at("sill").is_null());
    CHECK(o.at("trim").at("casing_profile").is_null());
    CHECK(o.at("depth").is_null());
    CHECK(sample.run({"opening", "show", "o9"}).exitCode == kExitFailed);
}

TEST_CASE("opening set changes the fit and the trim of one opening", "[cli][opening][fit]") {
    const Sample sample("fit-set");
    doorAndWindow(sample);
    const auto set = sample.run({"opening", "set", "o1", "--fit", "leaf_only", "--casing", "off", "--sill", "on",
                                 "--casing-profile", "none"});
    REQUIRE(set.exitCode == kExitOk);
    const auto& o = set.answer.at("result");
    CHECK(o.at("fit") == "leaf_only");
    CHECK(o.at("plynth_frame") == true);
    CHECK(o.at("trim").at("casing") == false);
    CHECK(o.at("trim").at("sill") == true);

    const auto frame = sample.run({"opening", "set", "o1", "--plynth-frame", "off"});
    REQUIRE(frame.exitCode == kExitOk);
    CHECK(frame.answer.at("result").at("plynth_frame") == false);
    CHECK(frame.answer.at("result").at("fit") == "leaf_only");
    CHECK(frame.answer.at("result").at("trim").at("casing") == false);

    const auto reset = sample.run({"opening", "set", "o1", "--casing", "auto", "--plynth-frame", "auto"});
    REQUIRE(reset.exitCode == kExitOk);
    CHECK(reset.answer.at("result").at("trim").at("casing").is_null());
    CHECK(reset.answer.at("result").at("trim").at("frame").is_null());

    const auto other = sample.run({"opening", "show", "o2"});
    CHECK(other.answer.at("result").at("fit") == "stretch");
    CHECK(other.answer.at("result").at("trim").at("casing").is_null());
}

TEST_CASE("repeat is for windows only and a refusal changes nothing", "[cli][opening][fit]") {
    const Sample sample("fit-repeat");
    doorAndWindow(sample);
    const auto before = readFile(sample.folder / "plan.json");
    const auto door = sample.run({"opening", "set", "o1", "--fit", "repeat"});
    CHECK(door.exitCode == kExitFailed);
    CHECK(errorCode(door) == "invalid_value");
    CHECK(readFile(sample.folder / "plan.json") == before);
    const auto window = sample.run({"opening", "set", "o2", "--fit", "repeat"});
    REQUIRE(window.exitCode == kExitOk);
    CHECK(window.answer.at("result").at("fit") == "repeat");
}

TEST_CASE("opening set --depth takes metres, the faces and none", "[cli][opening][fit]") {
    const Sample sample("fit-depth");
    doorAndWindow(sample);
    const auto metres = sample.run({"opening", "set", "o1", "--depth", "0.04"});
    REQUIRE(metres.exitCode == kExitOk);
    CHECK_THAT(metres.answer.at("result").at("depth").get<double>(), WithinAbs(0.04, 1e-9));

    const auto outside = sample.run({"opening", "set", "o1", "--depth", "outside"});
    const auto inside = sample.run({"opening", "set", "o1", "--depth", "inside"});
    REQUIRE(outside.exitCode == kExitOk);
    REQUIRE(inside.exitCode == kExitOk);
    const double out = outside.answer.at("result").at("depth").get<double>();
    const double in = inside.answer.at("result").at("depth").get<double>();
    CHECK(std::abs(out) > 1e-6);
    CHECK_THAT(out, WithinAbs(-in, 1e-9));

    const auto centre = sample.run({"opening", "set", "o1", "--depth", "centre"});
    CHECK_THAT(centre.answer.at("result").at("depth").get<double>(), WithinAbs(0.0, 1e-9));

    const auto none = sample.run({"opening", "set", "o1", "--depth", "none"});
    REQUIRE(none.exitCode == kExitOk);
    CHECK(none.answer.at("result").at("depth").is_null());
}

TEST_CASE("a depth past half the wall is refused", "[cli][opening][fit]") {
    const Sample sample("fit-deep");
    doorAndWindow(sample);
    const auto before = readFile(sample.folder / "plan.json");
    const auto deep = sample.run({"opening", "set", "o1", "--depth", "0.9"});
    CHECK(deep.exitCode == kExitFailed);
    CHECK(readFile(sample.folder / "plan.json") == before);
    const auto words = sample.run({"opening", "set", "o1", "--depth", "sideways"});
    CHECK(words.exitCode != kExitOk);
    CHECK(readFile(sample.folder / "plan.json") == before);
}

TEST_CASE("opening set refuses unknown choices and an unknown casing profile", "[cli][opening][fit]") {
    const Sample sample("fit-bad");
    doorAndWindow(sample);
    CHECK(sample.run({"opening", "set", "o1", "--fit", "wide"}).exitCode != kExitOk);
    CHECK(sample.run({"opening", "set", "o1", "--casing", "maybe"}).exitCode != kExitOk);
    const auto profile = sample.run({"opening", "set", "o1", "--casing-profile", "nonesuch"});
    CHECK(profile.exitCode == kExitFailed);
    const auto room = sample.run({"opening", "set", "o9", "--fit", "stretch"});
    CHECK(room.exitCode == kExitFailed);
}

TEST_CASE("opening list shows the fitting of each opening", "[cli][opening][fit]") {
    const Sample sample("fit-list");
    doorAndWindow(sample);
    REQUIRE(sample.run({"opening", "set", "o2", "--fit", "keep_proportions", "--depth", "0.02"}).exitCode == kExitOk);
    const auto list = sample.run({"opening", "list"});
    const auto& openings = list.answer.at("result").at("openings");
    CHECK(openings.at(0).at("fit") == "stretch");
    CHECK(openings.at(1).at("fit") == "keep_proportions");
    CHECK_THAT(openings.at(1).at("depth").get<double>(), WithinAbs(0.02, 1e-9));
}

TEST_CASE("type, fit and depth can change in one command", "[cli][opening][fit]") {
    const Sample sample("fit-undo");
    doorAndWindow(sample);
    const auto before = readFile(sample.folder / "plan.json");
    REQUIRE(sample.run({"opening", "set", "o1", "--type", "door", "--fit", "leaf_only", "--depth", "0.02"}).exitCode ==
            kExitOk);
    CHECK(readFile(sample.folder / "plan.json") != before);
}
