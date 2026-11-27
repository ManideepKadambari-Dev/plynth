#include "SampleProject.h"

#include <plynth/cli/Cli.h>
#include <plynth/cli/Words.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <set>
#include <string>
#include <vector>

using plynth::cli::kExitBadArguments;
using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::readFile;
using plynth::cli::testing::runChecked;
using plynth::cli::testing::Sample;

namespace {

// A project of one floor 8 by 6 m outside under a 45 degree gable whose ridge runs along x at plan y 3, as the
// core's dormer tests use.
struct GableHouse {
    explicit GableHouse(const std::string& name) : sample(name) {
        REQUIRE(sample.run({"scale", "set", "--pixels-per-metre", "100"}).exitCode == kExitOk);
        REQUIRE(sample.draw({"--from-x", "0.1", "--from-y", "0.1", "--to-x", "7.9", "--to-y", "0.1", "--thickness", "0.2"})
                    .exitCode == kExitOk);
        REQUIRE(sample.draw({"--from", "p2", "--to-x", "7.9", "--to-y", "5.9", "--thickness", "0.2"}).exitCode == kExitOk);
        REQUIRE(sample.draw({"--from", "p3", "--to-x", "0.1", "--to-y", "5.9", "--thickness", "0.2"}).exitCode == kExitOk);
        REQUIRE(sample.draw({"--from", "p4", "--to", "p1", "--thickness", "0.2"}).exitCode == kExitOk);
        REQUIRE(sample.run({"room", "add", "--x", "4", "--y", "3", "--type", "living"}).exitCode == kExitOk);
        REQUIRE(sample.run({"roof", "set", "default", "--type", "gable", "--pitch", "45", "--direction", "0",
                            "--overhang", "0.3"})
                    .exitCode == kExitOk);
    }

    // Adds the gable dormer of the core tests at (x, y): 1.6 m wide, 2.2 m deep, its own roof at 30 degrees.
    plynth::cli::testing::Outcome addGable(const std::string& x, const std::string& y) const {
        return sample.run({"dormer", "add", "--floor", "f1", "--x", x, "--y", y, "--kind", "gable", "--width", "1.6",
                           "--depth", "2.2", "--pitch", "30", "--window-width", "0.9", "--window-height", "1",
                           "--window-sill", "0.2"});
    }

    Sample sample;
};

// One dormer as plan.json writes it.
nlohmann::json dormerJson(const std::string& id, double x, double y, const std::string& type, double depth,
                          double pitch) {
    return {{"id", id},           {"x", x},
            {"y", y},             {"type", type},
            {"width", 1.6},       {"depth", depth},
            {"pitch", pitch},     {"window_width", 0.9},
            {"window_height", 1.0}, {"window_sill", 0.2},
            {"material", nullptr}, {"roof_material", nullptr}};
}

}

TEST_CASE("dormer add puts a gable dormer on the roof and answers with its entry", "[cli][dormer]") {
    GableHouse house("dormer-add");
    const auto added = house.addGable("4", "5.5");
    REQUIRE(added.exitCode == kExitOk);
    const auto& entry = added.answer.at("result");
    CHECK(entry.at("id") == "dm1");
    CHECK(entry.at("floor") == "f1");
    CHECK(entry.at("kind") == "gable");
    CHECK(entry.at("x") == 4.0);
    CHECK(entry.at("y") == 5.5);
    CHECK(entry.at("width") == 1.6);
    CHECK(entry.at("depth") == 2.2);
    CHECK(entry.at("pitch") == 30.0);
    CHECK(entry.at("window_width") == 0.9);
    CHECK(entry.at("window_height") == 1.0);
    CHECK(entry.at("window_sill") == 0.2);
    CHECK(entry.at("material").is_null());
    CHECK(entry.at("roof_material").is_null());
    CHECK(entry.at("fits") == true);
    CHECK(entry.at("problem").is_null());
    CHECK(entry.at("roof").at("index") == 0);
    CHECK(entry.at("roof").at("section").is_null());
    CHECK(std::abs(entry.at("front").at(0).get<double>() - 4.0) < 1e-3);
    CHECK(std::abs(entry.at("front").at(1).get<double>() - 5.5) < 1e-3);
    CHECK(entry.at("facing").at(1).get<double>() > 0.9);
    CHECK(entry.at("foot_z").get<double>() > 0.0);
    REQUIRE(entry.at("footprint").size() == 5);
    double backmost = 10.0;
    for (const auto& point : entry.at("footprint")) {
        backmost = std::min(backmost, point.at(1).get<double>());
    }
    CHECK(std::abs(backmost - 3.3) < 1e-3);

    const auto plan = nlohmann::json::parse(readFile(house.sample.folder / "plan.json"));
    REQUIRE(plan.at("floors").at(0).at("dormers").size() == 1);
    CHECK(plan.at("floors").at(0).at("dormers").at(0).at("type") == "gable");
}

