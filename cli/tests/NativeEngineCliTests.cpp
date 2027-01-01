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

TEST_CASE("settings has no build engine setting any more", "[cli][native][settings]") {
    const SettingsReset reset;
    const auto shown = runChecked({"settings", "show"});
    REQUIRE(shown.exitCode == kExitOk);
    CHECK_FALSE(shown.answer.at("result").at("settings").contains("build_engine"));
    const auto set = runChecked({"settings", "set", "--build-engine", "native"});
    CHECK(set.exitCode != kExitOk);
}

TEST_CASE("the --engine option takes only native, and blender says it was removed", "[cli][native]") {
    const SettingsReset reset;
    Sample flat("native-engine-bad");
    flat.drawRoomSquare();
    for (const char* command : {"build", "export"}) {
        INFO(command);
        const auto bad = flat.run({command, "--engine", "cycles"});
        CHECK(bad.exitCode != kExitOk);
        CHECK(errorCode(bad) == "bad_arguments");
        CHECK(bad.answer.at("error").at("message").get<std::string>().find("takes native") != std::string::npos);
        const auto removed = flat.run({command, "--engine", "blender"});
        CHECK(removed.exitCode != kExitOk);
        CHECK(errorCode(removed) == "bad_arguments");
        CHECK(removed.answer.at("error").at("message").get<std::string>().find("removed in 0.7.0") != std::string::npos);
    }
    const auto send = flat.run({"link", "unreal", "send", "--engine", "blender"});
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

TEST_CASE("build --engine native builds with no Blender", "[cli][native][build]") {
    const SettingsReset reset;
    Sample flat("native-engine-build");
    flat.drawRoomSquare();
    const auto built = flat.run({"build", "--engine", "native", "--no-sync", "--quiet"});
    REQUIRE(built.exitCode == kExitOk);
    const auto& result = built.answer.at("result");
    CHECK_FALSE(result.contains("engine"));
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

TEST_CASE("overlaps reads a built building and names no part pair in a plain room", "[cli][native][overlaps]") {
    const SettingsReset reset;
    Sample flat("native-overlaps");
    flat.drawRoomSquare();
    const auto built = flat.run({"build", "--no-sync", "--quiet"});
    REQUIRE(built.exitCode == kExitOk);
    const std::string file = built.answer.at("result").at("outputs").at("glb_file").get<std::string>();
    const auto found = runChecked({"overlaps", file});
    REQUIRE(found.exitCode == kExitOk);
    const auto& result = found.answer.at("result");
    CHECK(result.at("triangles").get<long long>() > 0);
    CHECK(result.at("pairs").empty());
}

TEST_CASE("overlaps says not_found for a file that is not there", "[cli][native][overlaps]") {
    const SettingsReset reset;
    const auto missing = runChecked({"overlaps", "no-such-building.glb"});
    CHECK(missing.exitCode != kExitOk);
    CHECK(errorCode(missing) == "not_found");
}
