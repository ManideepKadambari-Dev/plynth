#include "SampleProject.h"

#include <plynth/cli/Cli.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <nlohmann/json.hpp>

#include <fstream>
#include <string>
#include <vector>

using Catch::Matchers::WithinAbs;
using plynth::cli::kExitBadArguments;
using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::ids;
using plynth::cli::testing::readFile;
using plynth::cli::testing::Sample;
using plynth::cli::testing::utf8;

namespace {

// The room square (walls w1 to w4, room r1) with a window o1 on the top wall w1 and a deck dk1 beside it.
void drawHouse(const Sample& sample) {
    sample.drawRoomSquare();
    REQUIRE(sample.run({"opening", "add", "--wall", "w1", "--offset", "2", "--type", "window"}).exitCode == kExitOk);
    REQUIRE(sample.run({"deck", "add", "--points", "6,3", "8,3", "8,5", "6,5"}).exitCode == kExitOk);
}

// The ids of the objects in an objects answer, in order.
std::vector<std::string> objectIds(const nlohmann::json& result, const char* key = "objects") {
    std::vector<std::string> out;
    for (const auto& entry : result.at(key)) {
        out.push_back(entry.at("id").get<std::string>());
    }
    return out;
}

// The y of a point in the saved plan.
double pointY(const Sample& sample, const std::string& id) {
    const nlohmann::json plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    for (const auto& point : plan.at("floors").at(0).at("points")) {
        if (point.at("id") == id) {
            return point.at("y").get<double>();
        }
    }
    FAIL("no point " << id);
    return 0.0;
}

}

TEST_CASE("objects list names every object of a floor in order", "[cli][objects]") {
    Sample sample("objects-all");
    drawHouse(sample);
    const auto all = sample.run({"objects", "list", "--all"});
    INFO(all.text);
    REQUIRE(all.exitCode == kExitOk);
    CHECK(all.answer.at("command") == "objects list");
    const auto& result = all.answer.at("result");
    CHECK(result.at("count") == 7);
    CHECK(objectIds(result) == std::vector<std::string>{"w1", "w2", "w3", "w4", "r1", "o1", "dk1"});
    const auto& first = result.at("objects").at(0);
    CHECK(first.at("kind") == "wall");
    CHECK(first.at("floor") == "f1");
    CHECK(first.at("label") == "Wall");
    CHECK(result.at("objects").at(4).at("label") == "Living room");
    CHECK(result.at("objects").at(5).at("label") == "Window");
    CHECK(result.at("objects").at(6).at("label") == "Deck");
}

TEST_CASE("objects list takes ids or a rectangle", "[cli][objects]") {
    Sample sample("objects-rect");
    drawHouse(sample);
    const auto byRect = sample.run({"objects", "list", "--floor", "f1", "--rect", "0,2,6,4"});
    REQUIRE(byRect.exitCode == kExitOk);
    CHECK(objectIds(byRect.answer.at("result")) == std::vector<std::string>{"w1", "o1"});

    const auto byId = sample.run({"objects", "list", "--id", "dk1", "--id", "r1"});
    REQUIRE(byId.exitCode == kExitOk);
    CHECK(objectIds(byId.answer.at("result")) == std::vector<std::string>{"dk1", "r1"});

    const auto nothing = sample.run({"objects", "list", "--rect=-1,-1,0,0"});
    REQUIRE(nothing.exitCode == kExitOk);
    CHECK(nothing.answer.at("result").at("count") == 0);
}

TEST_CASE("objects commands refuse a choice that is missing, doubled or wrong", "[cli][objects]") {
    Sample sample("objects-bad");
    drawHouse(sample);
    const auto none = sample.run({"objects", "list"});
    CHECK(none.exitCode == kExitBadArguments);
    CHECK(errorCode(none) == "bad_arguments");
    const auto two = sample.run({"objects", "list", "--all", "--id", "w1"});
    CHECK(two.exitCode == kExitBadArguments);
    const auto badRect = sample.run({"objects", "list", "--rect", "1,2,3"});
    CHECK(badRect.exitCode == kExitBadArguments);
    const auto unknown = sample.run({"objects", "list", "--id", "zz9"});
    CHECK(unknown.exitCode == kExitFailed);
    CHECK(errorCode(unknown) == "not_found");
    const auto empty = sample.run({"objects", "move", "--rect=-1,-1,0,0", "--offset", "1,0"});
    CHECK(empty.exitCode == kExitFailed);
    CHECK(errorCode(empty) == "not_found");
    const auto badOffset = sample.run({"objects", "move", "--id", "w1", "--offset", "one,two"});
    CHECK(badOffset.exitCode == kExitBadArguments);
}

