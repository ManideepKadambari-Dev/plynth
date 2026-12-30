#include "FakeBlender.h"
#include "SampleProject.h"
#include "SettingsGuard.h"

#include <plynth/core/EditSession.h>
#include <plynth/core/Settings.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json-schema.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::installFakeBlender;
using plynth::cli::testing::Outcome;
using plynth::cli::testing::readFile;
using plynth::cli::testing::Sample;
using plynth::cli::testing::utf8;

namespace {

// Clears the settings file when a test starts and when it ends.
struct SettingsReset {
    SettingsReset() { clear(); }
    ~SettingsReset() { clear(); }
    static void clear() {
        plynth::cli::testing::removeSettingsFileSafely();
    }
};

// Checks a JSON value against the export report schema.
void requireReport(nlohmann::json report) {
    // The answers add "budget_line" next to the saved fields; the saved file does not have it.
    if (report.is_object()) {
        report.erase("budget_line");
    }
    static nlohmann::json_schema::json_validator validator = [] {
        std::ifstream file(fs::path(PLYNTH_SCHEMA_DIR) / "export-report.schema.json");
        nlohmann::json_schema::json_validator made;
        made.set_root_schema(nlohmann::json::parse(file));
        return made;
    }();
    REQUIRE_NOTHROW(validator.validate(report));
}

// The progress lines as parsed JSON.
std::vector<nlohmann::json> progressLines(const std::string& text) {
    std::vector<nlohmann::json> lines;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        const nlohmann::json parsed = nlohmann::json::parse(line);
        REQUIRE(parsed.size() == 1);
        lines.push_back(parsed.at("progress"));
    }
    return lines;
}

// The names of the entries in a folder.
std::set<std::string> entries(const fs::path& folder) {
    std::set<std::string> names;
    std::error_code ignored;
    for (const auto& entry : fs::directory_iterator(folder, ignored)) {
        names.insert(entry.path().filename().string());
    }
    return names;
}

// Writes a build lock for this process, as a running build would.
void writeFreshLock(const fs::path& file) {
    const auto process = plynth::currentProcess();
    const auto epoch = std::chrono::duration_cast<std::chrono::seconds>(
                           std::chrono::system_clock::now().time_since_epoch()).count();
    std::ofstream(file, std::ios::binary) << process.pid << " " << process.startKey << " " << epoch << "\n";
}

// A built square room with a fake Blender, ready to export.
struct ExportSample {
    explicit ExportSample(const std::string& name) : sample(name) {
        sample.drawRoomSquare();
        fake = installFakeBlender(sample.temp.path() / "fb", "5.2.0");
        const auto built = sample.run({"build", "--blender", utf8(fake)});
        REQUIRE(built.exitCode == kExitOk);
    }

    // Runs export on the project with the fake Blender and any extra options.
    Outcome exportWith(std::vector<std::string> extra = {}) const {
        std::vector<std::string> args = {"export"};
        args.insert(args.end(), extra.begin(), extra.end());
        return sample.run(args);
    }

    // Sets the fake Blender's mode.
    void setMode(const std::string& mode) const { std::ofstream(fake.parent_path() / "fake_mode.txt") << mode; }

    fs::path exportFolder() const { return sample.folder / "export"; }

    SettingsReset reset;
    Sample sample;
    fs::path fake;
};

}

TEST_CASE("export writes the files and answers with the report", "[cli][export]") {
    ExportSample flat("export-ok");
    const std::string plan = readFile(flat.sample.folder / "plan.json");
    const std::string project = readFile(flat.sample.folder / "project.json");

    const auto outcome = flat.exportWith();
    REQUIRE(outcome.exitCode == kExitOk);
    CHECK(outcome.answer.at("command") == "export");
    const auto& result = outcome.answer.at("result");
    requireReport(result);
    CHECK(result.at("ok") == true);
    CHECK(result.at("profile") == "plain");
    CHECK(result.at("exported") == true);
    CHECK(result.at("checked_only") == false);
    CHECK(fs::exists(flat.exportFolder() / "export_report.json"));
    CHECK_FALSE(fs::exists(flat.exportFolder() / "Textures"));
    bool haveGlb = false;
    for (const auto& name : entries(flat.exportFolder())) {
        haveGlb = haveGlb || name.ends_with(".glb");
    }
    CHECK(haveGlb);
    CHECK_FALSE(fs::exists(flat.sample.folder / "build" / "build.lock"));

    CHECK(readFile(flat.sample.folder / "plan.json") == plan);
    CHECK(readFile(flat.sample.folder / "project.json") == project);
}