TEST_CASE("dormer add takes a shed dormer on the other slope and the defaults", "[cli][dormer]") {
    GableHouse house("dormer-shed");
    const auto shed = house.sample.run({"dormer", "add", "--x", "4", "--y", "0.5", "--kind", "shed", "--depth", "2.2",
                                        "--pitch", "10"});
    REQUIRE(shed.exitCode == kExitOk);
    CHECK(shed.answer.at("result").at("kind") == "shed");
    CHECK(shed.answer.at("result").at("width") == 1.6);
    CHECK(shed.answer.at("result").at("facing").at(1).get<double>() < -0.9);
    CHECK(shed.answer.at("result").at("fits") == true);
}

TEST_CASE("dormer add refuses a dormer that breaks a rule or does not fit, and changes nothing", "[cli][dormer]") {
    GableHouse house("dormer-refuse");
    REQUIRE(house.addGable("4", "5.5").exitCode == kExitOk);
    const auto before = readFile(house.sample.folder / "plan.json");

    const auto offRoof = house.addGable("20", "20");
    CHECK(offRoof.exitCode == kExitFailed);
    CHECK(errorCode(offRoof) == "invalid_value");

    const auto over = house.addGable("4.5", "5.5");
    CHECK(errorCode(over) == "invalid_value");
    CHECK(over.answer.at("error").at("message") == "The dormer would overlap dormer dm1.");

    CHECK(errorCode(house.sample.run({"dormer", "add", "--x", "6.2", "--y", "5.5", "--depth", "3.5"})) ==
          "invalid_value");
    CHECK(errorCode(house.sample.run({"dormer", "add", "--x", "6.2", "--y", "5.5", "--depth", "2.2", "--kind",
                                      "eyebrow"})) == "invalid_value");
    CHECK(errorCode(house.sample.run({"dormer", "add", "--x", "6.2", "--y", "5.5", "--width", "0.2"})) ==
          "invalid_value");
    CHECK(errorCode(house.sample.run({"dormer", "add", "--x", "6.2", "--y", "5.5", "--pitch", "80"})) ==
          "invalid_value");
    CHECK(errorCode(house.sample.run({"dormer", "add", "--floor", "f9", "--x", "6.2", "--y", "5.5"})) == "not_found");
    CHECK(house.sample.run({"dormer", "add", "--y", "5.5"}).exitCode == kExitBadArguments);
    CHECK(house.sample.run({"dormer", "add", "--x", "6.2", "--y", "5.5", "--material", "Not An Id"}).exitCode !=
          kExitOk);
    CHECK(readFile(house.sample.folder / "plan.json") == before);

    const auto beside = house.addGable("6.2", "5.5");
    REQUIRE(beside.exitCode == kExitOk);
    CHECK(beside.answer.at("result").at("id") == "dm2");
}

TEST_CASE("dormer set changes the values given and keeps the rest", "[cli][dormer]") {
    GableHouse house("dormer-set");
    REQUIRE(house.addGable("4", "5.5").exitCode == kExitOk);
    const auto changed = house.sample.run({"dormer", "set", "dm1", "--kind", "shed", "--pitch", "10"});
    REQUIRE(changed.exitCode == kExitOk);
    const auto& entry = changed.answer.at("result");
    CHECK(entry.at("id") == "dm1");
    CHECK(entry.at("kind") == "shed");
    CHECK(entry.at("pitch") == 10.0);
    CHECK(entry.at("depth") == 2.2);
    CHECK(entry.at("x") == 4.0);
    CHECK(entry.at("fits") == true);

    const auto moved = house.sample.run({"dormer", "set", "dm1", "--x", "3.9"});
    REQUIRE(moved.exitCode == kExitOk);
    CHECK(moved.answer.at("result").at("x") == 3.9);
    CHECK(moved.answer.at("result").at("kind") == "shed");
}

TEST_CASE("dormer set refuses unknown ids, no option and values that do not fit", "[cli][dormer]") {
    GableHouse house("dormer-set-refuse");
    REQUIRE(house.addGable("4", "5.5").exitCode == kExitOk);
    REQUIRE(house.addGable("6.2", "5.5").exitCode == kExitOk);
    const auto before = readFile(house.sample.folder / "plan.json");
    CHECK(errorCode(house.sample.run({"dormer", "set", "dm9", "--x", "4"})) == "not_found");
    CHECK(house.sample.run({"dormer", "set", "dm1"}).exitCode == kExitBadArguments);
    CHECK(errorCode(house.sample.run({"dormer", "set", "dm1", "--depth", "3.5"})) == "invalid_value");
    CHECK(errorCode(house.sample.run({"dormer", "set", "dm1", "--window-height", "2.5"})) == "invalid_value");
    CHECK(errorCode(house.sample.run({"dormer", "set", "dm2", "--x", "4.5"})) == "invalid_value");
    CHECK(house.sample.run({"dormer", "set"}).exitCode == kExitBadArguments);
    CHECK(readFile(house.sample.folder / "plan.json") == before);
}