TEST_CASE("objects move shifts a wall and keeps the window on it", "[cli][objects]") {
    Sample sample("objects-move");
    drawHouse(sample);
    CHECK_THAT(pointY(sample, "p1"), WithinAbs(3.0, 1e-9));
    const auto moved = sample.run({"objects", "move", "--id", "w1", "--offset=0,-1"});
    INFO(moved.text);
    REQUIRE(moved.exitCode == kExitOk);
    CHECK(moved.answer.at("command") == "objects move");
    CHECK(moved.answer.at("result").at("count") == 1);
    CHECK(objectIds(moved.answer.at("result"), "moved") == std::vector<std::string>{"w1"});
    CHECK_THAT(pointY(sample, "p1"), WithinAbs(2.0, 1e-9));
    CHECK_THAT(pointY(sample, "p2"), WithinAbs(2.0, 1e-9));
    CHECK_THAT(pointY(sample, "p3"), WithinAbs(7.0, 1e-9));
}

TEST_CASE("objects move by a rectangle moves what is inside it", "[cli][objects]") {
    Sample sample("objects-move-rect");
    drawHouse(sample);
    const auto moved = sample.run({"objects", "move", "--rect", "0,0,9,9", "--offset", "1,1"});
    REQUIRE(moved.exitCode == kExitOk);
    CHECK_THAT(pointY(sample, "p1"), WithinAbs(4.0, 1e-9));
    CHECK_THAT(pointY(sample, "p4"), WithinAbs(8.0, 1e-9));
}

TEST_CASE("objects delete removes the chosen objects and what depends on them", "[cli][objects]") {
    Sample sample("objects-delete");
    drawHouse(sample);
    const auto one = sample.run({"objects", "delete", "--id", "o1"});
    INFO(one.text);
    REQUIRE(one.exitCode == kExitOk);
    CHECK(one.answer.at("result").at("removed").at("openings") == nlohmann::json::array({"o1"}));
    const auto left = sample.run({"objects", "list", "--all"});
    CHECK(objectIds(left.answer.at("result")) == std::vector<std::string>{"w1", "w2", "w3", "w4", "r1", "dk1"});

    const auto everything = sample.run({"objects", "delete", "--rect", "0,0,10,10"});
    REQUIRE(everything.exitCode == kExitOk);
    const auto after = sample.run({"objects", "list", "--all"});
    CHECK(after.answer.at("result").at("count") == 0);
}

TEST_CASE("objects copy prints a clip and writes one to a file", "[cli][objects]") {
    Sample sample("objects-copy");
    drawHouse(sample);
    const auto printed = sample.run({"objects", "copy", "--id", "o1"});
    INFO(printed.text);
    REQUIRE(printed.exitCode == kExitOk);
    const auto& result = printed.answer.at("result");
    CHECK(result.at("from_floor") == "f1");
    CHECK(result.at("anchors") == nlohmann::json::array({"p1", "p2", "w1"}));
    CHECK(result.at("clip").at("format") == "plynth-clip");
    CHECK(result.at("clip").at("version") == 1);

    const std::string file = utf8(sample.temp.path() / "clip.json");
    const auto written = sample.run({"objects", "copy", "--rect", "0,0,10,10", "--out", file});
    REQUIRE(written.exitCode == kExitOk);
    CHECK_FALSE(written.answer.at("result").contains("clip"));
    const nlohmann::json clip = nlohmann::json::parse(readFile(sample.temp.path() / "clip.json"));
    CHECK(clip.at("format") == "plynth-clip");
    CHECK(clip.at("anchors").empty());
}

TEST_CASE("a clip pastes into another project", "[cli][objects]") {
    Sample source("objects-paste-source");
    drawHouse(source);
    const std::string file = utf8(source.temp.path() / "clip.json");
    REQUIRE(source.run({"objects", "copy", "--rect", "0,0,10,10", "--out", file}).exitCode == kExitOk);

    Sample target("objects-paste-target");
    const auto pasted = target.run({"objects", "paste", "--clip", file});
    INFO(pasted.text);
    REQUIRE(pasted.exitCode == kExitOk);
    const auto& result = pasted.answer.at("result");
    CHECK(result.at("count") == 11);
    CHECK(result.at("skipped").empty());
    CHECK(result.at("offset") == nlohmann::json::array({0.0, 0.0}));
    const auto list = target.run({"objects", "list", "--all"});
    CHECK(list.answer.at("result").at("count") == 7);
}

TEST_CASE("a clip pasted into the project it came from is moved half a metre", "[cli][objects]") {
    Sample sample("objects-paste-same");
    drawHouse(sample);
    const std::string file = utf8(sample.temp.path() / "clip.json");
    REQUIRE(sample.run({"objects", "copy", "--id", "o1", "--out", file}).exitCode == kExitOk);
    const auto pasted = sample.run({"objects", "paste", "--clip", file});
    INFO(pasted.text);
    REQUIRE(pasted.exitCode == kExitOk);
    CHECK(pasted.answer.at("result").at("offset") == nlohmann::json::array({0.5, 0.5}));
    CHECK(pasted.answer.at("result").at("count") == 1);
    CHECK(pasted.answer.at("result").at("pasted").at(0).at("kind") == "opening");
    CHECK(sample.run({"objects", "list", "--all"}).answer.at("result").at("count") == 8);

    const auto still = sample.run({"objects", "paste", "--clip", file, "--offset=0,0"});
    REQUIRE(still.exitCode == kExitOk);
    CHECK(still.answer.at("result").at("offset") == nlohmann::json::array({0.0, 0.0}));
}