TEST_CASE("export writes progress lines in stage order, none with --quiet", "[cli][export]") {
    ExportSample flat("export-progress");
    const auto outcome = flat.exportWith();
    REQUIRE(outcome.exitCode == kExitOk);

    const auto lines = progressLines(outcome.progress);
    REQUIRE(lines.size() >= 3);
    CHECK(lines.front().at("stage") == "preparing");
    CHECK(lines.back().at("stage") == "done");
    std::vector<std::string> stages;
    int lastIndex = 0;
    for (const auto& line : lines) {
        const std::string stage = line.at("stage");
        if (stages.empty() || stages.back() != stage) {
            stages.push_back(stage);
        }
        if (stage == "building") {
            CHECK(line.at("index").get<int>() == lastIndex + 1);
            CHECK(line.at("count").get<int>() >= line.at("index").get<int>());
            lastIndex = line.at("index");
        }
    }
    CHECK(stages == std::vector<std::string>{"preparing", "building", "finishing", "done"});
    CHECK(lastIndex > 0);

    const auto quiet = flat.exportWith({"--quiet"});
    REQUIRE(quiet.exitCode == kExitOk);
    CHECK(quiet.progress.empty());
}



TEST_CASE("a warning does not block export", "[cli][export]") {
    ExportSample flat("export-warn");
    flat.setMode("quality_warn");
    const auto outcome = flat.exportWith();
    REQUIRE(outcome.exitCode == kExitOk);
    CHECK(outcome.answer.at("result").at("exported") == true);
}


TEST_CASE("export without a build is not_found", "[cli][export]") {
    SettingsReset reset;
    const Sample sample("export-nobuild");
    sample.drawRoomSquare();
    const auto fake = installFakeBlender(sample.temp.path() / "fb", "5.2.0");
    const auto outcome = sample.run({"export"});
    CHECK(outcome.exitCode == kExitFailed);
    CHECK(errorCode(outcome) == "not_found");
    CHECK(outcome.answer.at("error").at("message").get<std::string>().find("Build the project first.") !=
          std::string::npos);
}

TEST_CASE("export takes the group options only for export groups", "[cli][export]") {
    ExportSample flat("export-stray-option");
    const auto outcome = flat.exportWith({"--name", "Hero"});
    CHECK(outcome.exitCode != kExitOk);
    CHECK_FALSE(fs::exists(flat.exportFolder()));
}

TEST_CASE("export is in_use while a fresh lock is held", "[cli][export]") {
    ExportSample flat("export-locked");
    const fs::path lock = flat.sample.folder / "build" / "build.lock";
    writeFreshLock(lock);
    const auto outcome = flat.exportWith();
    CHECK(outcome.exitCode == kExitFailed);
    CHECK(errorCode(outcome) == "in_use");
    CHECK(fs::exists(lock));
}


TEST_CASE("export needs no library or projects folder unless it makes the license report", "[cli][export]") {
    ExportSample flat("export-library");
    const auto plain = flat.exportWith();
    CHECK(plain.exitCode == kExitOk);

    REQUIRE(flat.sample.run({"export", "licenses", "on"}).exitCode == kExitOk);
    const auto refused = flat.exportWith();
    CHECK(refused.exitCode == kExitFailed);
    CHECK(errorCode(refused) == "no_library");
    CHECK(refused.answer.at("error").at("message").get<std::string>() ==
          "The export makes the license report, which needs a library, and no library folder is chosen.");

    const auto wrong = flat.exportWith({"--library", utf8(flat.sample.temp.path() / "fb")});
    CHECK(wrong.exitCode == kExitFailed);
    CHECK(errorCode(wrong) == "no_library");
}

TEST_CASE("export refuses with the first blocker, a build before a missing Blender", "[cli][export]") {
    SettingsReset reset;
    const Sample sample("export-blocker-order");
    sample.drawRoomSquare();
    const auto outcome = sample.run({"export"});
    CHECK(outcome.exitCode == kExitFailed);
    CHECK(errorCode(outcome) == "not_found");
    CHECK(outcome.answer.at("error").at("message").get<std::string>() == "Build the project first.");
}


