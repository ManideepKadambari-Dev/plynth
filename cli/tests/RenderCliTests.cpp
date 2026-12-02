#include "SampleProject.h"

#include <plynth/core/Build.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/Render.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

using plynth::cli::CliHost;
using plynth::cli::kExitBadArguments;
using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::Outcome;
using plynth::cli::testing::runChecked;
using plynth::cli::testing::Sample;
using plynth::cli::testing::utf8;

namespace {

// Writes the start of a PNG of the given size, enough for the size check.
void writePngHead(const std::filesystem::path& file, int width, int height) {
    std::ofstream out(file, std::ios::binary);
    const unsigned char signature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    out.write(reinterpret_cast<const char*>(signature), 8);
    const auto big = [&](unsigned value) {
        const char bytes[4] = {static_cast<char>(value >> 24), static_cast<char>(value >> 16),
                               static_cast<char>(value >> 8), static_cast<char>(value)};
        out.write(bytes, 4);
    };
    big(13);
    out.write("IHDR", 4);
    big(static_cast<unsigned>(width));
    big(static_cast<unsigned>(height));
    const char rest[9] = {8, 6, 0, 0, 0, 0, 0, 0, 0};
    out.write(rest, 9);
}

// A sample project with the square drawn and a stand in build of it.
struct BuiltSample {
    explicit BuiltSample(const std::string& name, bool withRoom = false) : sample(name) {
        if (withRoom) {
            sample.drawRoomSquare();
        } else {
            sample.drawSquare();
        }
        build();
    }

    // Writes build/built-plan.json and building.fbx for the project as it is saved now.
    void build() const {
        const plynth::ProjectLoad load = plynth::loadProject(sample.folder);
        REQUIRE(load.status.ok());
        std::filesystem::create_directories(sample.folder / "build");
        plynth::Json json = plynth::Json::object();
        json["plan_fingerprint"] = plynth::planFingerprint(load.project);
        json["plan"] = plynth::planToJson(load.project.plan);
        std::ofstream(sample.folder / "build" / "built-plan.json", std::ios::binary) << json.dump(2);
        std::ofstream(sample.folder / "build" / "building.fbx", std::ios::binary) << "FBX";
    }

    // Runs a command on the project with the host.
    Outcome run(std::vector<std::string> args, const CliHost& host) const {
        args.push_back("--project");
        args.push_back(sample.project);
        return runChecked(args, std::filesystem::current_path(), host);
    }

    Sample sample;
};

// A host whose renderer writes a picture of the asked size and keeps what it was asked.
struct FakeHost {
    int calls = 0;
    plynth::RenderOptions seen;
    int cut = -2;
    std::optional<plynth::RenderCamera> camera;

    CliHost get() {
        CliHost host;
        host.render = [this](const plynth::RenderShot& shot, std::stop_token) {
            ++calls;
            seen = shot.plan.options;
            cut = shot.plan.cutFloorIndex;
            camera = shot.plan.camera;
            writePngHead(shot.temporaryPng, shot.plan.options.width, shot.plan.options.height);
            return plynth::Status{};
        };
        return host;
    }
};

}

TEST_CASE("render saves the default picture and answers with its fields", "[cli][render]") {
    BuiltSample built("render-default");
    FakeHost fake;
    const Outcome outcome = built.run({"render"}, fake.get());
    REQUIRE(outcome.exitCode == kExitOk);
    CHECK(outcome.answer.at("command") == "render");
    const auto& result = outcome.answer.at("result");
    const std::filesystem::path file = plynth::pathFromUtf8(result.at("file").get<std::string>());
    CHECK(file == built.sample.folder / "renders" / "three-quarter.png");
    CHECK(std::filesystem::exists(file));
    CHECK(result.at("width") == 1280);
    CHECK(result.at("height") == 720);
    CHECK(result.at("view") == "three-quarter");
    CHECK(result.at("yaw") == 45.0);
    CHECK(result.at("pitch") == 25.0);
    CHECK(result.at("floor").is_null());
    CHECK(result.at("roofs") == true);
    CHECK(result.at("current") == true);
    CHECK_FALSE(outcome.answer.contains("warnings"));
    CHECK(outcome.progress.empty());
    CHECK(fake.calls == 1);
}

TEST_CASE("render passes every option to the renderer", "[cli][render]") {
    BuiltSample built("render-options");
    FakeHost fake;
    const Outcome outcome = built.run({"render", "--size", "64x96", "--view", "top", "--yaw", "10", "--pitch", "30",
                                       "--floor", "f1", "--no-roofs", "--out", "renders/Bild ü.png"},
                                      fake.get());
    REQUIRE(outcome.exitCode == kExitOk);
    CHECK(fake.seen.width == 64);
    CHECK(fake.seen.height == 96);
    CHECK(fake.seen.view == plynth::RenderView::Top);
    CHECK(*fake.seen.yaw == 10.0);
    CHECK(*fake.seen.pitch == 30.0);
    CHECK_FALSE(fake.seen.showRoofs);
    CHECK(fake.cut == 0);
    const auto& result = outcome.answer.at("result");
    CHECK(result.at("floor") == "f1");
    CHECK(result.at("roofs") == false);
    CHECK(result.at("view") == "top");
    CHECK(std::filesystem::exists(built.sample.folder / std::filesystem::path(u8"renders/Bild ü.png")));
}