TEST_CASE("paste refuses a missing file, bad text and a newer clip", "[cli][objects]") {
    Sample sample("objects-paste-bad");
    drawHouse(sample);
    const std::string missing = utf8(sample.temp.path() / "none.json");
    const auto noFile = sample.run({"objects", "paste", "--clip", missing});
    CHECK(noFile.exitCode == kExitFailed);
    CHECK(errorCode(noFile) == "cannot_read");

    const auto junk = sample.temp.path() / "junk.json";
    {
        std::ofstream out(junk, std::ios::binary);
        out << "not json";
    }
    const auto bad = sample.run({"objects", "paste", "--clip", utf8(junk)});
    CHECK(bad.exitCode == kExitFailed);
    CHECK(errorCode(bad) == "bad_file");

    const std::string file = utf8(sample.temp.path() / "clip.json");
    REQUIRE(sample.run({"objects", "copy", "--id", "w1", "--out", file}).exitCode == kExitOk);
    nlohmann::json clip = nlohmann::json::parse(readFile(sample.temp.path() / "clip.json"));
    clip["version"] = 2;
    const auto newer = sample.temp.path() / "newer.json";
    {
        std::ofstream out(newer, std::ios::binary);
        out << clip.dump();
    }
    const auto refused = sample.run({"objects", "paste", "--clip", utf8(newer)});
    CHECK(refused.exitCode == kExitFailed);
    CHECK(errorCode(refused) == "unsupported_version");
}

TEST_CASE("objects duplicate copies on the same floor", "[cli][objects]") {
    Sample sample("objects-duplicate");
    drawHouse(sample);
    const auto copy = sample.run({"objects", "duplicate", "--id", "dk1"});
    INFO(copy.text);
    REQUIRE(copy.exitCode == kExitOk);
    CHECK(copy.answer.at("command") == "objects duplicate");
    CHECK(copy.answer.at("result").at("offset") == nlohmann::json::array({0.5, 0.5}));
    CHECK(copy.answer.at("result").at("count") == 1);
    CHECK(sample.run({"objects", "list", "--all"}).answer.at("result").at("count") == 8);

    const auto moved = sample.run({"objects", "duplicate", "--id", "dk1", "--offset=2,0"});
    REQUIRE(moved.exitCode == kExitOk);
    CHECK(moved.answer.at("result").at("offset") == nlohmann::json::array({2.0, 0.0}));
}

TEST_CASE("select list and select set take a rectangle", "[cli][objects]") {
    Sample sample("objects-select");
    drawHouse(sample);
    const auto walls = sample.run({"select", "list", "--kind", "wall", "--rect", "0,2,6,4"});
    REQUIRE(walls.exitCode == kExitOk);
    std::vector<std::string> partIds;
    for (const auto& part : walls.answer.at("result").at("parts")) {
        partIds.push_back(part.at("id").get<std::string>());
    }
    CHECK(partIds == std::vector<std::string>{"w1"});

    const auto windows = sample.run({"select", "list", "--kind", "opening", "--rect", "0,2,6,4"});
    REQUIRE(windows.exitCode == kExitOk);
    CHECK(windows.answer.at("result").at("count") == 1);

    const auto none = sample.run({"select", "list", "--kind", "wall", "--rect=-1,-1,0,0"});
    REQUIRE(none.exitCode == kExitOk);
    CHECK(none.answer.at("result").at("count") == 0);

    const auto set = sample.run({"select", "set", "--kind", "wall", "--rect", "0,2,6,4", "--thickness", "0.3"});
    INFO(set.text);
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("result").at("count") == 1);
    const auto all = sample.run({"select", "list", "--kind", "wall"});
    for (const auto& part : all.answer.at("result").at("parts")) {
        if (part.at("id") == "w1") {
            CHECK_THAT(part.at("thickness").get<double>(), WithinAbs(0.3, 1e-9));
        } else {
            CHECK(part.at("thickness").get<double>() != 0.3);
        }
    }

    const auto nothing = sample.run({"select", "set", "--kind", "wall", "--rect=-1,-1,0,0", "--thickness", "0.4"});
    CHECK(nothing.exitCode == kExitFailed);
    CHECK(errorCode(nothing) == "not_found");
    const auto badRect = sample.run({"select", "list", "--kind", "wall", "--rect", "1,2"});
    CHECK(badRect.exitCode == kExitBadArguments);
}