TEST_CASE("export report gives the last report and not_found before any", "[cli][export]") {
    ExportSample flat("export-report");
    const auto none = flat.sample.run({"export", "report"});
    CHECK(none.exitCode == kExitFailed);
    CHECK(errorCode(none) == "not_found");

    const auto exported = flat.exportWith();
    REQUIRE(exported.exitCode == kExitOk);
    const auto outcome = flat.sample.run({"export", "report"});
    REQUIRE(outcome.exitCode == kExitOk);
    CHECK(outcome.answer.at("command") == "export");
    requireReport(outcome.answer.at("result"));
    CHECK(outcome.answer.at("result").at("job_id") == exported.answer.at("result").at("job_id"));
    CHECK(outcome.answer.at("result").at("profile") == "plain");

    std::ofstream(flat.exportFolder() / "export_report.json", std::ios::trunc) << "{not json";
    const auto bad = flat.sample.run({"export", "report"});
    CHECK(bad.exitCode == kExitFailed);
    CHECK(errorCode(bad) == "bad_file");
}


TEST_CASE("export asks for a build before it looks for Blender", "[cli][export]") {
    SettingsReset reset;
    const Sample sample("export-blocked-first");
    sample.drawRoomSquare();
    const auto outcome =
        sample.run({"export", "--check"});
    CHECK(outcome.exitCode == kExitFailed);
    CHECK(errorCode(outcome) == "not_found");
    CHECK(outcome.answer.at("error").at("message") == "Build the project first.");
    CHECK_FALSE(fs::exists(sample.folder / "export"));
}

TEST_CASE("export --check is in_use while a fresh lock is held", "[cli][export]") {
    ExportSample flat("export-check-locked");
    const fs::path lock = flat.sample.folder / "build" / "build.lock";
    writeFreshLock(lock);
    const auto outcome = flat.exportWith({"--check"});
    CHECK(outcome.exitCode == kExitFailed);
    CHECK(errorCode(outcome) == "in_use");
    CHECK(outcome.answer.at("error").at("message") == "A build or an export of this project is running.");
    CHECK(fs::exists(lock));
}

TEST_CASE("export runs while the app has the project open", "[cli][export]") {
    ExportSample flat("export-app-open");
    plynth::AppState state;
    state.process = plynth::currentProcess();
    state.modified = false;
    state.updated = plynth::sessionNow();
    REQUIRE(plynth::writeAppState(flat.sample.folder, state).ok());
    const std::string plan = readFile(flat.sample.folder / "plan.json");
    const auto outcome = flat.exportWith();
    REQUIRE(outcome.exitCode == kExitOk);
    CHECK(readFile(flat.sample.folder / "plan.json") == plan);
}

TEST_CASE("help lists export", "[cli][export]") {
    const auto outcome = plynth::cli::testing::runChecked({"help"});
    REQUIRE(outcome.exitCode == kExitOk);
    CHECK(outcome.text.find("\"export\"") != std::string::npos);
}

namespace {

// The file in the export folder whose name ends with the suffix, or an empty path.
fs::path exportedEnding(const ExportSample& flat, const std::string& suffix) {
    for (const auto& name : entries(flat.exportFolder())) {
        if (name.ends_with(suffix)) {
            return flat.exportFolder() / name;
        }
    }
    return {};
}

// Makes a library in the sample's folder and sets it in the settings.
fs::path useLibrary(const ExportSample& flat) {
    const fs::path library = flat.sample.temp.path() / "Library";
    REQUIRE(plynth::cli::testing::runChecked({"library", "init", utf8(library), "--use"}).exitCode == kExitOk);
    return library;
}

}

TEST_CASE("plain export leaves the kit out even with the kit switch on", "[cli][export][kit]") {
    ExportSample flat("export-kit-on");
    useLibrary(flat);
    const auto on = flat.sample.run({"export", "kit", "on"});
    REQUIRE(on.exitCode == kExitOk);
    CHECK(on.answer.at("result").at("enabled") == true);

    const auto outcome = flat.exportWith();
    REQUIRE(outcome.exitCode == kExitOk);
    const auto& result = outcome.answer.at("result");
    requireReport(result);
    CHECK(result.at("profile") == "plain");
    CHECK(result.at("exported") == true);
    const auto& kit = result.at("kit");
    CHECK(kit.at("asked") == false);
    CHECK(kit.at("written") == false);
    CHECK(kit.at("skipped").is_null());
    CHECK(kit.at("file").is_null());
    CHECK(kit.at("layout_file").is_null());
    CHECK(exportedEnding(flat, "_Kit.glb").empty());
    CHECK(exportedEnding(flat, "_Kit_layout.json").empty());
    CHECK_FALSE(exportedEnding(flat, ".glb").empty());
}

