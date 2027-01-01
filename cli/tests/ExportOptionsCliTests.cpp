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
struct OptionsSettingsReset {
    OptionsSettingsReset() { plynth::cli::testing::removeSettingsFileSafely(); }
    ~OptionsSettingsReset() { plynth::cli::testing::removeSettingsFileSafely(); }
};

// A built square room with a fake Blender, ready to export.
struct OptionsSample {
    explicit OptionsSample(const std::string& name) : sample(name) {
        sample.drawRoomSquare();
        fake = installFakeBlender(sample.temp.path() / "fb", "5.2.0");
        REQUIRE(sample.run({"build", "--blender", utf8(fake)}).exitCode == kExitOk);
    }

    // Runs export on the project with the fake Blender and any extra options.
    Outcome exportWith(std::vector<std::string> extra = {}) const {
        std::vector<std::string> args = {"export"};
        args.insert(args.end(), extra.begin(), extra.end());
        return sample.run(args);
    }

    // The saved export-options.json, or an empty object when there is none.
    nlohmann::json saved() const {
        const fs::path file = sample.folder / "export-options.json";
        return fs::exists(file) ? nlohmann::json::parse(readFile(file)) : nlohmann::json::object();
    }

    OptionsSettingsReset reset;
    Sample sample;
    fs::path fake;
};

// True when the export's answer lists an atlas among its sheets.
bool wroteAtlas(const Outcome& outcome) {
    const nlohmann::json& result = outcome.answer.at("result");
    return result.contains("budget") && result.at("budget").contains("sheets") &&
           result.at("budget").at("sheets").contains("atlas");
}

}

TEST_CASE("export options show lists the six shared choices, all off by default", "[cli][export][exportoptions]") {
    OptionsSample flat("export-options-show");
    const auto shown = flat.sample.run({"export", "options", "show"});
    REQUIRE(shown.exitCode == kExitOk);
    CHECK(shown.answer.at("command") == "export options show");
    const auto& shared = shown.answer.at("result").at("shared");
    for (const char* key : {"atlas", "trim_sheets", "bake_wear", "split_interior", "exterior_version", "shell_only"}) {
        INFO(key);
        CHECK(shared.at(key) == false);
    }
    CHECK_FALSE(shown.answer.at("result").at("note").get<std::string>().empty());
    CHECK_FALSE(fs::exists(flat.sample.folder / "export-options.json"));
}

TEST_CASE("export options set saves the choices with the project and show reads them back", "[cli][export][exportoptions]") {
    OptionsSample flat("export-options-set");
    const auto set = flat.sample.run({"export", "options", "set", "--atlas", "on", "--split-interior", "on", "--exterior-version", "on"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("command") == "export options set");
    CHECK(set.answer.at("result").at("shared").at("atlas") == true);
    CHECK(set.answer.at("result").at("shared").at("trim_sheets") == false);
    const nlohmann::json file = flat.saved();
    CHECK(file.at("version") == 7);
    CHECK(file.at("shared") == nlohmann::json{{"atlas", true}, {"split_interior", true}, {"exterior_version", true}});

    const auto more = flat.sample.run({"export", "options", "set", "--trim-sheets", "on", "--atlas", "off"});
    REQUIRE(more.exitCode == kExitOk);
    const auto shown = flat.sample.run({"export", "options", "show"});
    REQUIRE(shown.exitCode == kExitOk);
    const auto& shared = shown.answer.at("result").at("shared");
    CHECK(shared.at("atlas") == false);
    CHECK(shared.at("trim_sheets") == true);
    CHECK(shared.at("split_interior") == true);

    const auto cleared = flat.sample.run({"export", "options", "set", "--trim-sheets", "off", "--split-interior", "off", "--exterior-version", "off"});
    REQUIRE(cleared.exitCode == kExitOk);
    CHECK_FALSE(fs::exists(flat.sample.folder / "export-options.json"));
}

TEST_CASE("shell only is saved for every export and send and can be asked for once", "[cli][export][exportoptions][shellonly]") {
    OptionsSample flat("export-options-shell");
    const auto set = flat.sample.run({"export", "options", "set", "--shell-only", "on"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("result").at("shared").at("shell_only") == true);
    CHECK(flat.saved().at("shared") == nlohmann::json{{"shell_only", true}});
    CHECK(flat.sample.run({"link", "unreal", "status"}).answer.at("result").at("settings").at("shell_only") == true);

    const auto off = flat.sample.run({"link", "unreal", "set", "--shell-only", "off"});
    REQUIRE(off.exitCode == kExitOk);
    CHECK(off.answer.at("result").at("settings").at("shell_only") == false);
    CHECK_FALSE(fs::exists(flat.sample.folder / "export-options.json"));

    CHECK(errorCode(flat.sample.run({"export", "options", "set", "--shell-only", "maybe"})) == "bad_arguments");
    CHECK(errorCode(flat.sample.run({"export", "groups", "--shell-only"})) == "bad_arguments");
}

TEST_CASE("export options set needs a choice and takes only on or off", "[cli][export][exportoptions]") {
    OptionsSample flat("export-options-bad");
    CHECK(errorCode(flat.sample.run({"export", "options", "set"})) == "bad_arguments");
    CHECK(errorCode(flat.sample.run({"export", "options", "set", "--atlas", "maybe"})) == "bad_arguments");
    CHECK(errorCode(flat.sample.run({"export", "options", "set", "--atlas"})) == "bad_arguments");
    CHECK(errorCode(flat.sample.run({"export", "options", "show", "--atlas", "on"})) == "bad_arguments");
    CHECK(errorCode(flat.sample.run({"export", "options", "wipe"})) == "bad_arguments");
    CHECK_FALSE(fs::exists(flat.sample.folder / "export-options.json"));
}


TEST_CASE("link unreal set writes the shared choices and says so", "[cli][export][exportoptions][link]") {
    OptionsSample flat("export-options-link");
    const auto set = flat.sample.run({"link", "unreal", "set", "--atlas", "on", "--exterior-version", "on"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("result").contains("note"));
    CHECK(set.answer.at("result").at("settings").at("atlas") == true);
    const nlohmann::json file = flat.saved();
    CHECK(file.at("shared") == nlohmann::json{{"atlas", true}, {"exterior_version", true}});
    CHECK(file.at("links").empty());

    const auto shown = flat.sample.run({"export", "options", "show"});
    CHECK(shown.answer.at("result").at("shared").at("exterior_version") == true);

    // Another link setting leaves the note out.
    const auto other = flat.sample.run({"link", "unreal", "set", "--kit", "off"});
    REQUIRE(other.exitCode == kExitOk);
    CHECK_FALSE(other.answer.at("result").contains("note"));
}
