#include "SampleProject.h"
#include "SettingsGuard.h"

#include <catch2/catch_test_macros.hpp>
#include <plynth/core/ProjectFiles.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <string>

using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::Sample;
using plynth::cli::testing::runChecked;

namespace {

using SettingsReset = plynth::cli::testing::GuardedSettingsReset;

}

TEST_CASE("settings set --build-engine saves the engine and shows it", "[cli][native][settings]") {
    const SettingsReset reset;
    const auto shown = runChecked({"settings", "show"});
    REQUIRE(shown.exitCode == kExitOk);
    CHECK(shown.answer.at("result").at("settings").at("build_engine") == "blender");

    const auto set = runChecked({"settings", "set", "--build-engine", "native"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("result").at("settings").at("build_engine") == "native");

    const auto back = runChecked({"settings", "set", "--build-engine", "blender"});
    REQUIRE(back.exitCode == kExitOk);
    CHECK(back.answer.at("result").at("settings").at("build_engine") == "blender");
}

TEST_CASE("settings set --build-engine refuses another word and saves nothing", "[cli][native][settings]") {
    const SettingsReset reset;
    const auto bad = runChecked({"settings", "set", "--build-engine", "cycles"});
    CHECK(bad.exitCode != kExitOk);
    CHECK(errorCode(bad) == "bad_arguments");
    const auto shown = runChecked({"settings", "show"});
    CHECK(shown.answer.at("result").at("settings").at("build_engine") == "blender");
}

TEST_CASE("the --engine option takes blender or native on build, export and link send", "[cli][native]") {
    const SettingsReset reset;
    Sample flat("native-engine-bad");
    flat.drawRoomSquare();
    for (const char* command : {"build", "export"}) {
        const auto bad = flat.run({command, "--engine", "cycles"});
        INFO(command);
        CHECK(bad.exitCode != kExitOk);
        CHECK(errorCode(bad) == "bad_arguments");
        CHECK(bad.answer.at("error").at("message").get<std::string>().find("blender or native") != std::string::npos);
    }
    const auto send = flat.run({"link", "unreal", "send", "--engine", "cycles"});
    CHECK(send.exitCode != kExitOk);
    CHECK(errorCode(send) == "bad_arguments");
}

TEST_CASE("export refuses fbx with a message that says it was removed", "[cli][native][export]") {
    const SettingsReset reset;
    Sample flat("native-engine-fbx");
    flat.drawRoomSquare();
    const auto exported = flat.run({"export", "--format", "fbx"});
    CHECK(exported.exitCode != kExitOk);
    CHECK(errorCode(exported) == "bad_arguments");
    CHECK(exported.answer.at("error").at("message").get<std::string>().find("removed") != std::string::npos);
    const auto saved = flat.run({"export", "format", "fbx"});
    CHECK(errorCode(saved) == "bad_arguments");
}

TEST_CASE("build --engine native builds with no Blender and says so", "[cli][native][build]") {
    const SettingsReset reset;
    Sample flat("native-engine-build");
    flat.drawRoomSquare();
    const auto built = flat.run({"build", "--engine", "native", "--no-sync", "--quiet"});
    REQUIRE(built.exitCode == kExitOk);
    const auto& result = built.answer.at("result");
    CHECK(result.at("engine") == "native");
    CHECK(result.at("outputs").at("glb_file").is_string());
    CHECK(std::filesystem::exists(plynth::pathFromUtf8(result.at("outputs").at("glb_file").get<std::string>())));
    CHECK_FALSE(result.at("steps").empty());
    for (const auto& step : result.at("steps")) {
        CHECK(step.contains("step"));
        CHECK(step.contains("ms"));
    }
}

TEST_CASE("library convert needs an asset id or --all, not both", "[cli][native][library]") {
    const SettingsReset reset;
    const auto none = runChecked({"library", "convert"});
    CHECK(none.exitCode != kExitOk);
    CHECK(errorCode(none) == "bad_arguments");
    const auto both = runChecked({"library", "convert", "chair", "--all"});
    CHECK(both.exitCode != kExitOk);
    CHECK(errorCode(both) == "bad_arguments");
}

TEST_CASE("library convert with no library says no_library", "[cli][native][library]") {
    const SettingsReset reset;
    const auto outcome = runChecked({"library", "convert", "--all"});
    CHECK(outcome.exitCode != kExitOk);
    CHECK(errorCode(outcome) == "no_library");
}

TEST_CASE("parity on a folder that is not a project is refused", "[cli][native][parity]") {
    const SettingsReset reset;
    plynth::cli::testing::TempFolder temp("native-parity-empty");
    const auto outcome = runChecked({"parity", plynth::cli::testing::utf8(temp.path())});
    CHECK(outcome.exitCode != kExitOk);
    CHECK(errorCode(outcome) == "not_a_project");
}