TEST_CASE("export refuses a bad --library and leaves export unchanged", "[cli][export][kit]") {
    ExportSample flat("export-kit-bad-library");
    useLibrary(flat);
    REQUIRE(flat.exportWith().exitCode == kExitOk);
    const auto before = entries(flat.exportFolder());
    REQUIRE_FALSE(exportedEnding(flat, ".glb").empty());

    const auto refused = flat.exportWith({"--library", utf8(flat.sample.temp.path() / "typo")});
    CHECK(refused.exitCode == kExitFailed);
    CHECK(refused.answer.at("ok") == false);
    CHECK(refused.answer.at("error").at("code") == "no_library");
    CHECK(entries(flat.exportFolder()) == before);
}

TEST_CASE("the kit commands never change plan.json or project.json", "[cli][export][kit]") {
    ExportSample flat("export-kit-files");
    useLibrary(flat);
    const std::string plan = readFile(flat.sample.folder / "plan.json");
    const std::string project = readFile(flat.sample.folder / "project.json");
    REQUIRE(flat.sample.run({"export", "kit", "on"}).exitCode == kExitOk);
    REQUIRE(flat.exportWith().exitCode == kExitOk);
    REQUIRE(flat.sample.run({"export", "kit", "off"}).exitCode == kExitOk);
    CHECK(readFile(flat.sample.folder / "plan.json") == plan);
    CHECK(readFile(flat.sample.folder / "project.json") == project);
}

TEST_CASE("export and export report give the part slot count, export slots lists the slots", "[cli][export][slots]") {
    ExportSample flat("export-slots");
    const auto none = flat.sample.run({"export", "slots"});
    CHECK(none.exitCode == kExitFailed);
    CHECK(errorCode(none) == "not_found");

    const auto exported = flat.exportWith();
    REQUIRE(exported.exitCode == kExitOk);
    CHECK(exported.answer.at("result").contains("part_slot_count"));

    const auto report = flat.sample.run({"export", "report"});
    REQUIRE(report.exitCode == kExitOk);
    const auto count = report.answer.at("result").at("part_slot_count");
    CHECK(count == report.answer.at("result").at("part_slots").size());

    const auto slots = flat.sample.run({"export", "slots"});
    REQUIRE(slots.exitCode == kExitOk);
    const auto& result = slots.answer.at("result");
    CHECK(result.at("count") == count);
    CHECK(result.at("slots").size() == result.at("count").get<size_t>());
    for (const auto& slot : result.at("slots")) {
        CHECK(slot.contains("name"));
        CHECK(slot.contains("label"));
        CHECK(slot.contains("base"));
        CHECK(slot.contains("object"));
    }
    CHECK(result.contains("materials_file"));
    CHECK(result.contains("materials"));

    const auto bad = flat.sample.run({"export", "slots", "--force"});
    CHECK(bad.exitCode == kExitFailed);
}


TEST_CASE("export --check writes nothing but the report", "[cli][export]") {
    ExportSample flat("export-check-native");
    const auto outcome = flat.exportWith({"--check"});
    REQUIRE(outcome.exitCode == kExitOk);
    const auto& result = outcome.answer.at("result");
    requireReport(result);
    CHECK(result.at("checked_only") == true);
    CHECK(result.at("exported") == false);
    CHECK(entries(flat.exportFolder()) == std::set<std::string>{"export_report.json"});
}

TEST_CASE("export report warns when the report comes from an older build", "[cli][export]") {
    ExportSample flat("export-report-age-native");
    REQUIRE(flat.exportWith().exitCode == kExitOk);
    const auto fresh = flat.sample.run({"export", "report"});
    REQUIRE(fresh.exitCode == kExitOk);
    CHECK_FALSE(fresh.answer.contains("warnings"));

    REQUIRE(flat.sample.draw({"--from-x", "1", "--from-y", "1", "--to-x", "2", "--to-y", "2"}).exitCode == kExitOk);
    REQUIRE(flat.sample.run({"build", "--no-sync", "--quiet"}).exitCode == kExitOk);
    const auto old = flat.sample.run({"export", "report"});
    REQUIRE(old.exitCode == kExitOk);
    requireReport(old.answer.at("result"));
    REQUIRE(old.answer.contains("warnings"));
    CHECK(old.answer.at("warnings").at(0).at("code") == "out_of_date");

    const auto again = flat.exportWith();
    INFO(again.text);
    INFO(flat.sample.run({"export", "report"}).text);
    REQUIRE(again.exitCode == kExitOk);
    CHECK_FALSE(flat.sample.run({"export", "report"}).answer.contains("warnings"));
}

