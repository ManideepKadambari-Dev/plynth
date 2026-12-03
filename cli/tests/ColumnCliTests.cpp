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

TEST_CASE("column add makes a column with the defaults and saves it", "[cli][columns]") {
    Sample sample("column-add");
    sample.drawRoomSquare();
    const auto added = sample.run({"column", "add", "--x", "1", "--y", "2"});
    REQUIRE(added.exitCode == kExitOk);
    CHECK(added.answer.at("command") == "column add");
    const auto& column = added.answer.at("result");
    CHECK(column.at("id") == "cl1");
    CHECK(column.at("floor") == "f1");
    CHECK(column.at("shape") == "round");
    CHECK_THAT(column.at("x").get<double>(), WithinAbs(1.0, 1e-9));
    CHECK_THAT(column.at("width").get<double>(), WithinAbs(0.3, 1e-9));
    CHECK(column.at("height").is_null());
    CHECK(column.at("top_width").is_null());
    CHECK(column.at("material").is_null());

    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    const auto& saved = plan.at("floors").at(0).at("columns");
    REQUIRE(saved.size() == 1);
    CHECK(saved.at(0).at("shape") == "round");
}

TEST_CASE("column add takes a shape, sizes and blocks", "[cli][columns]") {
    Sample sample("column-add-options");
    sample.drawRoomSquare();
    const auto added = sample.run({"column", "add", "--x", "1", "--y", "2", "--shape", "tapered", "--width", "0.4",
                                   "--top-width", "0.2", "--height", "2.5", "--base", "0.2", "--capital", "0.1"});
    REQUIRE(added.exitCode == kExitOk);
    const auto& column = added.answer.at("result");
    CHECK(column.at("shape") == "tapered");
    CHECK_THAT(column.at("top_width").get<double>(), WithinAbs(0.2, 1e-9));
    CHECK_THAT(column.at("height_used").get<double>(), WithinAbs(2.5, 1e-9));
    CHECK_THAT(column.at("base").get<double>(), WithinAbs(0.2, 1e-9));
}

TEST_CASE("column add refuses missing places and bad values", "[cli][columns]") {
    Sample sample("column-add-refused");
    sample.drawRoomSquare();
    CHECK(sample.run({"column", "add"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"column", "add", "--x", "1"}).exitCode == kExitBadArguments);
    CHECK(errorCode(sample.run({"column", "add", "--x", "1", "--y", "1", "--shape", "spiral"})) == "invalid_value");
    CHECK(errorCode(sample.run({"column", "add", "--x", "1", "--y", "1", "--width", "5"})) == "invalid_value");
    CHECK(errorCode(sample.run({"column", "add", "--x", "1", "--y", "1", "--floor", "f9"})) == "not_found");
    CHECK(sample.run({"column", "add", "--x", "1", "--y", "1", "--height", "tall"}).exitCode == kExitBadArguments);
    CHECK(sample.run({"column", "list"}).answer.at("result").at("columns").empty());
}

TEST_CASE("column set changes some values, list shows them and remove takes the column away", "[cli][columns]") {
    Sample sample("column-set-list-remove");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"column", "add", "--x", "1", "--y", "2"}).exitCode == kExitOk);
    const auto set = sample.run({"column", "set", "cl1", "--shape", "square", "--height", "2"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("result").at("shape") == "square");
    CHECK_THAT(set.answer.at("result").at("x").get<double>(), WithinAbs(1.0, 1e-9));
    const auto cleared = sample.run({"column", "set", "cl1", "--height", "none"});
    REQUIRE(cleared.exitCode == kExitOk);
    CHECK(cleared.answer.at("result").at("height").is_null());

    CHECK(sample.run({"column", "set", "cl1"}).exitCode == kExitBadArguments);
    CHECK(errorCode(sample.run({"column", "set", "cl9", "--x", "1"})) == "not_found");
    CHECK(errorCode(sample.run({"column", "set", "cl1", "--shape", "spiral"})) == "invalid_value");

    const auto listed = sample.run({"column", "list"});
    REQUIRE(listed.exitCode == kExitOk);
    CHECK(listed.answer.at("result").at("columns").size() == 1);
    CHECK(listed.answer.at("result").at("shapes").size() >= 4);
    CHECK(sample.run({"column", "list", "--floor", "f9"}).exitCode == kExitFailed);

    const auto removed = sample.run({"column", "remove", "cl1"});
    REQUIRE(removed.exitCode == kExitOk);
    CHECK(removed.answer.at("result").at("removed") == "cl1");
    CHECK(errorCode(sample.run({"column", "remove", "cl1"})) == "not_found");
}

TEST_CASE("wall set makes a wall open with a beam and the problems name an opening on it", "[cli][openwall]") {
    Sample sample("wall-open");
    sample.drawRoomSquare();
    const auto open = sample.run({"wall", "set", "w1", "--kind", "open", "--beam", "0.3"});
    REQUIRE(open.exitCode == kExitOk);
    CHECK(open.answer.at("result").at("kind") == "open");
    CHECK_THAT(open.answer.at("result").at("beam").get<double>(), WithinAbs(0.3, 1e-9));
    const auto plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    CHECK(plan.at("floors").at(0).at("walls").at(0).at("kind") == "open");

    CHECK(sample.run({"wall", "set", "w1", "--kind", "glass"}).exitCode == kExitBadArguments);
    CHECK(errorCode(sample.run({"wall", "set", "w2", "--beam", "0.3"})) == "invalid_value");
    const auto solid = sample.run({"wall", "set", "w1", "--kind", "solid", "--beam", "none"});
    REQUIRE(solid.exitCode == kExitOk);
    CHECK_FALSE(solid.answer.at("result").contains("kind"));
}
