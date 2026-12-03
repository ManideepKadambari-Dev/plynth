#include "SampleProject.h"
#include "SettingsGuard.h"

#include <plynth/cli/Cli.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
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

// Runs bay add on the north wall w1 of the sample room, with extra options.
plynth::cli::testing::Outcome addBay(const Sample& sample, const std::vector<std::string>& extra = {}) {
    std::vector<std::string> args = {"bay", "add", "--wall", "w1"};
    args.insert(args.end(), extra.begin(), extra.end());
    return sample.run(args);
}

}

TEST_CASE("bay add makes a bay window with the defaults in the middle of the wall and saves it", "[cli][bay]") {
    Sample sample("bay-add");
    sample.drawRoomSquare();
    const auto added = addBay(sample);
    REQUIRE(added.exitCode == kExitOk);
    CHECK(added.answer.at("command") == "bay add");
    const auto& bay = added.answer.at("result");
    CHECK(bay.at("id") == "bw1");
    CHECK(bay.at("floor") == "f1");
    CHECK(bay.at("wall") == "w1");
    CHECK_THAT(bay.at("offset").get<double>(), WithinAbs(2.0, 1e-9));
    CHECK_THAT(bay.at("width").get<double>(), WithinAbs(2.4, 1e-9));
    CHECK_THAT(bay.at("projection").get<double>(), WithinAbs(0.8, 1e-9));
    CHECK(bay.at("shape") == "canted");
    CHECK_THAT(bay.at("angle").get<double>(), WithinAbs(45.0, 1e-9));
    CHECK(bay.at("to_floor").is_null());
    CHECK(bay.at("roof") == "hip");
    CHECK(bay.at("asset").is_null());
    CHECK(bay.at("material").is_null());
    CHECK(bay.at("problems").is_array());

    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    const auto& saved = plan.at("floors").at(0).at("bay_windows");
    REQUIRE(saved.size() == 1);
    CHECK(saved.at(0).at("wall") == "w1");
    CHECK(saved.at(0).at("shape") == "canted");
}

TEST_CASE("bay add takes a shape, size and roof", "[cli][bay]") {
    Sample sample("bay-add-options");
    sample.drawRoomSquare();
    const auto added = addBay(sample, {"--shape", "box", "--width", "2", "--projection", "1", "--roof", "flat", "--sill", "0.6",
                                       "--height", "1.4", "--side", "left"});
    REQUIRE(added.exitCode == kExitOk);
    const auto& bay = added.answer.at("result");
    CHECK(bay.at("shape") == "box");
    CHECK_THAT(bay.at("width").get<double>(), WithinAbs(2.0, 1e-9));
    CHECK_THAT(bay.at("projection").get<double>(), WithinAbs(1.0, 1e-9));
    CHECK(bay.at("roof") == "flat");
    CHECK_THAT(bay.at("sill").get<double>(), WithinAbs(0.6, 1e-9));
    CHECK_THAT(bay.at("height").get<double>(), WithinAbs(1.4, 1e-9));
    CHECK(bay.at("side") == "left");
}

TEST_CASE("bay add refuses a missing or unknown wall, floor, shape, a stray angle and bad values", "[cli][bay]") {
    Sample sample("bay-add-refused");
    sample.drawRoomSquare();
    CHECK(sample.run({"bay", "add"}).exitCode == kExitBadArguments);
    const auto unknown = sample.run({"bay", "add", "--wall", "w99"});
    CHECK(unknown.exitCode == kExitFailed);
    CHECK(errorCode(unknown) == "not_found");
    CHECK(errorCode(addBay(sample, {"--floor", "f9"})) == "not_found");
    CHECK(errorCode(addBay(sample, {"--shape", "spinning"})) == "invalid_value");
    CHECK(errorCode(addBay(sample, {"--projection", "9"})) == "invalid_value");
    CHECK(errorCode(addBay(sample, {"--roof", "no_such_roof"})) == "invalid_value");
    CHECK(addBay(sample, {"--shape", "box", "--angle", "30"}).exitCode == kExitBadArguments);
    CHECK(addBay(sample, {"--side", "up"}).exitCode == kExitBadArguments);
    const auto listed = sample.run({"bay", "list"});
    REQUIRE(listed.exitCode == kExitOk);
    CHECK(listed.answer.at("result").at("bays").empty());
}