TEST_CASE("render refuses bad values with a clear code and draws nothing", "[cli][render]") {
    BuiltSample built("render-refusals");
    FakeHost fake;
    const auto refused = [&](std::vector<std::string> args, const std::string& code, int exit) {
        args.insert(args.begin(), "render");
        const Outcome outcome = built.run(args, fake.get());
        INFO(outcome.text);
        CHECK(outcome.exitCode == exit);
        CHECK(errorCode(outcome) == code);
    };
    refused({"--size", "big"}, "invalid_value", kExitFailed);
    refused({"--size", "1280x"}, "invalid_value", kExitFailed);
    refused({"--size", "63x720"}, "invalid_value", kExitFailed);
    refused({"--size", "1280x4097"}, "invalid_value", kExitFailed);
    refused({"--size", "99999999999x720"}, "invalid_value", kExitFailed);
    refused({"--yaw", "360"}, "invalid_value", kExitFailed);
    refused({"--pitch", "1"}, "invalid_value", kExitFailed);
    refused({"--floor", "f9"}, "not_found", kExitFailed);
    refused({"--out", "renders/pic.jpg"}, "invalid_value", kExitFailed);
    refused({"--out", "build/pic.png"}, "invalid_value", kExitFailed);
    refused({"--view", "side"}, "bad_arguments", kExitBadArguments);
    refused({"--yaw", "north"}, "bad_arguments", kExitBadArguments);
    refused({"--bogus"}, "bad_arguments", kExitBadArguments);
    CHECK(fake.calls == 0);
    CHECK_FALSE(std::filesystem::exists(built.sample.folder / "renders"));
}

TEST_CASE("render without a build, a project or a renderer says why", "[cli][render]") {
    Sample sample("render-missing");
    FakeHost fake;
    Outcome outcome = runChecked({"render", "--project", sample.project}, std::filesystem::current_path(), fake.get());
    CHECK(outcome.exitCode == kExitFailed);
    CHECK(errorCode(outcome) == "not_found");

    plynth::cli::testing::TempFolder empty("render-empty");
    outcome = runChecked({"render", "--project", utf8(empty.path())}, std::filesystem::current_path(), fake.get());
    CHECK(outcome.exitCode == kExitFailed);
    CHECK(errorCode(outcome) == "not_a_project");
    CHECK(fake.calls == 0);

    BuiltSample built("render-nohost");
    outcome = built.run({"render"}, CliHost{});
    CHECK(outcome.exitCode == kExitFailed);
    CHECK(errorCode(outcome) == "graphics_unavailable");
}

TEST_CASE("render of a changed plan still saves the picture with a warning", "[cli][render]") {
    BuiltSample built("render-stale");
    REQUIRE(built.sample.run({"wall", "set", "w1", "--thickness", "0.3"}).exitCode == kExitOk);
    FakeHost fake;
    const Outcome outcome = built.run({"render"}, fake.get());
    REQUIRE(outcome.exitCode == kExitOk);
    CHECK(outcome.answer.at("result").at("current") == false);
    REQUIRE(outcome.answer.contains("warnings"));
    CHECK(outcome.answer.at("warnings").at(0).at("code") == "build_out_of_date");
}

TEST_CASE("a failing renderer gives its code and keeps the old picture", "[cli][render]") {
    BuiltSample built("render-fails");
    const std::filesystem::path old = built.sample.folder / "renders" / "top.png";
    std::filesystem::create_directories(old.parent_path());
    std::ofstream(old, std::ios::binary) << "OLD";
    CliHost host;
    host.render = [](const plynth::RenderShot&, std::stop_token) {
        return plynth::fail(plynth::ErrorCode::RenderFailed, "Only the background was drawn.");
    };
    const Outcome outcome = built.run({"render", "--view", "top"}, host);
    CHECK(outcome.exitCode == kExitFailed);
    CHECK(errorCode(outcome) == "render_failed");
    CHECK(plynth::cli::testing::readFile(old) == "OLD");
}