TEST_CASE("dormer remove takes a dormer out and refuses an unknown one", "[cli][dormer]") {
    GableHouse house("dormer-remove");
    REQUIRE(house.addGable("4", "5.5").exitCode == kExitOk);
    const auto removed = house.sample.run({"dormer", "remove", "dm1"});
    REQUIRE(removed.exitCode == kExitOk);
    CHECK(removed.answer.at("result").at("removed") == "dm1");
    CHECK(house.sample.run({"dormer", "list"}).answer.at("result").at("dormers").empty());
    CHECK(errorCode(house.sample.run({"dormer", "remove", "dm1"})) == "not_found");
    CHECK(house.sample.run({"dormer", "remove"}).exitCode == kExitBadArguments);
}

TEST_CASE("dormer list shows every dormer, and one that lost its roof stays with a problem", "[cli][dormer]") {
    GableHouse house("dormer-list");
    REQUIRE(house.addGable("4", "5.5").exitCode == kExitOk);
    const auto list = house.sample.run({"dormer", "list"});
    REQUIRE(list.exitCode == kExitOk);
    REQUIRE(list.answer.at("result").at("dormers").size() == 1);
    CHECK(list.answer.at("result").at("dormers").at(0).at("id") == "dm1");
    CHECK(list.answer.at("result").at("problems") == 0);
    CHECK(house.sample.run({"dormer", "list", "--floor", "f1"}).answer.at("result").at("dormers").size() == 1);
    CHECK(errorCode(house.sample.run({"dormer", "list", "--floor", "f9"})) == "not_found");

    REQUIRE(house.sample.run({"roof", "set", "default", "--type", "flat"}).exitCode == kExitOk);
    const auto flat = house.sample.run({"dormer", "list"});
    REQUIRE(flat.exitCode == kExitOk);
    const auto& entry = flat.answer.at("result").at("dormers").at(0);
    CHECK(entry.at("fits") == false);
    CHECK(entry.at("problem").is_string());
    CHECK(entry.at("roof").is_null());
    CHECK(flat.answer.at("result").at("problems") == 1);
}

TEST_CASE("build --check lists the five dormer problem codes", "[cli][dormer][build]") {
    GableHouse house("dormer-check");
    const auto planFile = house.sample.folder / "plan.json";
    nlohmann::json plan = nlohmann::json::parse(readFile(planFile));
    nlohmann::json& dormers = plan.at("floors").at(0).at("dormers");
    dormers.push_back(dormerJson("dm1", 4.0, 5.5, "gable", 2.2, 30.0));
    dormers.push_back(dormerJson("dm2", 4.5, 5.5, "gable", 2.2, 30.0));
    dormers.push_back(dormerJson("dm3", 4.0, 0.5, "eyebrow", 2.2, 30.0));
    dormers.push_back(dormerJson("dm4", 20.0, 20.0, "gable", 2.2, 30.0));
    dormers.push_back(dormerJson("dm5", 4.0, 0.5, "shed", 2.2, 50.0));
    dormers.push_back(dormerJson("dm6", 1.5, 5.5, "gable", 3.5, 30.0));
    std::ofstream(planFile, std::ios::binary | std::ios::trunc) << plan.dump(2);

    const auto checked = house.sample.run({"build", "--check"});
    REQUIRE(checked.exitCode == kExitOk);
    std::set<std::string> codes;
    std::vector<std::string> objects;
    for (const auto& problem : checked.answer.at("result").at("problems")) {
        const std::string code = problem.at("code").get<std::string>();
        if (code.rfind("dormer_", 0) != 0) {
            continue;
        }
        CHECK(problem.at("severity") == "error");
        codes.insert(code);
        objects.push_back(problem.at("object").get<std::string>());
    }
    CHECK(codes == std::set<std::string>{"dormer_type_unknown", "dormer_not_on_roof", "dormer_window_too_big",
                                         "dormer_too_big", "dormer_overlap"});
    std::sort(objects.begin(), objects.end());
    CHECK(objects == std::vector<std::string>{"dm2", "dm3", "dm4", "dm5", "dm6"});

    const auto list = house.sample.run({"dormer", "list"});
    REQUIRE(list.exitCode == kExitOk);
    CHECK(list.answer.at("result").at("dormers").size() == 6);
}

TEST_CASE("help lists the dormer commands and dormer is a command word", "[cli][dormer]") {
    CHECK(plynth::cli::isCommandWord("dormer"));
    const auto help = runChecked({"help"});
    REQUIRE(help.exitCode == kExitOk);
    const std::string text = help.answer.dump();
    for (const char* name : {"dormer add", "dormer set", "dormer remove", "dormer list"}) {
        CHECK(text.find(name) != std::string::npos);
    }
}