TEST_CASE("bay add and set refuse an asset when there is no library", "[cli][bay]") {
    plynth::cli::testing::GuardedSettingsReset reset;
    Sample sample("bay-asset-no-library");
    sample.drawRoomSquare();
    CHECK(errorCode(addBay(sample, {"--asset", "bay_unit"})) == "no_library");
    REQUIRE(addBay(sample).exitCode == kExitOk);
    CHECK(errorCode(sample.run({"bay", "set", "bw1", "--asset", "bay_unit"})) == "no_library");
    CHECK(sample.run({"bay", "list"}).answer.at("result").at("bays").size() == 1);
}

TEST_CASE("bay set changes some values and keeps the rest", "[cli][bay]") {
    Sample sample("bay-set");
    sample.drawRoomSquare();
    REQUIRE(addBay(sample, {"--side", "left"}).exitCode == kExitOk);
    const auto set = sample.run({"bay", "set", "bw1", "--projection", "1.2", "--shape", "bow", "--pitch", "20"});
    REQUIRE(set.exitCode == kExitOk);
    const auto& bay = set.answer.at("result");
    CHECK_THAT(bay.at("projection").get<double>(), WithinAbs(1.2, 1e-9));
    CHECK(bay.at("shape") == "bow");
    CHECK_THAT(bay.at("pitch").get<double>(), WithinAbs(20.0, 1e-9));
    CHECK_THAT(bay.at("width").get<double>(), WithinAbs(2.4, 1e-9));
    CHECK(bay.at("side") == "left");

    const auto autoSide = sample.run({"bay", "set", "bw1", "--side", "auto", "--to-floor", "none", "--material", "none"});
    REQUIRE(autoSide.exitCode == kExitOk);
    CHECK(autoSide.answer.at("result").at("side").is_null());
    CHECK(autoSide.answer.at("result").at("to_floor").is_null());

    CHECK(sample.run({"bay", "set", "bw1"}).exitCode == kExitBadArguments);
    CHECK(errorCode(sample.run({"bay", "set", "bw9", "--width", "2"})) == "not_found");
    CHECK(errorCode(sample.run({"bay", "set", "bw1", "--wall", "w99"})) == "not_found");
    CHECK(errorCode(sample.run({"bay", "set", "bw1", "--width", "20"})) == "invalid_value");
    CHECK(sample.run({"bay", "set", "bw1", "--shape", "box", "--angle", "30"}).exitCode == kExitBadArguments);
}

TEST_CASE("bay list, shapes and remove", "[cli][bay]") {
    Sample sample("bay-list-remove");
    sample.drawRoomSquare();
    REQUIRE(addBay(sample, {"--shape", "box", "--width", "1.4", "--offset", "1.3"}).exitCode == kExitOk);
    REQUIRE(addBay(sample, {"--shape", "box", "--width", "1", "--offset", "3.0"}).exitCode == kExitOk);
    const auto listed = sample.run({"bay", "list"});
    REQUIRE(listed.exitCode == kExitOk);
    REQUIRE(listed.answer.at("result").at("bays").size() == 2);
    CHECK(sample.run({"bay", "list", "--floor", "f9"}).exitCode == kExitFailed);
    CHECK(sample.run({"bay", "list", "--floor", "f1"}).answer.at("result").at("bays").size() == 2);

    plynth::cli::testing::TempFolder temp("bay-shapes");
    const auto shapes = plynth::cli::testing::runChecked({"bay", "shapes"}, temp.path());
    REQUIRE(shapes.exitCode == kExitOk);
    std::vector<std::string> ids;
    for (const auto& shape : shapes.answer.at("result").at("shapes")) {
        ids.push_back(shape.at("id").get<std::string>());
        if (shape.at("id") == "canted") CHECK(shape.at("uses_angle") == true);
        if (shape.at("id") == "box") CHECK(shape.at("uses_angle") == false);
    }
    for (const char* id : {"bow", "box", "canted"}) CHECK(std::find(ids.begin(), ids.end(), id) != ids.end());

    const auto removed = sample.run({"bay", "remove", "bw1"});
    REQUIRE(removed.exitCode == kExitOk);
    CHECK(removed.answer.at("result").at("removed") == "bw1");
    CHECK(errorCode(sample.run({"bay", "remove", "bw1"})) == "not_found");
    CHECK(sample.run({"bay", "list"}).answer.at("result").at("bays").size() == 1);
}
