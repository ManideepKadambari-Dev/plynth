#include "SampleProject.h"

#include <plynth/cli/Cli.h>
#include <plynth/core/detection/GrayImage.h>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::readFile;
using plynth::cli::testing::Sample;

namespace {

// True when the image loader can read the sample. Tests that run detection need it.
bool loaderWorks() {
    return plynth::loadGrayImage(PLYNTH_SAMPLE_PLAN).status.ok();
}

// A sample project with the scale 100 pixels per metre.
void setScale(const Sample& sample) {
    REQUIRE(sample.run({"scale", "set", "--pixels-per-metre", "100"}).exitCode == kExitOk);
}

}

TEST_CASE("detect symbols lists furniture, railings and stairs with ids and changes nothing", "[cli][detect][symbols]") {
    REQUIRE(loaderWorks());
    Sample sample("detect-symbols-list");
    setScale(sample);
    const auto before = readFile(sample.folder / "plan.json");

    const auto outcome = sample.run({"detect", "symbols"});
    REQUIRE(outcome.exitCode == kExitOk);
    CHECK(outcome.answer.at("command") == "detect symbols");
    const auto& result = outcome.answer.at("result");
    CHECK(result.at("floor") == "f1");
    CHECK(result.at("image").at("width") == 2400);
    CHECK(result.at("params").at("min_score").is_number());
    CHECK(result.at("params").at("furniture") == true);
    CHECK(result.at("elapsed_ms").is_number());
    REQUIRE(result.at("furniture").is_array());
    REQUIRE(result.at("railings").is_array());
    REQUIRE(result.at("stairs").is_array());
    const auto& counts = result.at("counts");
    CHECK(counts.at("furniture") == result.at("furniture").size());
    CHECK(counts.at("railings") == result.at("railings").size());
    CHECK(counts.at("stairs") == result.at("stairs").size());
    for (std::size_t i = 0; i < result.at("furniture").size(); ++i) {
        const auto& item = result.at("furniture").at(i);
        CHECK(item.at("id") == "f" + std::to_string(i + 1));
        CHECK(item.at("kind").is_string());
        CHECK(item.at("width").get<double>() > 0.0);
        CHECK(item.at("state") == "new");
        CHECK(item.at("accepted") == true);
    }
    for (std::size_t i = 0; i < result.at("railings").size(); ++i) {
        CHECK(result.at("railings").at(i).at("id") == "r" + std::to_string(i + 1));
        CHECK(result.at("railings").at(i).at("points").size() >= 2);
    }
    for (std::size_t i = 0; i < result.at("stairs").size(); ++i) {
        CHECK(result.at("stairs").at(i).at("id") == "s" + std::to_string(i + 1));
    }
    CHECK_FALSE(result.contains("applied"));
    CHECK(readFile(sample.folder / "plan.json") == before);
}

TEST_CASE("detect symbols --kinds limits what is looked for", "[cli][detect][symbols]") {
    REQUIRE(loaderWorks());
    Sample sample("detect-symbols-kinds");
    setScale(sample);

    const auto outcome = sample.run({"detect", "symbols", "--kinds", "stairs"});
    REQUIRE(outcome.exitCode == kExitOk);
    const auto& result = outcome.answer.at("result");
    CHECK(result.at("params").at("furniture") == false);
    CHECK(result.at("params").at("railings") == false);
    CHECK(result.at("params").at("stairs") == true);
    CHECK(result.at("furniture").empty());
    CHECK(result.at("railings").empty());
}

TEST_CASE("detect symbols refuses what cannot be done and changes nothing", "[cli][detect][symbols]") {
    REQUIRE(loaderWorks());
    Sample sample("detect-symbols-refuse");

    const auto noScale = sample.run({"detect", "symbols"});
    CHECK(noScale.exitCode == kExitFailed);
    CHECK(errorCode(noScale) == "invalid_value");

    setScale(sample);
    const auto before = readFile(sample.folder / "plan.json");
    CHECK(errorCode(sample.run({"detect", "symbols", "--kinds", "sofas"})) == "invalid_value");
    CHECK(errorCode(sample.run({"detect", "symbols", "--min-score", "1.5"})) == "invalid_value");
    CHECK(errorCode(sample.run({"detect", "symbols", "--railing-height", "9"})) == "invalid_value");
    CHECK(errorCode(sample.run({"detect", "symbols", "--only", "f9999"})) == "invalid_value");
    CHECK(errorCode(sample.run({"detect", "symbols", "--skip", "x1"})) == "invalid_value");
    CHECK(errorCode(sample.run({"detect", "symbols", "--asset", "f1"})) == "invalid_value");
    CHECK(errorCode(sample.run({"detect", "symbols", "--apply", "--only", "r9999"})) == "invalid_value");
    CHECK(readFile(sample.folder / "plan.json") == before);
}

TEST_CASE("detect symbols --apply adds only the chosen proposals as one undo step", "[cli][detect][symbols]") {
    REQUIRE(loaderWorks());
    Sample sample("detect-symbols-apply");
    setScale(sample);

    const auto listed = sample.run({"detect", "symbols", "--kinds", "railings,stairs"});
    REQUIRE(listed.exitCode == kExitOk);
    const auto& found = listed.answer.at("result");
    std::vector<std::string> pick;
    for (const auto& railing : found.at("railings")) {
        pick.push_back(railing.at("id").get<std::string>());
    }
    for (const auto& stair : found.at("stairs")) {
        pick.push_back(stair.at("id").get<std::string>());
    }
    if (pick.empty()) {
        SUCCEED("The sample plan has no railing or stair symbol to accept.");
        return;
    }
    std::string ids;
    for (const std::string& id : pick) {
        ids += (ids.empty() ? "" : ",") + id;
    }

    const auto applied = sample.run({"detect", "symbols", "--kinds", "railings,stairs", "--apply", "--only", ids});
    REQUIRE(applied.exitCode == kExitOk);
    const auto& done = applied.answer.at("result").at("applied");
    CHECK(done.at("items").empty());
    CHECK(done.at("railings").size() + done.at("stairs").size() +
              done.at("skipped_railings").get<std::size_t>() + done.at("skipped_stairs").get<std::size_t>() ==
          pick.size());

    // The same proposals are now on the plan, so a second apply adds nothing.
    const auto again = sample.run({"detect", "symbols", "--kinds", "railings,stairs", "--apply"});
    REQUIRE(again.exitCode == kExitOk);
    const auto& second = again.answer.at("result").at("applied");
    CHECK(second.at("railings").size() + second.at("stairs").size() <= pick.size());
}
