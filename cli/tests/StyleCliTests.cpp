#include "FakeBlender.h"
#include "SampleProject.h"
#include "SettingsGuard.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

using Catch::Matchers::WithinAbs;
using plynth::cli::kExitOk;
using plynth::cli::testing::readFile;
using plynth::cli::testing::runChecked;
using plynth::cli::testing::Sample;

namespace {

// Resets the settings and points the sample folders at the source tree, since Release builds do not find it
// by themselves.
struct SettingsReset {
    plynth::cli::testing::GuardedSettingsReset settings;
    plynth::cli::testing::ScopedEnvironment samples{"PLYNTH_SAMPLES", PLYNTH_SAMPLES_DIR};
};

// Reads one of the project's JSON files.
nlohmann::json readProjectJson(const Sample& sample, const char* name) {
    return nlohmann::json::parse(readFile(sample.folder / name));
}

// The decals of the first floor of the saved plan.
std::vector<nlohmann::json> savedDecals(const Sample& sample) {
    const auto plan = readProjectJson(sample, "plan.json");
    std::vector<nlohmann::json> out;
    const auto& floor = plan.at("floors").at(0);
    if (floor.contains("decals")) {
        for (const auto& decal : floor.at("decals")) {
            out.push_back(decal);
        }
    }
    return out;
}

// How many saved decals name a style.
int styleMarked(const std::vector<nlohmann::json>& decals, const std::string& style) {
    int count = 0;
    for (const auto& decal : decals) {
        count += decal.contains("style") && decal.at("style") == style ? 1 : 0;
    }
    return count;
}

}

TEST_CASE("style show prints the weathering, decals and variation of a version 2 style", "[cli][style][styles2]") {
    SettingsReset reset;
    const plynth::cli::testing::TempFolder temp("style-show-v2");
    const auto shown = runChecked({"style", "show", "cottage"}, temp.path());
    REQUIRE(shown.exitCode == kExitOk);
    const auto& style = shown.answer.at("result");
    CHECK(style.at("weathering").at("amount").get<double>() > 0.0);
    CHECK(style.at("decals").size() == 2);
    CHECK(style.at("decals").at(0).at("rule") == "near_ground");
    CHECK(style.at("variation").contains("wear"));
    CHECK(style.at("usable") == true);

    const auto list = runChecked({"style", "list"}, temp.path());
    REQUIRE(list.exitCode == kExitOk);
    for (const auto& entry : list.answer.at("result").at("styles")) {
        CHECK(entry.at("usable") == true);
    }
}

TEST_CASE("style apply answers weathering, decals and variation and the next style replaces the decals", "[cli][style][styles2]") {
    SettingsReset reset;
    const Sample sample("style-apply-v2");
    sample.drawRoomSquare();
    REQUIRE(sample.run({"decal", "add", "--decal", "crack_1", "--surface", "floor", "--x", "3", "--y", "5"}).exitCode == kExitOk);

    const auto cottage = sample.run({"style", "apply", "cottage"});
    REQUIRE(cottage.exitCode == kExitOk);
    const auto& first = cottage.answer.at("result");
    CHECK(first.at("weathering") == "set");
    const int added = first.at("decals_added").get<int>();
    CHECK(added > 0);
    CHECK(first.at("decals_removed") == 0);
    CHECK(first.at("variation_applied") == true);
    CHECK(styleMarked(savedDecals(sample), "cottage") == added);
    CHECK(savedDecals(sample).size() == static_cast<std::size_t>(added) + 1);

    const auto project = readProjectJson(sample, "project.json");
    CHECK_THAT(project.at("look").at("weathering").at("amount").get<double>(), WithinAbs(0.55, 1e-9));
    const auto options = readProjectJson(sample, "export-options.json");
    CHECK_THAT(options.at("links").at("unreal").at("variation").at("wear").get<double>(), WithinAbs(0.3, 1e-9));

    const auto modern = sample.run({"style", "apply", "modern"});
    REQUIRE(modern.exitCode == kExitOk);
    const auto& second = modern.answer.at("result");
    CHECK(second.at("weathering") == "set");
    CHECK(second.at("decals_added") == 0);
    CHECK(second.at("decals_removed") == added);
    CHECK(second.at("variation_applied") == true);
    CHECK(styleMarked(savedDecals(sample), "cottage") == 0);
    CHECK(savedDecals(sample).size() == 1);

    const auto industrial = sample.run({"style", "apply", "industrial"});
    REQUIRE(industrial.exitCode == kExitOk);
    const auto& third = industrial.answer.at("result");
    CHECK(third.at("decals_removed") == 0);
    CHECK(third.at("decals_added").get<int>() > 0);
    const auto decals = savedDecals(sample);
    CHECK(styleMarked(decals, "cottage") == 0);
    CHECK(styleMarked(decals, "industrial") == third.at("decals_added").get<int>());
    CHECK(decals.size() == static_cast<std::size_t>(third.at("decals_added").get<int>()) + 1);
    CHECK_THAT(readProjectJson(sample, "export-options.json").at("links").at("unreal").at("variation").at("wear").get<double>(),
               WithinAbs(0.6, 1e-9));
}

TEST_CASE("decal set makes a style's decal the user's and style save keeps weathering and variation", "[cli][style][styles2]") {
    SettingsReset reset;
    const Sample sample("style-save-v2");
    sample.drawRoomSquare();
    const auto library = sample.temp.path() / "Library";
    REQUIRE(runChecked({"library", "init", plynth::cli::testing::utf8(library), "--use"}).exitCode == kExitOk);
    REQUIRE(sample.run({"style", "apply", "cottage"}).exitCode == kExitOk);
    const auto decals = savedDecals(sample);
    REQUIRE_FALSE(decals.empty());
    const std::string id = decals.front().at("id").get<std::string>();
    REQUIRE(sample.run({"decal", "set", id, "--width", "0.9"}).exitCode == kExitOk);
    CHECK(styleMarked(savedDecals(sample), "cottage") == static_cast<int>(decals.size()) - 1);

    const auto next = sample.run({"style", "apply", "industrial"});
    REQUIRE(next.exitCode == kExitOk);
    const auto after = savedDecals(sample);
    CHECK(styleMarked(after, "cottage") == 0);
    CHECK(after.size() == static_cast<std::size_t>(next.answer.at("result").at("decals_added").get<int>()) + 1);
    bool kept = false;
    for (const auto& decal : after) {
        kept = kept || (decal.at("id") == id && !decal.contains("style"));
    }
    CHECK(kept);

    const auto saved = sample.run({"style", "save", "my_worn"});
    REQUIRE(saved.exitCode == kExitOk);
    const auto& result = saved.answer.at("result");
    CHECK_THAT(result.at("weathering").at("amount").get<double>(), WithinAbs(0.9, 1e-9));
    CHECK_THAT(result.at("variation").at("wear").get<double>(), WithinAbs(0.6, 1e-9));
    CHECK_FALSE(result.contains("decals"));
}

TEST_CASE("style apply of a style without the new parts answers none of them", "[cli][style][styles2]") {
    SettingsReset reset;
    const Sample sample("style-apply-plain");
    sample.drawRoomSquare();
    const auto saved = sample.run({"style", "apply", "modern"});
    REQUIRE(saved.exitCode == kExitOk);
    CHECK(saved.answer.at("result").at("decals_added") == 0);
    CHECK(saved.answer.at("result").at("decals_removed") == 0);
    CHECK(savedDecals(sample).empty());
}
