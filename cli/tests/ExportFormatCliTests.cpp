#include "FakeBlender.h"
#include "SampleProject.h"
#include "SettingsGuard.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::installFakeBlender;
using plynth::cli::testing::Outcome;
using plynth::cli::testing::readFile;
using plynth::cli::testing::Sample;
using plynth::cli::testing::utf8;

namespace {

// Clears the settings file when a test starts and when it ends.
struct FormatSettingsReset {
    FormatSettingsReset() { plynth::cli::testing::removeSettingsFileSafely(); }
    ~FormatSettingsReset() { plynth::cli::testing::removeSettingsFileSafely(); }
};

// A built square room with a fake Blender, ready to export.
struct FormatSample {
    explicit FormatSample(const std::string& name) : sample(name) {
        sample.drawRoomSquare();
        fake = installFakeBlender(sample.temp.path() / "fb", "5.2.0");
        REQUIRE(sample.run({"build", "--blender", utf8(fake)}).exitCode == kExitOk);
    }

    // Runs export on the project with the fake Blender and any extra options.
    Outcome exportWith(std::vector<std::string> extra = {}) const {
        std::vector<std::string> args = {"export", "--blender", utf8(fake)};
        args.insert(args.end(), extra.begin(), extra.end());
        return sample.run(args);
    }

    fs::path exportFolder() const { return sample.folder / "export"; }

    FormatSettingsReset reset;
    Sample sample;
    fs::path fake;
};

}

TEST_CASE("export --format glb writes GLB files with the textures inside and says so", "[cli][export][exportformat]") {
    FormatSample flat("export-format-glb");
    const auto outcome = flat.exportWith({"--format", "glb"});
    REQUIRE(outcome.exitCode == kExitOk);
    const auto& result = outcome.answer.at("result");
    CHECK(result.at("file_format") == "glb");
    CHECK(result.at("embedded") == true);
    CHECK_FALSE(result.at("format_notes").empty());
    CHECK(result.at("outputs").at("files").at(0).at("file").get<std::string>().ends_with(".glb"));
    CHECK_FALSE(fs::exists(flat.exportFolder() / "Textures"));

    // GLB is the only format, so the next export has it too.
    const auto again = flat.exportWith();
    REQUIRE(again.exitCode == kExitOk);
    CHECK(again.answer.at("result").at("file_format") == "glb");
}

TEST_CASE("export --embed-textures puts the textures inside the file", "[cli][export][exportformat]") {
    FormatSample flat("export-format-embed");
    const auto outcome = flat.exportWith({"--embed-textures"});
    REQUIRE(outcome.exitCode == kExitOk);
    CHECK(outcome.answer.at("result").at("embedded") == true);
    CHECK_FALSE(fs::exists(flat.exportFolder() / "Textures"));
}

TEST_CASE("export format shows and saves the plain export's file format", "[cli][export][exportformat]") {
    FormatSample flat("export-format-saved");
    const auto shown = flat.sample.run({"export", "format"});
    REQUIRE(shown.exitCode == kExitOk);
    CHECK(shown.answer.at("result").at("format") == "glb");
    CHECK(shown.answer.at("result").at("embedded") == true);
    CHECK(shown.answer.at("result").at("formats").size() >= 1);
    for (const auto& format : shown.answer.at("result").at("formats")) {
        CHECK(format.at("id") != "fbx");
    }

    const auto saved = flat.sample.run({"export", "format", "glb"});
    REQUIRE(saved.exitCode == kExitOk);
    CHECK(saved.answer.at("result").at("format") == "glb");
    CHECK(saved.answer.at("result").at("embedded") == true);
    const nlohmann::json file = nlohmann::json::parse(readFile(flat.sample.folder / "export-options.json"));
    CHECK(file.at("plain").at("format") == "glb");

    const auto outcome = flat.exportWith();
    REQUIRE(outcome.exitCode == kExitOk);
    CHECK(outcome.answer.at("result").at("file_format") == "glb");

    const auto removed = flat.sample.run({"export", "format", "fbx"});
    CHECK(removed.exitCode != kExitOk);
    CHECK(errorCode(removed) == "bad_arguments");
    CHECK(removed.answer.at("error").at("message").get<std::string>().find("removed") != std::string::npos);
    const auto back = flat.sample.run({"export", "format", "--embed-textures", "off"});
    REQUIRE(back.exitCode == kExitOk);
    CHECK(back.answer.at("result").at("format") == "glb");
    CHECK(back.answer.at("result").at("embed_textures") == false);
}

