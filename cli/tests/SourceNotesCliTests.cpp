#include "FakeBlender.h"
#include "SampleProject.h"
#include "SettingsGuard.h"

#include <plynth/core/Settings.h>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using plynth::cli::kExitOk;
using plynth::cli::testing::installFakeBlender;
using plynth::cli::testing::runChecked;
using plynth::cli::testing::TempFolder;
using plynth::cli::testing::utf8;

namespace {

using SettingsReset = plynth::cli::testing::GuardedSettingsReset;

// What a model site writes about a model, as the worker reports it. The names are made up.
const char* const kNotes =
    R"j({"title": "Old Crate", "author": "Tessa Maker (https://models.example/tessa)",)j"
    R"j( "license_text": "CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)",)j"
    R"j( "license_url": "http://creativecommons.org/licenses/by/4.0/",)j"
    R"j( "source_url": "https://models.example/3d-models/old-crate-0123abcd", "file": "crate.glb"})j";

// Makes a library and a fake Blender, writes a model with or without notes beside it, and imports it.
plynth::cli::testing::Outcome importCrate(const TempFolder& temp, bool withNotes, std::vector<std::string> extra = {}) {
    REQUIRE(runChecked({"library", "init", utf8(temp.path() / "Library"), "--use"}).exitCode == kExitOk);
    const auto fake = installFakeBlender(temp.path() / "fb", "5.2.0");
    const auto model = temp.path() / "in" / "crate.glb";
    std::filesystem::create_directories(model.parent_path());
    std::ofstream(model, std::ios::binary) << "glTF";
    if (withNotes) {
        std::ofstream(temp.path() / "in" / "crate.glb.source_info.json", std::ios::binary) << kNotes;
    }
    std::vector<std::string> args = {"assets", "import", utf8(model), "--blender", utf8(fake)};
    args.insert(args.end(), extra.begin(), extra.end());
    return runChecked(args);
}

}

TEST_CASE("assets import and assets info show what the source says about itself", "[cli][import][sourcenotes]") {
    SettingsReset reset;
    TempFolder temp("notes-cli");
    const auto imported = importCrate(temp, true);
    REQUIRE(imported.exitCode == kExitOk);
    const auto& result = imported.answer.at("result");
    CHECK(result.at("asset").at("license") == "cc_by_4");
    CHECK(result.at("asset").at("author") == "Tessa Maker (https://models.example/tessa)");
    CHECK(result.at("source_notes") == nlohmann::json::parse(kNotes));

    const auto info = runChecked({"assets", "info", "crate"});
    REQUIRE(info.exitCode == kExitOk);
    CHECK(info.answer.at("result").at("source_notes") == nlohmann::json::parse(kNotes));
    CHECK(info.answer.at("result").at("license") == "cc_by_4");
}

TEST_CASE("a license given on the command line wins over the source", "[cli][import][sourcenotes]") {
    SettingsReset reset;
    TempFolder temp("notes-cli-user");
    const auto imported = importCrate(temp, true, {"--license", "cc0"});
    REQUIRE(imported.exitCode == kExitOk);
    CHECK(imported.answer.at("result").at("asset").at("license") == "cc0");
    CHECK(imported.answer.at("result").at("source_notes").at("license_text") ==
          "CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)");
}

TEST_CASE("a source that says nothing leaves source_notes out of the import and null in the info", "[cli][import][sourcenotes]") {
    SettingsReset reset;
    TempFolder temp("notes-cli-none");
    const auto imported = importCrate(temp, false);
    REQUIRE(imported.exitCode == kExitOk);
    CHECK_FALSE(imported.answer.at("result").contains("source_notes"));
    const auto info = runChecked({"assets", "info", "crate"});
    REQUIRE(info.exitCode == kExitOk);
    CHECK(info.answer.at("result").at("source_notes").is_null());
}