TEST_CASE("render --time lights one picture and leaves the project alone", "[cli][render][lighting]") {
    BuiltSample built("render-time");
    FakeHost fake;
    REQUIRE(built.sample.run({"lighting", "set", "--sun", "off", "--latitude", "30", "--north", "90"}).exitCode == kExitOk);
    const std::string before = plynth::cli::testing::readFile(built.sample.folder / "project.json");
    const Outcome outcome = built.run({"render", "--time", "9"}, fake.get());
    REQUIRE(outcome.exitCode == kExitOk);
    REQUIRE(fake.seen.lighting.has_value());
    CHECK(fake.seen.lighting->sun.enabled);
    CHECK(fake.seen.lighting->sun.mode == plynth::SunMode::Time);
    CHECK(fake.seen.lighting->sun.time == 9.0);
    CHECK(fake.seen.lighting->sun.latitude == 30.0);
    CHECK(fake.seen.lighting->sun.north == 90.0);
    CHECK(outcome.answer.at("result").at("sun").at("elevation").get<double>() > 2.0);
    CHECK(plynth::cli::testing::readFile(built.sample.folder / "project.json") == before);
}

TEST_CASE("render --sun-azimuth and --sun-elevation set the sun's direction for one picture", "[cli][render][lighting]") {
    BuiltSample built("render-direction");
    FakeHost fake;
    const Outcome outcome = built.run({"render", "--sun-azimuth", "120", "--sun-elevation", "35"}, fake.get());
    REQUIRE(outcome.exitCode == kExitOk);
    REQUIRE(fake.seen.lighting.has_value());
    CHECK(fake.seen.lighting->sun.mode == plynth::SunMode::Direction);
    CHECK(fake.seen.lighting->sun.azimuth == 120.0);
    CHECK(fake.seen.lighting->sun.elevation == 35.0);
    CHECK(outcome.answer.at("result").at("sun").at("azimuth") == 120.0);
    CHECK(outcome.answer.at("result").at("sun").at("elevation") == 35.0);
}

TEST_CASE("render without sun options uses the project's lighting", "[cli][render][lighting]") {
    BuiltSample built("render-project-sun");
    FakeHost fake;
    const Outcome outcome = built.run({"render"}, fake.get());
    REQUIRE(outcome.exitCode == kExitOk);
    CHECK_FALSE(fake.seen.lighting.has_value());
}

TEST_CASE("render refuses bad sun options and draws nothing", "[cli][render][lighting]") {
    BuiltSample built("render-sun-refusals");
    FakeHost fake;
    const auto refused = [&](std::vector<std::string> args, const std::string& code, int exit) {
        args.insert(args.begin(), "render");
        const Outcome outcome = built.run(args, fake.get());
        INFO(outcome.text);
        CHECK(outcome.exitCode == exit);
        CHECK(errorCode(outcome) == code);
    };
    refused({"--time", "24"}, "invalid_value", kExitFailed);
    refused({"--time", "4"}, "invalid_value", kExitFailed);
    refused({"--sun-azimuth", "360", "--sun-elevation", "30"}, "invalid_value", kExitFailed);
    refused({"--sun-azimuth", "90", "--sun-elevation", "1"}, "invalid_value", kExitFailed);
    refused({"--sun-azimuth", "90"}, "bad_arguments", kExitBadArguments);
    refused({"--sun-elevation", "30"}, "bad_arguments", kExitBadArguments);
    refused({"--time", "9", "--sun-azimuth", "90", "--sun-elevation", "30"}, "bad_arguments", kExitBadArguments);
    refused({"--time", "noon"}, "bad_arguments", kExitBadArguments);
    refused({"--plan", "--time", "9"}, "bad_arguments", kExitBadArguments);
    CHECK(fake.calls == 0);
}

TEST_CASE("render --target fills the target and works out a camera", "[cli][render][camera]") {
    BuiltSample built("render-target");
    FakeHost fake;
    const Outcome outcome = built.run({"render", "--target", "f1:2.5,3,1.2", "--distance", "4", "--fov", "60",
                                       "--yaw", "90", "--pitch", "20"},
                                      fake.get());
    REQUIRE(outcome.exitCode == kExitOk);
    REQUIRE(fake.seen.target.has_value());
    CHECK(fake.seen.target->floor == "f1");
    CHECK(fake.seen.target->x == 2.5);
    CHECK(fake.seen.target->y == 3.0);
    CHECK(fake.seen.target->z == 1.2);
    CHECK(*fake.seen.distance == 4.0);
    CHECK(*fake.seen.fieldOfView == 60.0);
    CHECK(fake.camera.has_value());
    CHECK_FALSE(outcome.answer.at("result").at("camera").is_null());
}