TEST_CASE("an unknown format or a bad --embed-textures word is refused", "[cli][export][exportformat]") {
    FormatSample flat("export-format-bad");
    const auto unknown = flat.exportWith({"--format", "obj"});
    CHECK(unknown.exitCode != kExitOk);
    CHECK(errorCode(unknown) == "bad_arguments");
    const auto saved = flat.sample.run({"export", "format", "obj"});
    CHECK(errorCode(saved) == "bad_arguments");
    const auto word = flat.sample.run({"export", "format", "--embed-textures", "maybe"});
    CHECK(errorCode(word) == "bad_arguments");
    const auto elsewhere = flat.sample.run({"export", "report", "--format", "glb"});
    CHECK(errorCode(elsewhere) == "bad_arguments");
}

TEST_CASE("export --lods turns the LOD groups on or off for one export and reports their triangles", "[cli][export][exportformat][lods]") {
    FormatSample flat("export-format-lods");
    const auto on = flat.exportWith();
    REQUIRE(on.exitCode == kExitOk);
    CHECK(on.answer.at("result").at("lod_meshes") == 2);
    CHECK(on.answer.at("result").at("lod_triangles") == nlohmann::json::array({144, 72, 24}));

    const auto off = flat.exportWith({"--lods", "off", "--no-reuse"});
    REQUIRE(off.exitCode == kExitOk);
    CHECK(off.answer.at("result").at("lod_meshes") == 0);
    CHECK_FALSE(off.answer.at("result").contains("lod_triangles"));

    const auto alone = flat.exportWith({"--lods", "--no-reuse"});
    REQUIRE(alone.exitCode == kExitOk);
    CHECK(alone.answer.at("result").at("lod_meshes") == 2);
}

TEST_CASE("export format saves the LOD switch and the next export uses it", "[cli][export][exportformat][lods]") {
    FormatSample flat("export-format-lods-saved");
    const auto shown = flat.sample.run({"export", "format"});
    REQUIRE(shown.exitCode == kExitOk);
    CHECK(shown.answer.at("result").at("lods") == true);

    const auto saved = flat.sample.run({"export", "format", "--lods", "off"});
    REQUIRE(saved.exitCode == kExitOk);
    CHECK(saved.answer.at("result").at("lods") == false);
    const nlohmann::json file = nlohmann::json::parse(readFile(flat.sample.folder / "export-options.json"));
    CHECK(file.at("plain").at("lods") == false);

    const auto outcome = flat.exportWith({"--no-reuse"});
    REQUIRE(outcome.exitCode == kExitOk);
    CHECK(outcome.answer.at("result").at("lod_meshes") == 0);

    const auto back = flat.sample.run({"export", "format", "--lods", "on"});
    REQUIRE(back.exitCode == kExitOk);
    CHECK(back.answer.at("result").at("lods") == true);
    // With every choice back at its default the options file may hold nothing or be gone.
    const std::string againText = readFile(flat.sample.folder / "export-options.json");
    if (!againText.empty()) {
        // 'export format' saves glb, the one real format, so the section may stay with only that.
        const auto again = nlohmann::json::parse(againText);
        if (again.contains("plain")) {
            CHECK_FALSE(again.at("plain").contains("lods"));
            CHECK_FALSE(again.at("plain").contains("embed_textures"));
        }
    }
}

TEST_CASE("a bad --lods word or a --lods on another command is refused", "[cli][export][exportformat][lods]") {
    FormatSample flat("export-format-lods-bad");
    const auto word = flat.exportWith({"--lods", "maybe"});
    CHECK(errorCode(word) == "bad_arguments");
    const auto saved = flat.sample.run({"export", "format", "--lods", "maybe"});
    CHECK(errorCode(saved) == "bad_arguments");
    const auto elsewhere = flat.sample.run({"export", "report", "--lods", "off"});
    CHECK(errorCode(elsewhere) == "bad_arguments");
}
