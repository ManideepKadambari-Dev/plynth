#include "SampleProject.h"

#include <plynth/cli/Cli.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <string>

using Catch::Matchers::WithinAbs;
using plynth::cli::kExitBadArguments;
using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::readFile;
using plynth::cli::testing::Sample;

TEST_CASE("pergola add makes a pergola with the defaults and saves it", "[cli][pergolas]") {
    Sample sample("pergola-add");
    sample.drawRoomSquare();
    const auto added = sample.run({"pergola", "add", "--points", "7,3 11,3 11,6 7,6"});
    REQUIRE(added.exitCode == kExitOk);
    CHECK(added.answer.at("command") == "pergola add");
    const auto& pergola = added.answer.at("result");
    CHECK(pergola.at("id") == "pg1");
    CHECK(pergola.at("floor") == "f1");
    CHECK(pergola.at("post_shape") == "square");
    CHECK_THAT(pergola.at("height").get<double>(), WithinAbs(2.6, 1e-9));
    CHECK(pergola.at("direction").is_null());
    CHECK_THAT(pergola.at("direction_used").get<double>(), WithinAbs(90.0, 1e-6));
    CHECK(pergola.at("outline").size() == 4);
    CHECK(pergola.at("posts") == 6);
    CHECK(pergola.at("ledger_edges") == 0);
    CHECK(pergola.at("rafters") == 10);
    CHECK(pergola.at("battens") == 0);
    CHECK(pergola.at("problems").empty());

    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    const auto& saved = plan.at("floors").at(0).at("pergolas");
    REQUIRE(saved.size() == 1);
    CHECK(saved.at(0).at("post_shape") == "square");
}

TEST_CASE("pergola add takes sizes, a direction and battens", "[cli][pergolas]") {
    Sample sample("pergola-add-options");
    sample.drawRoomSquare();
    const auto added = sample.run({"pergola", "add", "--points", "7,3", "11,3", "11,6", "7,6", "--height", "3",
                                   "--direction", "0", "--post-shape", "round", "--post-width", "0.2", "--beam-depth", "0.25",
                                   "--rafter-spacing", "0.5", "--slat-spacing", "0.3"});
    REQUIRE(added.exitCode == kExitOk);
    const auto& pergola = added.answer.at("result");
    CHECK(pergola.at("post_shape") == "round");
    CHECK_THAT(pergola.at("direction").get<double>(), WithinAbs(0.0, 1e-9));
    CHECK_THAT(pergola.at("beam_depth").get<double>(), WithinAbs(0.25, 1e-9));
    CHECK(pergola.at("battens").get<int>() > 0);
}

TEST_CASE("pergola add refuses missing outlines and bad values", "[cli][pergolas]") {
    Sample sample("pergola-add-refused");
    sample.drawRoomSquare();
    CHECK(sample.run({"pergola", "add"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"pergola", "add", "--points", "7,3 abc"}).exitCode == kExitBadArguments);
    CHECK(errorCode(sample.run({"pergola", "add", "--points", "7,3 11,3"})) == "invalid_value");
    CHECK(errorCode(sample.run({"pergola", "add", "--points", "7,3 11,3 11,6", "--post-shape", "spiral"})) == "invalid_value");
    CHECK(errorCode(sample.run({"pergola", "add", "--points", "7,3 11,3 11,6", "--height", "20"})) == "invalid_value");
    CHECK(errorCode(sample.run({"pergola", "add", "--points", "7,3 11,3 11,6", "--floor", "f9"})) == "not_found");
    CHECK(sample.run({"pergola", "add", "--points", "7,3 11,3 11,6", "--direction", "up"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"pergola", "list"}).answer.at("result").at("pergolas").empty());
}

TEST_CASE("pergola set changes some values, list shows them and remove takes the pergola away", "[cli][pergolas]") {
    Sample sample("pergola-set-list-remove");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"pergola", "add", "--points", "7,3 11,3 11,6 7,6"}).exitCode == kExitOk);
    const auto set = sample.run({"pergola", "set", "pg1", "--height", "2.8", "--direction", "30"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK_THAT(set.answer.at("result").at("height").get<double>(), WithinAbs(2.8, 1e-9));
    CHECK_THAT(set.answer.at("result").at("direction").get<double>(), WithinAbs(30.0, 1e-9));
    CHECK(set.answer.at("result").at("outline").size() == 4);
    const auto cleared = sample.run({"pergola", "set", "pg1", "--direction", "auto"});
    REQUIRE(cleared.exitCode == kExitOk);
    CHECK(cleared.answer.at("result").at("direction").is_null());

    CHECK(sample.run({"pergola", "set", "pg1"}).exitCode == kExitBadArguments);
    CHECK(errorCode(sample.run({"pergola", "set", "pg9", "--height", "2"})) == "not_found");
    CHECK(errorCode(sample.run({"pergola", "set", "pg1", "--post-width", "9"})) == "invalid_value");

    const auto listed = sample.run({"pergola", "list"});
    REQUIRE(listed.exitCode == kExitOk);
    CHECK(listed.answer.at("result").at("pergolas").size() == 1);
    CHECK(sample.run({"pergola", "list", "--floor", "f9"}).exitCode == kExitFailed);

    const auto removed = sample.run({"pergola", "remove", "pg1"});
    REQUIRE(removed.exitCode == kExitOk);
    CHECK(removed.answer.at("result").at("removed") == "pg1");
    CHECK(errorCode(sample.run({"pergola", "remove", "pg1"})) == "not_found");
}

TEST_CASE("pergola add and set take a covering", "[cli][pergolas]") {
    Sample sample("pergola-covering");
    sample.drawRoomSquare();
    const auto added = sample.run({"pergola", "add", "--points", "7,3 11,3 11,6 7,6", "--covering", "glass"});
    REQUIRE(added.exitCode == kExitOk);
    CHECK(added.answer.at("result").at("covering") == "glass");
    CHECK(added.answer.at("result").at("battens") == 0);
    const auto slats = sample.run({"pergola", "set", "pg1", "--covering", "slats"});
    REQUIRE(slats.exitCode == kExitOk);
    CHECK(slats.answer.at("result").at("battens").get<int>() > 0);
    const auto none = sample.run({"pergola", "set", "pg1", "--covering", "none"});
    REQUIRE(none.exitCode == kExitOk);
    CHECK(none.answer.at("result").at("covering").is_null());
    CHECK(sample.run({"pergola", "set", "pg1", "--covering", "thatch"}).exitCode == kExitBadArguments);
}