TEST_CASE("render --inside fills the standing point and the eye height", "[cli][render][camera]") {
    BuiltSample built("render-inside", true);
    FakeHost fake;
    const Outcome outcome = built.run({"render", "--inside", "r1", "--at", "3,5", "--eye-height", "1.5", "--yaw", "180"},
                                      fake.get());
    REQUIRE(outcome.exitCode == kExitOk);
    REQUIRE(fake.seen.inside.has_value());
    CHECK(fake.seen.inside->room == "r1");
    CHECK(*fake.seen.inside->x == 3.0);
    CHECK(*fake.seen.inside->y == 5.0);
    CHECK(fake.seen.inside->eyeHeight == 1.5);
    CHECK(fake.camera.has_value());
}

TEST_CASE("render --frame and --isolate look their ids up in the build", "[cli][render][camera]") {
    BuiltSample built("render-frame");
    FakeHost fake;
    const Outcome framed = built.run({"render", "--frame", "o9"}, fake.get());
    CHECK(framed.exitCode == kExitFailed);
    CHECK(errorCode(framed) == "not_found");
    const Outcome isolated = built.run({"render", "--isolate", "i9", "--distance", "2"}, fake.get());
    CHECK(isolated.exitCode == kExitFailed);
    CHECK(errorCode(isolated) == "not_found");
    CHECK(fake.calls == 0);
}

TEST_CASE("render --floors and --hide-floor read id lists and check them against the build", "[cli][render]") {
    BuiltSample built("render-floor-lists");
    FakeHost fake;
    const Outcome unknown = built.run({"render", "--hide-floor", "f9"}, fake.get());
    CHECK(unknown.exitCode == kExitFailed);
    CHECK(errorCode(unknown) == "not_found");
    const Outcome both = built.run({"render", "--floors", "f1", "--hide-floor", "f2"}, fake.get());
    CHECK(both.exitCode == kExitFailed);
    CHECK(fake.calls == 0);
    const Outcome plan = built.run({"render", "--plan", "--floors", "f1"}, fake.get());
    CHECK(plan.exitCode != kExitOk);
}

TEST_CASE("render refuses bad camera options and draws nothing", "[cli][render][camera]") {
    BuiltSample built("render-camera-refusals");
    FakeHost fake;
    const auto refused = [&](std::vector<std::string> args, const std::string& code, int exit) {
        args.insert(args.begin(), "render");
        const Outcome outcome = built.run(args, fake.get());
        INFO(outcome.text);
        CHECK(outcome.exitCode == exit);
        CHECK(errorCode(outcome) == code);
    };
    refused({"--target", "2,3,1"}, "bad_arguments", kExitBadArguments);
    refused({"--target", "f1:2,3"}, "bad_arguments", kExitBadArguments);
    refused({"--target", "f1:2,3,x"}, "bad_arguments", kExitBadArguments);
    refused({"--target", ":2,3,1"}, "bad_arguments", kExitBadArguments);
    refused({"--inside", "r1", "--at", "2"}, "bad_arguments", kExitBadArguments);
    refused({"--at", "2,3"}, "bad_arguments", kExitBadArguments);
    refused({"--eye-height", "1.6"}, "bad_arguments", kExitBadArguments);
    refused({"--fov", "wide"}, "bad_arguments", kExitBadArguments);
    refused({"--plan", "--target", "f1:1,1,1"}, "bad_arguments", kExitBadArguments);
    refused({"--plan", "--fov", "60"}, "bad_arguments", kExitBadArguments);
    refused({"--target", "f9:1,1,1"}, "not_found", kExitFailed);
    refused({"--inside", "r9"}, "not_found", kExitFailed);
    refused({"--target", "f1:1,1,1", "--distance", "0.1"}, "invalid_value", kExitFailed);
    refused({"--target", "f1:1,1,1", "--fov", "5"}, "invalid_value", kExitFailed);
    refused({"--distance", "3"}, "invalid_value", kExitFailed);
    refused({"--target", "f1:1,1,1", "--frame", "o1"}, "invalid_value", kExitFailed);
    CHECK(fake.calls == 0);
    CHECK_FALSE(std::filesystem::exists(built.sample.folder / "renders"));
}

TEST_CASE("help lists render with its options", "[cli][render]") {
    const Outcome outcome = runChecked({"help"});
    bool found = false;
    for (const auto& command : outcome.answer.at("result").at("commands")) {
        if (command.at("command") != "render") {
            continue;
        }
        found = true;
        std::vector<std::string> names;
        for (const auto& option : command.at("options")) {
            names.push_back(option.at("name").get<std::string>());
        }
        for (const char* wanted : {"--project", "--out", "--size", "--view", "--yaw", "--pitch", "--floor", "--no-roofs", "--time", "--sun-azimuth", "--sun-elevation", "--target", "--distance", "--frame", "--inside", "--at", "--eye-height", "--fov", "--isolate", "--floors", "--hide-floor"}) {
            INFO(wanted);
            CHECK(std::find(names.begin(), names.end(), std::string(wanted)) != names.end());
        }
    }
    CHECK(found);
    CHECK(plynth::cli::isCommandWord("render"));
}