TEST_CASE("export of a changed plan is blocked until it is built again, and --force goes past it", "[cli][export]") {
    ExportSample flat("export-stale");
    REQUIRE(flat.exportWith().exitCode == kExitOk);
    REQUIRE(flat.sample.run({"wall", "set", "w1", "--thickness", "0.3"}).exitCode == kExitOk);

    const auto blocked = flat.exportWith();
    CHECK(blocked.exitCode == kExitFailed);
    CHECK(errorCode(blocked) == "quality_failed");
    CHECK(blocked.answer.at("error").at("message").get<std::string>().find("Build is up to date") != std::string::npos);

    const auto checked = flat.exportWith({"--check"});
    REQUIRE(checked.exitCode == kExitOk);
    bool named = false;
    for (const auto& warning : checked.answer.at("warnings")) {
        named = named || warning.at("message") == "The check 'build_current' failed.";
    }
    CHECK(named);

    const auto forced = flat.exportWith({"--force"});
    REQUIRE(forced.exitCode == kExitOk);
    CHECK(forced.answer.at("result").at("overridden") == nlohmann::json::array({"build_current"}));

    REQUIRE(flat.sample.run({"build", "--no-sync", "--quiet"}).exitCode == kExitOk);
    CHECK(flat.exportWith().exitCode == kExitOk);
}

TEST_CASE("export of a build that left something out is blocked and names it", "[cli][export]") {
    SettingsReset reset;
    const Sample sample("export-incomplete");
    sample.drawRoomSquare();
    nlohmann::json plan = nlohmann::json::parse(readFile(sample.folder / "plan.json"));
    plan["floors"][0]["items"] = nlohmann::json::array(
        {{{"id", "i1"}, {"asset", "sofa"}, {"room", "r1"}, {"x", 3.0}, {"y", 5.0},
          {"size", {{"width", 2.0}, {"depth", 0.9}, {"height", 0.85}}}}});
    std::ofstream(sample.folder / "plan.json", std::ios::binary | std::ios::trunc) << plan.dump(2);
    REQUIRE(sample.run({"build", "--no-sync", "--quiet"}).exitCode == kExitOk);
    const auto blocked = sample.run({"export"});
    CHECK(blocked.exitCode == kExitFailed);
    CHECK(errorCode(blocked) == "quality_failed");
    CHECK(blocked.answer.at("error").at("message").get<std::string>().find("Build is complete") != std::string::npos);
    CHECK(sample.run({"export", "--force"}).exitCode == kExitOk);
}

TEST_CASE("export --format glb writes a GLB and fbx is refused", "[cli][export]") {
    ExportSample flat("export-format-native");
    const auto outcome = flat.exportWith({"--format", "glb"});
    REQUIRE(outcome.exitCode == kExitOk);
    const auto& result = outcome.answer.at("result");
    CHECK(result.at("file_format") == "glb");
    CHECK(result.at("outputs").at("files").at(0).at("file").get<std::string>().ends_with(".glb"));
    const auto refused = flat.exportWith({"--format", "fbx"});
    CHECK(refused.exitCode != kExitOk);
    CHECK(errorCode(refused) == "bad_arguments");
}

TEST_CASE("build answers with the native report and no Blender is needed", "[cli][build]") {
    Sample sample("build-native-report");
    sample.drawRoomSquare();
    const auto built = sample.run({"build", "--no-sync", "--quiet", "--blender", utf8(sample.temp.path() / "none" / "blender.exe")});
    REQUIRE(built.exitCode == kExitOk);
    const auto& result = built.answer.at("result");
    CHECK(result.at("ok") == true);
    CHECK(result.at("outputs").at("glb_file").is_string());
    CHECK(fs::exists(sample.folder / "build" / "building.glb"));
    const auto report = sample.run({"build", "report"});
    REQUIRE(report.exitCode == kExitOk);
    CHECK(report.answer.at("result").at("job_id") == result.at("job_id"));
}
