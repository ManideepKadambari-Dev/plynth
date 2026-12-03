#include "SampleProject.h"

#include <plynth/cli/Cli.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <string>
#include <vector>

using Catch::Matchers::WithinAbs;
using plynth::cli::kExitBadArguments;
using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::readFile;
using plynth::cli::testing::Sample;

namespace {

// Runs band add on the sample room with extra options.
plynth::cli::testing::Outcome addBand(const Sample& sample, const std::vector<std::string>& extra = {}) {
    std::vector<std::string> args = {"band", "add"};
    args.insert(args.end(), extra.begin(), extra.end());
    return sample.run(args);
}

}

TEST_CASE("band add makes a band with the defaults and saves it", "[cli][band]") {
    Sample sample("band-add");
    sample.drawRoomSquare();
    const auto added = addBand(sample);
    REQUIRE(added.exitCode == kExitOk);
    CHECK(added.answer.at("command") == "band add");
    const auto& band = added.answer.at("result");
    CHECK(band.at("id") == "bd1");
    CHECK(band.at("floor") == "f1");
    CHECK(band.at("kind") == "band");
    CHECK(band.at("profile") == "square");
    CHECK(band.at("height").is_null());
    CHECK(band.at("walls").empty());
    CHECK(band.at("material").is_null());
    CHECK_THAT(band.at("profile_height").get<double>(), WithinAbs(0.2, 1e-9));
    CHECK_THAT(band.at("profile_depth").get<double>(), WithinAbs(0.1, 1e-9));
    CHECK(band.at("problems").empty());

    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    const auto& saved = plan.at("floors").at(0).at("bands");
    REQUIRE(saved.size() == 1);
    CHECK(saved.at(0).at("kind") == "band");
}

TEST_CASE("band add takes a cornice, a profile, a height, walls and sizes", "[cli][band]") {
    Sample sample("band-add-options");
    sample.drawRoomSquare();
    const auto added = addBand(sample, {"--kind", "cornice", "--profile", "cornice", "--profile-height", "0.3",
                                        "--profile-depth", "0.25", "--walls", "w1,w2"});
    REQUIRE(added.exitCode == kExitOk);
    const auto& band = added.answer.at("result");
    CHECK(band.at("kind") == "cornice");
    CHECK(band.at("profile") == "cornice");
    REQUIRE(band.at("walls").size() == 2);
    CHECK(band.at("walls").at(1) == "w2");
    const auto stringCourse = addBand(sample, {"--profile", "string_course", "--height", "1.2"});
    REQUIRE(stringCourse.exitCode == kExitOk);
    CHECK_THAT(stringCourse.answer.at("result").at("height").get<double>(), WithinAbs(1.2, 1e-9));
}

TEST_CASE("band add refuses unknown walls, floors, profiles and bad values", "[cli][band]") {
    Sample sample("band-add-refused");
    sample.drawRoomSquare();
    CHECK(errorCode(addBand(sample, {"--walls", "w99"})) == "not_found");
    CHECK(errorCode(addBand(sample, {"--floor", "f9"})) == "not_found");
    CHECK(errorCode(addBand(sample, {"--profile", "no_such_profile"})) == "not_found");
    CHECK(errorCode(addBand(sample, {"--profile-height", "9"})) == "invalid_value");
    CHECK(errorCode(addBand(sample, {"--profile-depth", "0"})) == "invalid_value");
    CHECK(addBand(sample, {"--kind", "frieze"}).exitCode == kExitBadArguments);
    const auto listed = sample.run({"band", "list"});
    REQUIRE(listed.exitCode == kExitOk);
    CHECK(listed.answer.at("result").at("bands").empty());
}

TEST_CASE("band set changes some values and keeps the rest", "[cli][band]") {
    Sample sample("band-set");
    sample.drawRoomSquare();
    REQUIRE(addBand(sample, {"--height", "1", "--walls", "w1"}).exitCode == kExitOk);
    const auto set = sample.run({"band", "set", "bd1", "--profile-height", "0.3", "--profile", "bevel"});
    REQUIRE(set.exitCode == kExitOk);
    const auto& band = set.answer.at("result");
    CHECK_THAT(band.at("profile_height").get<double>(), WithinAbs(0.3, 1e-9));
    CHECK(band.at("profile") == "bevel");
    CHECK_THAT(band.at("height").get<double>(), WithinAbs(1.0, 1e-9));
    CHECK(band.at("walls").size() == 1);

    const auto whole = sample.run({"band", "set", "bd1", "--all-walls", "--kind", "cornice", "--wall-top"});
    REQUIRE(whole.exitCode == kExitOk);
    CHECK(whole.answer.at("result").at("walls").empty());
    CHECK(whole.answer.at("result").at("height").is_null());
    CHECK(whole.answer.at("result").at("kind") == "cornice");

    CHECK(sample.run({"band", "set", "bd1"}).exitCode == kExitBadArguments);
    CHECK(errorCode(sample.run({"band", "set", "bd9", "--height", "1"})) == "not_found");
    CHECK(errorCode(sample.run({"band", "set", "bd1", "--walls", "w99"})) == "not_found");
    CHECK(errorCode(sample.run({"band", "set", "bd1", "--profile-depth", "9"})) == "invalid_value");
}

TEST_CASE("band list shows the problems and remove takes a band away", "[cli][band]") {
    Sample sample("band-list-remove");
    sample.drawRoomSquare();
    REQUIRE(addBand(sample).exitCode == kExitOk);
    REQUIRE(addBand(sample, {"--height", "9"}).exitCode == kExitOk);
    const auto listed = sample.run({"band", "list"});
    REQUIRE(listed.exitCode == kExitOk);
    const auto& bands = listed.answer.at("result").at("bands");
    REQUIRE(bands.size() == 2);
    CHECK(bands.at(0).at("problems").empty());
    REQUIRE(bands.at(1).at("problems").size() == 1);
    CHECK(bands.at(1).at("problems").at(0).at("code") == "band_no_face");

    CHECK(sample.run({"band", "list", "--floor", "f9"}).exitCode == kExitFailed);
    CHECK(sample.run({"band", "list", "--floor", "f1"}).answer.at("result").at("bands").size() == 2);

    const auto removed = sample.run({"band", "remove", "bd1"});
    REQUIRE(removed.exitCode == kExitOk);
    CHECK(removed.answer.at("result").at("removed") == "bd1");
    CHECK(errorCode(sample.run({"band", "remove", "bd1"})) == "not_found");
    CHECK(sample.run({"band", "list"}).answer.at("result").at("bands").size() == 1);
}

TEST_CASE("opening set gives an opening a surround and takes it away", "[cli][surround]") {
    Sample sample("surround-set");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"opening", "add", "--wall", "w1", "--offset", "2", "--type", "window", "--width", "1.2",
                        "--height", "1.2", "--sill", "0.8"})
                .exitCode == kExitOk);
    const auto none = sample.run({"opening", "show", "o1"});
    REQUIRE(none.exitCode == kExitOk);
    CHECK_FALSE(none.answer.at("result").contains("surround"));

    const auto set = sample.run({"opening", "set", "o1", "--surround-depth", "0.4", "--surround-profile", "classic",
                                 "--surround-bottom", "off", "--surround-side", "left"});
    REQUIRE(set.exitCode == kExitOk);
    const auto& surround = set.answer.at("result").at("surround");
    CHECK_THAT(surround.at("depth").get<double>(), WithinAbs(0.4, 1e-9));
    CHECK_THAT(surround.at("width").get<double>(), WithinAbs(0.15, 1e-9));
    CHECK(surround.at("profile") == "classic");
    CHECK(surround.at("bottom") == false);
    CHECK(surround.at("side") == "left");

    const auto more = sample.run({"opening", "set", "o1", "--surround-width", "0.3"});
    REQUIRE(more.exitCode == kExitOk);
    CHECK_THAT(more.answer.at("result").at("surround").at("width").get<double>(), WithinAbs(0.3, 1e-9));
    CHECK_THAT(more.answer.at("result").at("surround").at("depth").get<double>(), WithinAbs(0.4, 1e-9));

    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK(plan.at("floors").at(0).at("openings").at(0).contains("surround"));

    CHECK(errorCode(sample.run({"opening", "set", "o1", "--surround-depth", "9"})) == "invalid_value");
    CHECK(errorCode(sample.run({"opening", "set", "o1", "--surround-profile", "no_such_profile"})) == "not_found");
    CHECK(sample.run({"opening", "set", "o1", "--surround", "off", "--surround-depth", "0.3"}).exitCode ==
          kExitBadArguments);

    const auto off = sample.run({"opening", "set", "o1", "--surround", "off"});
    REQUIRE(off.exitCode == kExitOk);
    CHECK_FALSE(off.answer.at("result").contains("surround"));
    const auto on = sample.run({"opening", "set", "o1", "--surround", "on"});
    REQUIRE(on.exitCode == kExitOk);
    CHECK_THAT(on.answer.at("result").at("surround").at("depth").get<double>(), WithinAbs(0.25, 1e-9));
}

TEST_CASE("frame add makes a frame on the wall's floor and saves it", "[cli][frame]") {
    Sample sample("frame-add");
    sample.drawRoomSquare();
    const auto added = sample.run({"frame", "add", "--wall", "w1", "--start", "0.5", "--end", "3", "--depth", "0.8", "--bottom", "off"});
    REQUIRE(added.exitCode == kExitOk);
    CHECK(added.answer.at("command") == "frame add");
    const auto& frame = added.answer.at("result");
    CHECK(frame.at("id") == "fr1");
    CHECK(frame.at("wall") == "w1");
    CHECK(frame.at("from_floor") == "f1");
    CHECK(frame.at("to_floor") == "f1");
    CHECK(frame.at("side").is_null());
    CHECK(frame.at("top") == true);
    CHECK(frame.at("bottom") == false);
    CHECK_THAT(frame.at("depth").get<double>(), WithinAbs(0.8, 1e-9));
    CHECK_THAT(frame.at("thickness").get<double>(), WithinAbs(0.3, 1e-9));
    CHECK(frame.at("problems").empty());
    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    REQUIRE(plan.at("frames").size() == 1);
    CHECK(plan.at("frames").at(0).at("wall") == "w1");
}

TEST_CASE("frame add refuses unknown walls and floors and bad values", "[cli][frame]") {
    Sample sample("frame-add-refused");
    sample.drawRoomSquare();
    CHECK(sample.run({"frame", "add"}).exitCode == kExitBadArguments);
    CHECK(errorCode(sample.run({"frame", "add", "--wall", "w99"})) == "not_found");
    CHECK(errorCode(sample.run({"frame", "add", "--wall", "w1", "--to-floor", "f9"})) == "not_found");
    CHECK(errorCode(sample.run({"frame", "add", "--wall", "w1", "--depth", "9"})) == "invalid_value");
    CHECK(errorCode(sample.run({"frame", "add", "--wall", "w1", "--start", "2", "--end", "1"})) == "invalid_value");
    CHECK(sample.run({"frame", "add", "--wall", "w1", "--side", "up"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"frame", "list"}).answer.at("result").at("frames").empty());
}

TEST_CASE("frame set, list and remove work as one step each", "[cli][frame]") {
    Sample sample("frame-set-list-remove");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"frame", "add", "--wall", "w1", "--start", "1", "--end", "3"}).exitCode == kExitOk);
    const auto set = sample.run({"frame", "set", "fr1", "--depth", "1", "--top", "off", "--side", "left"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK_THAT(set.answer.at("result").at("depth").get<double>(), WithinAbs(1.0, 1e-9));
    CHECK(set.answer.at("result").at("top") == false);
    CHECK(set.answer.at("result").at("side") == "left");
    CHECK_THAT(set.answer.at("result").at("end").get<double>(), WithinAbs(3.0, 1e-9));
    CHECK(sample.run({"frame", "set", "fr1"}).exitCode == kExitBadArguments);
    CHECK(errorCode(sample.run({"frame", "set", "fr9", "--depth", "1"})) == "not_found");
    CHECK(errorCode(sample.run({"frame", "set", "fr1", "--thickness", "9"})) == "invalid_value");

    REQUIRE(sample.run({"frame", "add", "--wall", "w1", "--start", "7", "--end", "9"}).exitCode == kExitOk);
    const auto listed = sample.run({"frame", "list"});
    REQUIRE(listed.exitCode == kExitOk);
    const auto& frames = listed.answer.at("result").at("frames");
    REQUIRE(frames.size() == 2);
    CHECK(frames.at(0).at("problems").empty());
    REQUIRE(frames.at(1).at("problems").size() == 1);
    CHECK(frames.at(1).at("problems").at(0).at("code") == "frame_outside_wall");

    const auto removed = sample.run({"frame", "remove", "fr1"});
    REQUIRE(removed.exitCode == kExitOk);
    CHECK(removed.answer.at("result").at("removed") == "fr1");
    CHECK(errorCode(sample.run({"frame", "remove", "fr1"})) == "not_found");
    CHECK(sample.run({"frame", "list"}).answer.at("result").at("frames").size() == 1);
}
