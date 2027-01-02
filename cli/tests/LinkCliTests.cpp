#include "../../tests/core/FakeUnrealEditor.h"
#include "FakeBlender.h"
#include "SampleProject.h"
#include "SettingsGuard.h"

#include <plynth/core/ExportGroups.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/UnrealConnection.h>
#include <plynth/core/UnrealPlugin.h>

#include <process.h>

#include <plynth/core/native/GlbReader.h>
#include <plynth/core/native/GlbWriter.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json-schema.hpp>

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

using plynth::kDefaultFarGlassDistance;
using plynth::kDefaultLightDistance;
using plynth::kDefaultOpeningsRadius;
using plynth::cli::kExitBadArguments;
using plynth::cli::kExitFailed;
using plynth::cli::kExitOk;
using plynth::cli::testing::errorCode;
using plynth::cli::testing::installFakeBlender;
using plynth::cli::testing::Outcome;
using plynth::cli::testing::readFile;
using plynth::cli::testing::Sample;
using plynth::cli::testing::ScopedEnvironment;
using plynth::cli::testing::utf8;

namespace {

// Checks a JSON value against a schema file of the repository.
void requireSchema(const std::string& file, nlohmann::json value) {
    // The answers add "budget_line" next to the saved fields; the saved files do not have it.
    if (value.is_object()) {
        value.erase("budget_line");
    }
    std::ifstream in(fs::path(PLYNTH_SCHEMA_DIR) / file);
    nlohmann::json_schema::json_validator validator;
    validator.set_root_schema(nlohmann::json::parse(in));
    REQUIRE_NOTHROW(validator.validate(value));
}

// The quoted parts of a command, in order: the script, then its arguments.
std::vector<std::string> quotedParts(const std::string& command) {
    std::vector<std::string> parts;
    std::size_t at = 0;
    while ((at = command.find('"', at)) != std::string::npos) {
        const std::size_t end = command.find('"', at + 1);
        if (end == std::string::npos) {
            break;
        }
        parts.push_back(command.substr(at + 1, end - at - 1));
        at = end + 1;
    }
    return parts;
}

// Plays the Plynth script inside the fake editor: reads the job the command names and writes a result the way the
// real script does. It remembers the assets and actors of earlier runs, so a second send updates them.
class FakeLinkScript {
public:
    // Runs one command and returns the lines the editor prints.
    std::vector<std::pair<std::string, std::string>> run(const std::string& command) {
        std::lock_guard lock(mutex_);
        ++runs_;
        const std::vector<std::string> parts = quotedParts(command);
        if (parts.size() != 2) {
            return {{"Error", "plynth_link: error bad_job"}};
        }
        const nlohmann::json job = nlohmann::json::parse(readFile(plynth::pathFromUtf8(parts[1])), nullptr, false);
        if (job.is_discarded() || !job.is_object()) {
            return {{"Error", "plynth_link: error bad_job"}};
        }
        job_ = job;
        const std::string content = job.at("content_path").get<std::string>();
        nlohmann::json result = {{"format", "plynth-unreal-result"}, {"version", 1}, {"job_id", job.at("job_id")},
                                 {"ok", true}, {"error", nullptr}, {"engine_version", "5.8.0-test"},
                                 {"project_name", "Game"}, {"content_path", content},
                                 {"assets", nlohmann::json::array()}, {"actors", nlohmann::json::array()},
                                 {"checks", nlohmann::json::array()}, {"screenshot", nullptr}, {"ms", 900}};
        if (job.at("action") == "remove") {
            // A remove takes the actors out, and with the folder the assets too.
            result["version"] = 2;
            for (const std::string& label : actors_) {
                result["actors"].push_back({{"label", label}, {"asset", content + "/BP_Game"}, {"action", "removed"}});
            }
            actors_.clear();
            if (job.at("remove").at("folder").get<bool>()) {
                for (const std::string& path : assets_) {
                    result["assets"].push_back({{"path", path}, {"kind", "static_mesh"}, {"action", "removed"}});
                }
                assets_.clear();
                result["used_elsewhere"] = nlohmann::json::array({"/Game/Maps/L_Town"});
            }
            result["removed"] = true;
            std::ofstream(plynth::pathFromUtf8(job.at("result_file").get<std::string>()), std::ios::binary) << result.dump(2);
            return {{"Info", "plynth_link: ok"}};
        }
        if (job.at("action") == "clean_shared") {
            // A shared clean lists what nothing uses (a dry run) or deletes it, and keeps what a building uses.
            result["version"] = 2;
            const bool dryRun = job.at("clean").at("dry_run").get<bool>();
            const std::string shared = "/Game/Plynth/Shared/";
            result["assets"].push_back({{"path", shared + "Materials/MI_used_0a1b2c3d"}, {"kind", "material_instance"}, {"action", "unchanged"}});
            for (const std::string& path : {shared + "Materials/MI_free_1a2b3c4d", shared + "Textures/T_free_C_5f6a7b8c"}) {
                // A confirmed list limits the delete to the assets on it.
                bool confirmed = true;
                if (job.at("clean").contains("only")) {
                    confirmed = false;
                    for (const auto& listed : job.at("clean").at("only")) confirmed = confirmed || listed == path;
                }
                result["assets"].push_back({{"path", path}, {"kind", path.find("Materials") != std::string::npos ? "material_instance" : "texture"},
                                            {"action", dryRun ? "would_remove" : (confirmed ? "removed" : "unchanged")}});
            }
            std::ofstream(plynth::pathFromUtf8(job.at("result_file").get<std::string>()), std::ios::binary) << result.dump(2);
            return {{"Info", "plynth_link: ok"}};
        }
        const auto asset = [&](const std::string& path, const char* kind) {
            const bool known = !assets_.insert(path).second;
            result["assets"].push_back({{"path", path}, {"kind", kind}, {"action", known ? "updated" : "created"}});
        };
        for (const nlohmann::json& mesh : job.at("meshes")) {
            bool first = true;
            for (const nlohmann::json& entry : mesh.at("assets")) {
                const std::string name = entry.at("asset").get<std::string>();
                const std::string path = content + "/Meshes/" + name;
                asset(path, "static_mesh");
                const std::string label = first ? mesh.at("actor").get<std::string>() : name;
                first = false;
                const bool kept = !actors_.insert(label).second;
                result["actors"].push_back({{"label", label}, {"asset", path}, {"action", kept ? "kept" : "spawned"}});
            }
        }
        result["user_slots"] = nlohmann::json::array();
        if (job.at("materials_file").is_string()) {
            const fs::path file = plynth::pathFromUtf8(job.at("source_folder").get<std::string>()) /
                                  plynth::pathFromUtf8(job.at("materials_file").get<std::string>());
            const nlohmann::json materials = nlohmann::json::parse(readFile(file), nullptr, false);
            if (materials.is_object()) {
                std::set<std::string> blends;
                for (const nlohmann::json& material : materials.at("materials")) {
                    asset(content + "/Materials/MI_" + material.at("key").get<std::string>(), "material_instance");
                    blends.insert(material.value("blend", "opaque"));
                }
                result["shader_permutations"] = blends.size();
            }
        }
        if (job.at("checks").is_object()) {
            result["checks"].push_back({{"id", "scale"}, {"status", "pass"}, {"message", "The building has the size of its walls."}});
            result["checks"].push_back({{"id", "collision"}, {"status", "fail"}, {"message", "One mesh has no collision."}});
            result["screenshot"] = job.at("checks").at("screenshot");
            if (job.at("checks").at("swap_probe").is_string()) {
                const std::string slot = job.at("checks").at("swap_probe").get<std::string>();
                const std::string mesh = content + "/Meshes/" + job.at("meshes").at(0).at("assets").at(0).at("asset").get<std::string>();
                result["user_slots"].push_back({{"mesh", mesh}, {"slot", slot},
                                                {"material", "/Engine/BasicShapes/BasicShapeMaterial"},
                                                {"state", slot.starts_with("Gone") ? "gone" : "kept"}});
            }
        }
        if (interior_.is_object()) result["interior"] = interior_;
        if (boxes_ > 0) {
            result["version"] = 2;
            result["stand_ins"] = boxes_;
            boxes_ = 0;
        }
        if (job.value("packed_level", false)) {
            result["packed"] = {{"blueprint", content + "/BPP_Game"}, {"level", content + "/LV_Game_Packed"}};
        }
        std::ofstream(plynth::pathFromUtf8(job.at("result_file").get<std::string>()), std::ios::binary) << result.dump(2);
        return {{"Info", "plynth_link: ok"}};
    }

    // How many commands it ran.
    int runs() {
        std::lock_guard lock(mutex_);
        return runs_;
    }

    // The last job it read.
    nlohmann::json job() {
        std::lock_guard lock(mutex_);
        return job_;
    }

    // Makes the next job answer that it left library meshes as plain boxes, as the first send of a building does.
    void leaveBoxes(int count) {
        std::lock_guard lock(mutex_);
        boxes_ = count;
    }

    // Makes every later send answer with an "interior" entry, as a send that split the inside off does.
    void splitInterior(const nlohmann::json& dataLayer) {
        std::lock_guard lock(mutex_);
        interior_ = nlohmann::json{{"blueprint", "/Game/Plynth/Game/BP_Game_Interior"}, {"data_layer", dataLayer}};
    }

private:
    std::mutex mutex_;
    std::set<std::string> assets_;
    std::set<std::string> actors_;
    nlohmann::json job_;
    nlohmann::json interior_;
    int runs_ = 0;
    int boxes_ = 0;
};

// The process file of one test's fake Unreal editors, in a folder of its own that also holds their projects.
std::string unrealProcessFile(const std::string& name) {
    const fs::path folder = fs::temp_directory_path() / ("plynth-cli-unreal-" + std::to_string(_getpid()) + "-" + name);
    std::error_code ignored;
    fs::remove_all(folder, ignored);
    fs::create_directories(folder);
    return utf8(folder / "unreal-processes.json");
}

// A built square room with a fake Blender, the stand in link script and a fake Unreal editor on the test's own
// port, listed in the test's own process file so the link sees it and no real editor.
struct LinkSample {
    LinkSample(const std::string& name, int editorPort)
        : port(editorPort),
          endpoint("PLYNTH_UNREAL_PROCESSES", unrealProcessFile(name)),
          sample(name) {
        scripts = sample.temp.path() / "unreal";
        fs::create_directories(scripts);
        std::ofstream(scripts / "plynth_link.py") << "# stand in for the link script\n";
        scriptsVariable = std::make_unique<ScopedEnvironment>("PLYNTH_UNREAL_SCRIPTS", utf8(scripts));
        sample.drawRoomSquare();
        fake = installFakeBlender(sample.temp.path() / "fb", "5.2.0");
        REQUIRE(build().exitCode == kExitOk);
    }

    // Runs build with the fake Blender and any extra options.
    Outcome build(std::vector<std::string> extra = {}) const {
        std::vector<std::string> args = {"build", "--blender", utf8(fake)};
        args.insert(args.end(), extra.begin(), extra.end());
        return sample.run(args);
    }

    // Runs "link unreal <args>" on the project.
    Outcome link(std::vector<std::string> args) const {
        args.insert(args.begin(), {"link", "unreal"});
        return sample.run(args);
    }

    // Runs "link unreal send" with the fake Blender and any extra options.
    Outcome send(std::vector<std::string> extra = {}) const {
        std::vector<std::string> args = {"send"};
        args.insert(args.end(), extra.begin(), extra.end());
        return link(args);
    }

    // Starts a fake editor with a project open. A second call replaces the first editor.
    void openEditor(const std::string& project) {
        editor.reset();
        editor = std::make_unique<plynth::test::FakeUnrealEditor>(
            port, project, [this](const std::string& command) { return script.run(command); });
        REQUIRE(editor->ready());
    }

    void closeEditor() { editor.reset(); }

    // Sets the fake Blender's mode.
    void setMode(const std::string& mode) const { std::ofstream(fake.parent_path() / "fake_mode.txt") << mode; }

    fs::path work() const { return sample.folder / "build" / "links" / "unreal"; }
    fs::path outFolder() const { return work() / "out"; }

    // The saved export-options.json, or an empty object when there is none.
    nlohmann::json options() const {
        const fs::path file = sample.folder / "export-options.json";
        return fs::exists(file) ? nlohmann::json::parse(readFile(file)) : nlohmann::json::object();
    }

    // The file in the link's output folder whose name ends with the suffix, or an empty path.
    fs::path outEnding(const std::string& suffix) const {
        std::error_code ignored;
        for (const auto& entry : fs::directory_iterator(outFolder(), ignored)) {
            if (entry.path().filename().string().ends_with(suffix)) {
                return entry.path();
            }
        }
        return {};
    }

    plynth::cli::testing::GuardedSettingsReset reset;
    int port;
    ScopedEnvironment endpoint;
    Sample sample;
    fs::path scripts;
    std::unique_ptr<ScopedEnvironment> scriptsVariable;
    fs::path fake;
    FakeLinkScript script;
    std::unique_ptr<plynth::test::FakeUnrealEditor> editor;
};

// Makes a library in the sample's folder and sets it in the settings.
fs::path useLibrary(const LinkSample& flat) {
    const fs::path library = flat.sample.temp.path() / "Library";
    REQUIRE(plynth::cli::testing::runChecked({"library", "init", utf8(library), "--use"}).exitCode == kExitOk);
    return library;
}

// Puts a door on w2 and gives it a custom shape that only the library folder defines. The id is used by no other
// test, so nothing else in this process has registered it.
void addCustomShapeDoor(const LinkSample& flat, const fs::path& shapesFolder, const std::string& id) {
    fs::create_directories(shapesFolder);
    std::ofstream(shapesFolder / (id + ".shape.json"))
        << R"({"format":"plynth-shape","version":1,"id":")" << id
        << R"(","name":"Pentagon","outline":[[0,0],[1,0],[1,0.7],[0.5,1],[0,0.7]]})";
    REQUIRE(flat.sample.run({"opening", "add", "--wall", "w2", "--offset", "2"}).exitCode == kExitOk);
    std::string plan = readFile(flat.sample.folder / "plan.json");
    const std::size_t at = plan.find("\"shape\": \"rectangle\"");
    REQUIRE(at != std::string::npos);
    plan.replace(at, std::string("\"shape\": \"rectangle\"").size(), "\"shape\": \"" + id + "\"");
    std::ofstream(flat.sample.folder / "plan.json", std::ios::binary) << plan;
}

// Copies a library to a second folder no command in this process has registered the shapes of, which stands in
// for a fresh process.
fs::path freshCopy(const fs::path& library) {
    const fs::path copy = library.parent_path() / (library.filename().string() + "Fresh");
    fs::copy(library, copy, fs::copy_options::recursive);
    return copy;
}

}

TEST_CASE("help lists the link commands", "[cli][link]") {
    const auto outcome = plynth::cli::testing::runChecked({"help"});
    REQUIRE(outcome.exitCode == kExitOk);
    for (const char* words : {"link list", "link unreal status", "link unreal send", "link unreal sync", "link unreal set",
                              "link unreal unlink", "link unreal remove", "link unreal clean", "link unreal report"}) {
        INFO(words);
        CHECK(outcome.text.find(std::string("\"") + words + "\"") != std::string::npos);
    }
}

TEST_CASE("link list names the Unreal Engine link and the project's settings", "[cli][link]") {
    Sample sample("link-list");
    const auto outside = plynth::cli::testing::runChecked({"link", "list"}, sample.temp.path());
    REQUIRE(outside.exitCode == kExitOk);
    const auto& links = outside.answer.at("result").at("links");
    REQUIRE(links.size() >= 1);
    const auto unreal = std::find_if(links.begin(), links.end(), [](const auto& l) { return l.at("id") == "unreal"; });
    REQUIRE(unreal != links.end());
    CHECK(unreal->at("name") == "Unreal Engine");
    CHECK(unreal->at("profile") == "unreal");
    CHECK(unreal->at("settings").is_null());

    const auto inside = sample.run({"link", "list"});
    REQUIRE(inside.exitCode == kExitOk);
    const auto& settings = inside.answer.at("result").at("links").at(0).at("settings");
    CHECK(settings.at("pack_materials") == true);
    CHECK(settings.at("grouped").is_null());
    CHECK(settings.at("kit") == true);
    CHECK(settings.at("gameplay") == false);
    CHECK(settings.at("starter_level") == true);
    CHECK(settings.at("sync_after_build") == true);
    CHECK(settings.at("auto_sync") == true);
    CHECK(settings.at("live_sync") == true);
    CHECK(settings.at("send") == nlohmann::json::array({"shell", "openings", "props"}));
    CHECK(settings.at("target").is_null());
}

TEST_CASE("link unreal set switches the starter level and keeps it in the options file", "[cli][link]") {
    LinkSample flat("link-starter", 7049);
    const auto off = flat.link({"set", "--starter-level", "off"});
    REQUIRE(off.exitCode == kExitOk);
    CHECK(off.answer.at("result").at("settings").at("starter_level") == false);
    nlohmann::json saved = flat.options();
    requireSchema("export-options.schema.json", saved);
    CHECK(saved.at("links").at("unreal").at("starter_level") == false);
    CHECK(flat.link({"status"}).answer.at("result").at("settings").at("starter_level") == false);
    const auto on = flat.link({"set", "--starter-level", "on"});
    REQUIRE(on.exitCode == kExitOk);
    CHECK(on.answer.at("result").at("settings").at("starter_level") == true);
    CHECK(flat.link({"set", "--starter-level", "maybe"}).exitCode != kExitOk);
}

TEST_CASE("link unreal set switches the atlas, trim sheets and wear bake and keeps them in the options file", "[cli][link][sheets]") {
    LinkSample flat("link-sheets", 7061);
    const auto before = flat.link({"status"});
    REQUIRE(before.exitCode == kExitOk);
    CHECK(before.answer.at("result").at("settings").at("atlas") == false);
    CHECK(before.answer.at("result").at("settings").at("trim_sheets") == false);
    CHECK(before.answer.at("result").at("settings").at("bake_wear") == false);

    const auto on = flat.link({"set", "--atlas", "on", "--bake-wear", "on"});
    REQUIRE(on.exitCode == kExitOk);
    const auto& settings = on.answer.at("result").at("settings");
    CHECK(settings.at("atlas") == true);
    CHECK(settings.at("trim_sheets") == false);
    CHECK(settings.at("bake_wear") == true);
    nlohmann::json saved = flat.options();
    requireSchema("export-options.schema.json", saved);
    CHECK(saved.at("shared").at("atlas") == true);
    CHECK(saved.at("shared").at("bake_wear") == true);
    CHECK_FALSE(saved.at("shared").contains("trim_sheets"));
    CHECK(saved.at("links").empty());
    CHECK(on.answer.at("result").at("note").get<std::string>().find("shared export choices") != std::string::npos);

    const auto off = flat.link({"set", "--atlas", "off", "--bake-wear", "off", "--trim-sheets", "on"});
    REQUIRE(off.exitCode == kExitOk);
    nlohmann::json again = flat.options();
    CHECK_FALSE(again.at("shared").contains("atlas"));
    CHECK(again.at("shared").at("trim_sheets") == true);
    CHECK(flat.link({"set", "--atlas", "maybe"}).exitCode != kExitOk);
}

TEST_CASE("link unreal set stores the variation of the Blueprint and of placed copies, far glass and fake interiors", "[cli][link][looks]") {
    LinkSample flat("link-looks", 7184);
    const auto before = flat.link({"status"});
    REQUIRE(before.exitCode == kExitOk);
    const auto& defaults = before.answer.at("result").at("settings");
    CHECK(defaults.at("variation") == nlohmann::json::parse(R"({"tint": [1.0, 1.0, 1.0], "wear": 0.0, "dirt": 0.0, "random": 0.0})"));
    CHECK(defaults.at("copy_variations").empty());
    CHECK(defaults.at("far_glass_distance") == kDefaultFarGlassDistance);
    CHECK(defaults.at("far_version") == true);
    CHECK(defaults.at("fake_interiors") == false);
    CHECK(defaults.at("interiors_folder").is_null());

    const auto varied = flat.link({"set", "--tint", "1,0.9,0.8", "--dirt", "0.4", "--random", "0.5"});
    REQUIRE(varied.exitCode == kExitOk);
    const auto& settings = varied.answer.at("result").at("settings");
    CHECK(settings.at("variation").at("tint") == nlohmann::json::array({1.0, 0.9, 0.8}));
    CHECK(settings.at("variation").at("dirt") == 0.4);
    CHECK(settings.at("variation").at("wear") == 0.0);
    CHECK(settings.at("variation").at("random") == 0.5);

    const auto copy = flat.link({"set", "--copy", "Villa 2", "--wear", "0.7"});
    REQUIRE(copy.exitCode == kExitOk);
    const auto& copies = copy.answer.at("result").at("settings").at("copy_variations");
    CHECK(copies.at("Villa 2").at("wear") == 0.7);
    CHECK(copies.at("Villa 2").at("tint") == nlohmann::json::array({1.0, 1.0, 1.0}));
    CHECK(copy.answer.at("result").at("settings").at("variation").at("dirt") == 0.4);

    const auto farOn = flat.link({"set", "--far-glass", "on", "--fake-interiors", "on"});
    REQUIRE(farOn.exitCode == kExitOk);
    CHECK(farOn.answer.at("result").at("settings").at("far_glass_distance") == kDefaultFarGlassDistance);
    CHECK(farOn.answer.at("result").at("settings").at("fake_interiors") == true);
    REQUIRE(flat.link({"set", "--far-glass", "85.5"}).exitCode == kExitOk);
    fs::create_directories(flat.sample.folder / "rooms");
    const auto folder = flat.link({"set", "--interiors-folder", utf8(flat.sample.folder / "rooms")});
    REQUIRE(folder.exitCode == kExitOk);
    CHECK_FALSE(folder.answer.at("result").at("settings").at("interiors_folder").is_null());

    nlohmann::json saved = flat.options();
    requireSchema("export-options.schema.json", saved);
    const auto& link = saved.at("links").at("unreal");
    CHECK(link.at("variation").at("random") == 0.5);
    CHECK(link.at("copy_variations").at("Villa 2").at("wear") == 0.7);
    CHECK(link.at("far_glass_distance") == 85.5);
    CHECK(link.at("fake_interiors") == true);
    CHECK(link.contains("interiors_folder"));

    const std::string kept = readFile(flat.sample.folder / "export-options.json");
    CHECK(flat.link({"set", "--tint", "1,1"}).exitCode == kExitBadArguments);
    CHECK(flat.link({"set", "--tint", "1,1,9"}).exitCode == kExitBadArguments);
    CHECK(flat.link({"set", "--wear", "1.5"}).exitCode == kExitBadArguments);
    CHECK(flat.link({"set", "--dirt", "lots"}).exitCode == kExitBadArguments);
    CHECK(flat.link({"set", "--far-glass", "-3"}).exitCode == kExitBadArguments);
    CHECK(flat.link({"set", "--copy", "Villa 2"}).exitCode == kExitBadArguments);
    CHECK(flat.link({"set", "--fake-interiors", "maybe"}).exitCode != kExitOk);
    const auto nowhere = flat.link({"set", "--interiors-folder", utf8(flat.sample.folder / "nowhere")});
    CHECK(nowhere.exitCode != kExitOk);
    CHECK(errorCode(nowhere) == "not_found");
    const auto unknown = flat.link({"set", "--copy-clear", "Villa 9"});
    CHECK(errorCode(unknown) == "not_found");
    CHECK(readFile(flat.sample.folder / "export-options.json") == kept);

    REQUIRE(flat.link({"set", "--copy-clear", "Villa 2", "--far-glass", "off", "--fake-interiors", "off",
                       "--interiors-folder", "rooms", "--tint", "1,1,1", "--dirt", "0", "--random", "0"}).exitCode == kExitOk);
    const nlohmann::json after = flat.options();
    const nlohmann::json back = after.contains("links") && after.at("links").contains("unreal")
        ? after.at("links").at("unreal") : nlohmann::json::object();
    for (const char* key : {"variation", "copy_variations", "fake_interiors", "interiors_folder"}) {
        CHECK_FALSE(back.contains(key));
    }
    CHECK(back.at("far_glass_distance") == 0.0);
    CHECK(flat.link({"status"}).answer.at("result").at("settings").at("far_glass_distance") == 0.0);
    REQUIRE(flat.link({"set", "--far-glass", "on"}).exitCode == kExitOk);
    const nlohmann::json on = flat.options();
    CHECK_FALSE((on.contains("links") && on.at("links").contains("unreal") && on.at("links").at("unreal").contains("far_glass_distance")));
    CHECK(flat.link({"status"}).answer.at("result").at("settings").at("far_glass_distance") == kDefaultFarGlassDistance);
}

TEST_CASE("a send carries the looks in the job and asks the export for the room pictures", "[cli][link][looks]") {
    LinkSample flat("link-looks-send", 7185);
    flat.openEditor("Game");
    REQUIRE(flat.send().exitCode == kExitOk);
    nlohmann::json plain = nlohmann::json::parse(readFile(flat.work() / "unreal_job.json"));
    REQUIRE(plain.contains("looks"));
    CHECK(plain.at("looks").at("far_glass").at("distance") == kDefaultFarGlassDistance);
    CHECK(plain.at("looks").at("variation").is_null());
    CHECK(plain.at("looks").at("fake_interiors") == false);
    CHECK_FALSE(nlohmann::json::parse(readFile(flat.work() / "link_report.json")).at("export").contains("interiors"));

    // Two pictures of one red pixel stand in for the rooms, so the test takes no pictures of its own.
    const std::array<unsigned char, 72> red{
        0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00,
        0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x02, 0x00, 0x00, 0x00, 0x90, 0x77, 0x53, 0xde, 0x00, 0x00, 0x00,
        0x0f, 0x49, 0x44, 0x41, 0x54, 0x78, 0x01, 0x01, 0x04, 0x00, 0xfb, 0xff, 0x00, 0xc8, 0x1e, 0x1e, 0x02, 0xb6,
        0x01, 0x05, 0x0e, 0x12, 0x4f, 0x29, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82};
    const fs::path rooms = flat.sample.folder / "rooms";
    fs::create_directories(rooms);
    for (const char* name : {"hall.png", "kitchen.png"}) {
        std::ofstream(rooms / name, std::ios::binary).write(reinterpret_cast<const char*>(red.data()), static_cast<std::streamsize>(red.size()));
    }
    REQUIRE(flat.link({"set", "--tint", "0.9,0.9,1", "--random", "1", "--far-glass", "40", "--fake-interiors", "on",
                       "--interiors-folder", utf8(rooms), "--bake-wear", "on"}).exitCode == kExitOk);
    REQUIRE(flat.link({"set", "--copy", "Copy_2", "--dirt", "0.8"}).exitCode == kExitOk);
    REQUIRE(flat.send().exitCode == kExitOk);
    nlohmann::json job = nlohmann::json::parse(readFile(flat.work() / "unreal_job.json"));
    requireSchema("unreal-job.schema.json", job);
    const auto& looks = job.at("looks");
    CHECK(looks.at("variation").at("tint") == nlohmann::json::array({0.9, 0.9, 1.0}));
    CHECK(looks.at("variation").at("random") == 1.0);
    REQUIRE(looks.at("copies").size() == 1);
    CHECK(looks.at("copies").at(0).at("label") == "Copy_2");
    CHECK(looks.at("copies").at(0).at("dirt") == 0.8);
    CHECK(looks.at("shape_wear") == true);
    CHECK(looks.at("far_glass").at("distance") == 40.0);
    CHECK(looks.at("fake_interiors") == true);

    // The export wrote the atlas and the file the link script finds beside the job's other files.
    const nlohmann::json interiors = nlohmann::json::parse(readFile(flat.work() / "link_report.json")).at("export").at("interiors");
    CHECK(interiors.at("rooms") == 2);
    CHECK(interiors.at("columns") == 2);
    CHECK(interiors.at("rows") == 1);
    CHECK(fs::is_regular_file(flat.outFolder() / interiors.at("atlas").get<std::string>()));
    const nlohmann::json doc = nlohmann::json::parse(readFile(plynth::pathFromUtf8(interiors.at("file").get<std::string>())));
    CHECK(doc.at("format") == "plynth-interiors");
    CHECK(doc.at("pictures").at(0).at("file") == "hall.png");
}

TEST_CASE("link unreal set stores the Nanite, distance version and light distance switches and a send carries them", "[cli][link][draw]") {
    LinkSample flat("link-draw", 7186);
    const auto before = flat.link({"status"});
    REQUIRE(before.exitCode == kExitOk);
    const auto& defaults = before.answer.at("result").at("settings");
    CHECK(defaults.at("nanite") == true);
    CHECK(defaults.at("lods") == true);
    CHECK(defaults.at("light_distance") == kDefaultLightDistance);

    flat.openEditor("Game");
    REQUIRE(flat.send().exitCode == kExitOk);
    nlohmann::json plain = nlohmann::json::parse(readFile(flat.work() / "unreal_job.json"));
    CHECK_FALSE(plain.contains("nanite"));
    CHECK_FALSE(plain.contains("lods"));
    CHECK_FALSE(plain.contains("light_distance"));

    const auto off = flat.link({"set", "--nanite", "off", "--lods", "off", "--light-distance", "25"});
    REQUIRE(off.exitCode == kExitOk);
    const auto& settings = off.answer.at("result").at("settings");
    CHECK(settings.at("nanite") == false);
    CHECK(settings.at("lods") == false);
    CHECK(settings.at("light_distance") == 25.0);
    nlohmann::json saved = flat.options();
    requireSchema("export-options.schema.json", saved);
    CHECK(saved.at("links").at("unreal").at("nanite") == false);
    CHECK(saved.at("links").at("unreal").at("lods") == false);
    CHECK(saved.at("links").at("unreal").at("light_distance") == 25.0);

    REQUIRE(flat.send().exitCode == kExitOk);
    nlohmann::json job = nlohmann::json::parse(readFile(flat.work() / "unreal_job.json"));
    requireSchema("unreal-job.schema.json", job);
    CHECK(job.at("nanite") == false);
    CHECK(job.at("lods") == false);
    CHECK(job.at("light_distance") == 25.0);

    const std::string kept = readFile(flat.sample.folder / "export-options.json");
    CHECK(flat.link({"set", "--nanite", "maybe"}).exitCode != kExitOk);
    CHECK(flat.link({"set", "--lods", "1"}).exitCode != kExitOk);
    CHECK(flat.link({"set", "--light-distance", "-5"}).exitCode == kExitBadArguments);
    CHECK(flat.link({"set", "--light-distance", "20000"}).exitCode == kExitBadArguments);
    CHECK(readFile(flat.sample.folder / "export-options.json") == kept);

    const auto never = flat.link({"set", "--light-distance", "off"});
    REQUIRE(never.exitCode == kExitOk);
    CHECK(never.answer.at("result").at("settings").at("light_distance") == 0.0);
    REQUIRE(flat.link({"set", "--nanite", "on", "--lods", "on", "--light-distance", "40"}).exitCode == kExitOk);
    const nlohmann::json back = flat.options().at("links").at("unreal");
    for (const char* key : {"nanite", "lods", "light_distance"}) CHECK_FALSE(back.contains(key));
}

TEST_CASE("link unreal set stores the small props switch and a send carries it only when off", "[cli][link][draw]") {
    LinkSample flat("link-small-props", 7211);
    const auto before = flat.link({"status"});
    REQUIRE(before.exitCode == kExitOk);
    CHECK(before.answer.at("result").at("settings").at("cheap_small_props") == true);

    flat.openEditor("Game");
    REQUIRE(flat.send().exitCode == kExitOk);
    CHECK_FALSE(nlohmann::json::parse(readFile(flat.work() / "unreal_job.json")).contains("cheap_small_props"));

    const auto off = flat.link({"set", "--cheap-small-props", "off"});
    REQUIRE(off.exitCode == kExitOk);
    CHECK(off.answer.at("result").at("settings").at("cheap_small_props") == false);
    nlohmann::json saved = flat.options();
    requireSchema("export-options.schema.json", saved);
    CHECK(saved.at("links").at("unreal").at("cheap_small_props") == false);

    REQUIRE(flat.send().exitCode == kExitOk);
    nlohmann::json job = nlohmann::json::parse(readFile(flat.work() / "unreal_job.json"));
    requireSchema("unreal-job.schema.json", job);
    CHECK(job.at("cheap_small_props") == false);

    const std::string kept = readFile(flat.sample.folder / "export-options.json");
    CHECK(flat.link({"set", "--cheap-small-props", "maybe"}).exitCode != kExitOk);
    CHECK(readFile(flat.sample.folder / "export-options.json") == kept);
    REQUIRE(flat.link({"set", "--cheap-small-props", "on"}).exitCode == kExitOk);
    CHECK_FALSE(flat.options().at("links").at("unreal").contains("cheap_small_props"));
}


TEST_CASE("link unreal set stores how doors and windows reach the game and a send carries it", "[cli][link][openings]") {
    LinkSample flat("link-openings", 7187);
    const auto before = flat.link({"status"});
    REQUIRE(before.exitCode == kExitOk);
    const auto& defaults = before.answer.at("result").at("settings");
    CHECK(defaults.at("openings") == "near");
    CHECK(defaults.at("openings_radius") == kDefaultOpeningsRadius);

    flat.openEditor("Game");
    REQUIRE(flat.send().exitCode == kExitOk);
    nlohmann::json plain = nlohmann::json::parse(readFile(flat.work() / "unreal_job.json"));
    CHECK_FALSE(plain.contains("openings"));
    CHECK_FALSE(plain.contains("openings_radius"));

    const auto always = flat.link({"set", "--openings", "always", "--openings-radius", "12"});
    REQUIRE(always.exitCode == kExitOk);
    const auto& settings = always.answer.at("result").at("settings");
    CHECK(settings.at("openings") == "always");
    CHECK(settings.at("openings_radius") == 12.0);
    nlohmann::json saved = flat.options();
    requireSchema("export-options.schema.json", saved);
    CHECK(saved.at("links").at("unreal").at("openings") == "always");
    CHECK(saved.at("links").at("unreal").at("openings_radius") == 12.0);

    REQUIRE(flat.send().exitCode == kExitOk);
    nlohmann::json job = nlohmann::json::parse(readFile(flat.work() / "unreal_job.json"));
    requireSchema("unreal-job.schema.json", job);
    CHECK(job.at("openings") == "always");
    CHECK(job.at("openings_radius") == 12.0);

    const std::string kept = readFile(flat.sample.folder / "export-options.json");
    CHECK(flat.link({"set", "--openings", "sometimes"}).exitCode != kExitOk);
    CHECK(flat.link({"set", "--openings-radius", "0"}).exitCode == kExitBadArguments);
    CHECK(flat.link({"set", "--openings-radius", "20000"}).exitCode == kExitBadArguments);
    CHECK(flat.link({"set", "--openings-radius", "far"}).exitCode == kExitBadArguments);
    CHECK(readFile(flat.sample.folder / "export-options.json") == kept);

    REQUIRE(flat.link({"set", "--openings", "near", "--openings-radius", "30"}).exitCode == kExitOk);
    const nlohmann::json back = flat.options().at("links").at("unreal");
    for (const char* key : {"openings", "openings_radius"}) CHECK_FALSE(back.contains(key));
}

TEST_CASE("link unreal set changes only the settings given and refuses bad values", "[cli][link]") {
    LinkSample flat("link-set", 7041);
    const auto set = flat.link({"set", "--pack-materials", "off", "--kit", "on"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("command") == "link unreal set");
    const auto& settings = set.answer.at("result").at("settings");
    CHECK(settings.at("pack_materials") == false);
    CHECK(settings.at("kit") == true);
    CHECK(settings.at("gameplay") == false);
    nlohmann::json saved = flat.options();
    requireSchema("export-options.schema.json", saved);
    CHECK(saved.at("links").at("unreal").at("pack_materials") == false);
    CHECK(flat.sample.run({"export", "kit"}).answer.at("result").at("enabled") == true);

    const auto automatic = flat.link({"set", "--auto-sync", "off"});
    REQUIRE(automatic.exitCode == kExitOk);
    CHECK(automatic.answer.at("result").at("settings").at("pack_materials") == false);
    CHECK(automatic.answer.at("result").at("settings").at("sync_after_build") == false);
    CHECK(automatic.answer.at("result").at("settings").at("auto_sync") == false);
    CHECK_FALSE(automatic.answer.contains("warnings"));

    const auto live = flat.link({"set", "--live-sync", "off"});
    REQUIRE(live.exitCode == kExitOk);
    CHECK(live.answer.at("result").at("settings").at("live_sync") == false);
    CHECK(live.answer.at("result").at("settings").at("auto_sync") == false);
    saved = flat.options();
    requireSchema("export-options.schema.json", saved);
    CHECK(saved.at("links").at("unreal").at("live_sync") == false);

    const std::string before = readFile(flat.sample.folder / "export-options.json");
    const auto nothing = flat.link({"set"});
    CHECK(nothing.exitCode == kExitBadArguments);
    CHECK(errorCode(nothing) == "bad_arguments");
    const auto maybe = flat.link({"set", "--kit", "maybe", "--gameplay", "on"});
    CHECK(maybe.exitCode == kExitBadArguments);
    CHECK(readFile(flat.sample.folder / "export-options.json") == before);

    REQUIRE(flat.sample.run({"export", "gameplay", "on"}).exitCode == kExitOk);
    CHECK(flat.link({"status"}).answer.at("result").at("settings").at("gameplay") == true);
}

TEST_CASE("link unreal set stores the split and the outside only version, off by default", "[cli][link][exterior]") {
    LinkSample flat("link-set-exterior", 7075);
    const auto before = flat.link({"status"}).answer.at("result").at("settings");
    CHECK(before.at("split_interior") == false);
    CHECK(before.at("exterior_version") == false);

    const auto set = flat.link({"set", "--split-interior", "on", "--exterior-version", "on"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("result").at("settings").at("split_interior") == true);
    CHECK(set.answer.at("result").at("settings").at("exterior_version") == true);
    nlohmann::json saved = flat.options();
    requireSchema("export-options.schema.json", saved);
    CHECK(saved.at("shared").at("split_interior") == true);
    CHECK(saved.at("shared").at("exterior_version") == true);

    const auto one = flat.link({"set", "--exterior-version", "off"});
    REQUIRE(one.exitCode == kExitOk);
    CHECK(one.answer.at("result").at("settings").at("split_interior") == true);
    CHECK(one.answer.at("result").at("settings").at("exterior_version") == false);
    CHECK_FALSE(flat.options().at("shared").contains("exterior_version"));

    const std::string kept = readFile(flat.sample.folder / "export-options.json");
    CHECK(flat.link({"set", "--split-interior", "maybe"}).exitCode == kExitBadArguments);
    CHECK(readFile(flat.sample.folder / "export-options.json") == kept);
}

TEST_CASE("link unreal set stores what to send, takes the older --sync with a note and refuses a grouped switch", "[cli][link][sync]") {
    LinkSample flat("link-set-send", 7071);
    const auto stored = flat.link({"set", "--send", "shell, props"});
    REQUIRE(stored.exitCode == kExitOk);
    CHECK(stored.answer.at("result").at("settings").at("send") == nlohmann::json::array({"shell", "props"}));
    nlohmann::json saved = flat.options();
    requireSchema("export-options.schema.json", saved);
    CHECK(saved.at("links").at("unreal").at("send") == nlohmann::json::array({"shell", "props"}));
    CHECK(flat.link({"status"}).answer.at("result").at("settings").at("send") == nlohmann::json::array({"shell", "props"}));

    const std::string before = readFile(flat.sample.folder / "export-options.json");
    CHECK(flat.link({"set", "--send", "walls"}).exitCode == kExitBadArguments);
    CHECK(flat.link({"set", "--send", ""}).exitCode == kExitBadArguments);
    CHECK(flat.link({"set", "--auto-sync", "on", "--sync", "on"}).exitCode == kExitBadArguments);
    const auto grouped = flat.link({"set", "--grouped", "on"});
    CHECK(grouped.exitCode != kExitOk);
    CHECK(errorCode(grouped) == "invalid_value");
    CHECK(readFile(flat.sample.folder / "export-options.json") == before);

    const auto old = flat.link({"set", "--sync", "off"});
    REQUIRE(old.exitCode == kExitOk);
    CHECK(old.answer.at("result").at("settings").at("auto_sync") == false);
    REQUIRE(old.answer.at("warnings").size() == 1);
    CHECK(old.answer.at("warnings").at(0).at("code") == "flag_renamed");
    CHECK(old.answer.at("result").at("settings").at("send") == nlohmann::json::array({"shell", "props"}));

    const auto all = flat.link({"set", "--send", "shell,openings,props"});
    REQUIRE(all.exitCode == kExitOk);
    CHECK_FALSE(flat.options().at("links").at("unreal").contains("send"));
}

TEST_CASE("link unreal set stores the classes, World Partition settings and building type, and a send carries them", "[cli][link][game]") {
    LinkSample flat("link-set-game", 7083);
    const auto stored = flat.link({"set", "--door-class", "/Game/Gameplay/BP_MyDoor", "--light-class", "/Game/Gameplay/BP_MyLamp",
                                   "--spatially-loaded", "off", "--hlod-layer", "/Game/Plynth/HLOD_Plynth_Buildings",
                                   "--building-type", "Corner shop"});
    REQUIRE(stored.exitCode == kExitOk);
    const auto& settings = stored.answer.at("result").at("settings");
    CHECK(settings.at("door_class") == "/Game/Gameplay/BP_MyDoor");
    CHECK(settings.at("window_class").is_null());
    CHECK(settings.at("light_class") == "/Game/Gameplay/BP_MyLamp");
    CHECK(settings.at("spatially_loaded") == false);
    CHECK(settings.at("hlod_layer") == "/Game/Plynth/HLOD_Plynth_Buildings");
    CHECK(settings.at("building_type") == "Corner shop");
    nlohmann::json saved = flat.options();
    requireSchema("export-options.schema.json", saved);
    CHECK(saved.at("links").at("unreal").at("door_class") == "/Game/Gameplay/BP_MyDoor");
    CHECK(saved.at("links").at("unreal").at("building_type") == "Corner shop");
    CHECK(flat.link({"status"}).answer.at("result").at("settings").at("light_class") == "/Game/Gameplay/BP_MyLamp");

    flat.openEditor("Game");
    REQUIRE(flat.send({}).exitCode == kExitOk);
    const nlohmann::json job = flat.script.job();
    CHECK(job.at("blueprint").at("classes") ==
          nlohmann::json{{"door", "/Game/Gameplay/BP_MyDoor"}, {"window", nullptr}, {"light", "/Game/Gameplay/BP_MyLamp"}});
    CHECK(job.at("blueprint").at("type") == "Corner shop");
    CHECK(job.at("world") == nlohmann::json{{"spatially_loaded", false}, {"hlod_layer", "/Game/Plynth/HLOD_Plynth_Buildings"}});

    const std::string before = readFile(flat.sample.folder / "export-options.json");
    CHECK(flat.link({"set", "--door-class", "BP_MyDoor"}).exitCode == kExitBadArguments);
    CHECK(flat.link({"set", "--hlod-layer", "/Game/My Layer"}).exitCode == kExitBadArguments);
    CHECK(flat.link({"set", "--building-type", "Shop/Office"}).exitCode == kExitBadArguments);
    CHECK(flat.link({"set", "--spatially-loaded", "maybe"}).exitCode == kExitBadArguments);
    CHECK(readFile(flat.sample.folder / "export-options.json") == before);

    const auto cleared = flat.link({"set", "--door-class", "none", "--light-class", "none", "--hlod-layer", "none",
                                    "--building-type", "none", "--spatially-loaded", "on"});
    REQUIRE(cleared.exitCode == kExitOk);
    CHECK(cleared.answer.at("result").at("settings").at("door_class").is_null());
    CHECK(cleared.answer.at("result").at("settings").at("building_type").is_null());
    const nlohmann::json after = flat.options();
    CHECK_FALSE(after.at("links").at("unreal").contains("door_class"));
    CHECK_FALSE(after.at("links").at("unreal").contains("hlod_layer"));
    CHECK_FALSE(after.at("links").at("unreal").contains("spatially_loaded"));
}

TEST_CASE("link unreal send puts the building into the open editor and links it", "[cli][link]") {
    LinkSample flat("link-send", 7042);
    flat.openEditor("Game");
    const auto sent = flat.send();
    REQUIRE(sent.exitCode == kExitOk);
    CHECK(sent.answer.at("command") == "link unreal send");
    const auto& report = sent.answer.at("result");
    requireSchema("link-report.schema.json", report);
    CHECK(report.at("status").at("code") == "ok");
    CHECK(report.at("skipped") == false);
    CHECK(report.at("target").at("project_name") == "Game");
    CHECK(report.at("export").at("profile") == "unreal");
    CHECK(report.at("content_path").get<std::string>().starts_with("/Game/Plynth/"));
    REQUIRE_FALSE(report.at("assets").empty());
    CHECK(report.at("assets").at(0).at("action") == "created");
    CHECK(report.at("actors").at(0).at("action") == "spawned");
    CHECK(report.at("shader_permutations").get<int>() >= 1);
    CHECK(flat.script.runs() == 1);
    CHECK(fs::exists(flat.work() / "unreal_job.json"));
    CHECK(fs::exists(flat.work() / "link_report.json"));
    CHECK(sent.progress.find("\"stage\":\"delivering\"") != std::string::npos);
    CHECK(flat.options().at("links").at("unreal").at("target").at("project_name") == "Game");

    const auto status = flat.link({"status"});
    REQUIRE(status.exitCode == kExitOk);
    const auto& shown = status.answer.at("result");
    CHECK(shown.at("link") == "unreal");
    CHECK(shown.at("target_open") == true);
    CHECK(shown.at("search_problem").is_null());
    REQUIRE(shown.at("editors").size() == 1);
    CHECK(shown.at("editors").at(0).at("id") == flat.editor->nodeId());
    CHECK(shown.at("editors").at(0).at("is_target") == true);
    CHECK(shown.at("settings").at("target").at("project_name") == "Game");
    CHECK(shown.at("last_report").at("job_id") == report.at("job_id"));

    const auto again = flat.link({"report"});
    REQUIRE(again.exitCode == kExitOk);
    requireSchema("link-report.schema.json", again.answer.at("result"));
    CHECK(again.answer.at("result").at("job_id") == report.at("job_id"));
    CHECK(again.answer.at("result").at("shader_permutations") == report.at("shader_permutations"));
}

TEST_CASE("a building named like a shared folder of Content/Plynth is sent to a folder of its own", "[cli][link]") {
    LinkSample kit("link-reserved", 7091);
    const fs::path file = kit.sample.folder / "project.json";
    nlohmann::json project = nlohmann::json::parse(readFile(file));
    project["name"] = "Kit";
    std::ofstream(file, std::ios::binary) << project.dump(2);
    REQUIRE(kit.build({"--no-sync"}).exitCode == kExitOk);
    kit.openEditor("Game");
    const auto sent = kit.send();
    REQUIRE(sent.exitCode == kExitOk);
    CHECK(sent.answer.at("result").at("content_path") == "/Game/Plynth/Kit_Building");
    const nlohmann::json job = nlohmann::json::parse(readFile(kit.work() / "unreal_job.json"));
    CHECK(job.at("building") == "Kit_Building");
}


TEST_CASE("a second send updates the assets in place and keeps the actors", "[cli][link]") {
    LinkSample flat("link-twice", 7067);
    flat.openEditor("Game");
    REQUIRE(flat.send().exitCode == kExitOk);
    const auto second = flat.send({"--quiet"});
    REQUIRE(second.exitCode == kExitOk);
    CHECK(second.progress.empty());
    for (const auto& asset : second.answer.at("result").at("assets")) {
        CHECK(asset.at("action") == "updated");
    }
    for (const auto& actor : second.answer.at("result").at("actors")) {
        CHECK(actor.at("action") == "kept");
    }
    CHECK(flat.script.runs() == 2);
}

TEST_CASE("link unreal send --what picks the parts, --part still works with a note", "[cli][link][sync]") {
    LinkSample flat("link-what", 7072);
    flat.openEditor("Game");
    const auto shell = flat.send({"--what", "shell"});
    REQUIRE(shell.exitCode == kExitOk);
    CHECK(flat.script.job().at("send") == nlohmann::json{{"shell", true}, {"openings", false}, {"props", false}});
    CHECK(shell.answer.at("result").at("parts") == nlohmann::json::array({"shell"}));
    CHECK_FALSE(shell.answer.contains("warnings"));

    const auto two = flat.send({"--what", "openings,props"});
    REQUIRE(two.exitCode == kExitOk);
    CHECK(flat.script.job().at("send") == nlohmann::json{{"shell", false}, {"openings", true}, {"props", true}});

    const auto old = flat.send({"--part", "parts"});
    REQUIRE(old.exitCode == kExitOk);
    CHECK(flat.script.job().at("send") == nlohmann::json{{"shell", false}, {"openings", true}, {"props", true}});
    REQUIRE(old.answer.at("warnings").size() == 1);
    CHECK(old.answer.at("warnings").at(0).at("code") == "flag_renamed");

    const int runs = flat.script.runs();
    CHECK(flat.send({"--what", "doors"}).exitCode == kExitBadArguments);
    CHECK(flat.send({"--what", "shell", "--part", "all"}).exitCode == kExitBadArguments);
    CHECK(flat.send({"--part", "everything"}).exitCode == kExitBadArguments);
    CHECK(flat.script.runs() == runs);
}

TEST_CASE("the send, sync and report answers carry the interior entry only when the send split the inside off", "[cli][link][interior]") {
    LinkSample flat("link-interior", 7066);
    flat.openEditor("Game");
    const auto plain = flat.send();
    REQUIRE(plain.exitCode == kExitOk);
    CHECK_FALSE(plain.answer.at("result").contains("interior"));

    flat.script.splitInterior("/Game/Plynth/DataLayers/DL_Plynth_Interiors");
    const auto sent = flat.send();
    REQUIRE(sent.exitCode == kExitOk);
    requireSchema("link-report.schema.json", sent.answer.at("result"));
    CHECK(sent.answer.at("result").at("interior") ==
          nlohmann::json{{"blueprint", "/Game/Plynth/Game/BP_Game_Interior"}, {"data_layer", "/Game/Plynth/DataLayers/DL_Plynth_Interiors"}});

    const auto synced = flat.link({"sync"});
    REQUIRE(synced.exitCode == kExitOk);
    requireSchema("link-report.schema.json", synced.answer.at("result"));
    CHECK(synced.answer.at("result").at("interior").at("data_layer") == "/Game/Plynth/DataLayers/DL_Plynth_Interiors");

    flat.script.splitInterior(nullptr);
    const auto flatLevel = flat.send();
    REQUIRE(flatLevel.exitCode == kExitOk);
    requireSchema("link-report.schema.json", flatLevel.answer.at("result"));
    CHECK(flatLevel.answer.at("result").at("interior").at("data_layer").is_null());
    const auto again = flat.link({"report"});
    REQUIRE(again.exitCode == kExitOk);
    CHECK(again.answer.at("result").at("interior") == flatLevel.answer.at("result").at("interior"));
}


TEST_CASE("a send with no editor, or with several and none chosen, names the problem", "[cli][link]") {
    LinkSample flat("link-no-editor", 7044);
    const auto none = flat.send();
    CHECK(none.exitCode == kExitFailed);
    CHECK(errorCode(none) == "engine_not_found");
    CHECK_FALSE(fs::exists(flat.work() / "link_report.json"));
    CHECK_FALSE(flat.options().contains("links"));

    const auto status = flat.link({"status"});
    REQUIRE(status.exitCode == kExitOk);
    CHECK(status.answer.at("result").at("editors").empty());
    CHECK(status.answer.at("result").at("target_open") == false);
    CHECK(status.answer.at("result").at("last_report").is_null());
    const auto report = flat.link({"report"});
    CHECK(report.exitCode == kExitFailed);
    CHECK(errorCode(report) == "not_found");

    flat.openEditor("Game");
    FakeLinkScript other;
    plynth::test::FakeUnrealEditor castle(flat.port + 500, "Castle", [&other](const std::string& command) { return other.run(command); });
    REQUIRE(castle.ready());
    const auto several = flat.send();
    CHECK(several.exitCode == kExitFailed);
    CHECK(errorCode(several) == "engine_not_found");
    const std::string message = several.answer.at("error").at("message").get<std::string>();
    CHECK(message.find(flat.editor->nodeId()) != std::string::npos);
    CHECK(message.find(castle.nodeId()) != std::string::npos);

    const auto chosen = flat.send({"--editor", castle.nodeId()});
    REQUIRE(chosen.exitCode == kExitOk);
    CHECK(chosen.answer.at("result").at("target").at("project_name") == "Castle");
    CHECK(other.runs() == 1);
    CHECK(flat.script.runs() == 0);
    const auto unknown = flat.send({"--editor", "99999"});
    CHECK(errorCode(unknown) == "engine_not_found");
}


TEST_CASE("a self check send keeps the checks and warns about the failed ones", "[cli][link]") {
    LinkSample flat("link-self-check", 7046);
    flat.openEditor("Game");
    const auto refused = flat.send({"--screenshot", "shot.png"});
    CHECK(refused.exitCode == kExitBadArguments);
    CHECK(errorCode(refused) == "bad_arguments");
    CHECK(flat.script.runs() == 0);

    const fs::path shot = flat.sample.temp.path() / "shot.png";
    const auto checked = flat.send({"--self-check", "--screenshot", utf8(shot)});
    REQUIRE(checked.exitCode == kExitOk);
    const auto& report = checked.answer.at("result");
    requireSchema("link-report.schema.json", report);
    REQUIRE(report.at("checks").size() == 2);
    CHECK(report.at("checks").at(0).at("id") == "scale");
    CHECK(report.at("screenshot") == utf8(shot));
    CHECK(flat.script.job().at("checks").at("screenshot") == utf8(shot));
    REQUIRE(checked.answer.contains("warnings"));
    CHECK(checked.answer.at("warnings").at(0).at("code") == "check_failed");

    REQUIRE(flat.send().exitCode == kExitOk);
    CHECK(flat.script.job().at("checks").is_null());
}

TEST_CASE("build updates the linked editor, and --no-sync or a closed editor leaves it", "[cli][link][sync]") {
    LinkSample flat("link-build-sync", 7047);
    flat.openEditor("Game");
    REQUIRE(flat.send().exitCode == kExitOk);

    const auto built = flat.build();
    REQUIRE(built.exitCode == kExitOk);
    const auto& result = built.answer.at("result");
    REQUIRE(result.contains("links"));
    REQUIRE(result.at("links").size() == 1);
    const auto& synced = result.at("links").at(0);
    requireSchema("link-report.schema.json", synced);
    CHECK(synced.at("link") == "unreal");
    CHECK(synced.at("skipped") == false);
    CHECK(synced.at("assets").at(0).at("action") == "updated");
    CHECK(flat.script.runs() == 2);
    CHECK(built.progress.find("\"stage\":\"link_delivering\"") != std::string::npos);
    nlohmann::json report = result;
    report.erase("links");
    requireSchema("build-report.schema.json", report);

    const auto quiet = flat.build({"--no-sync"});
    REQUIRE(quiet.exitCode == kExitOk);
    CHECK_FALSE(quiet.answer.at("result").contains("links"));
    CHECK(flat.script.runs() == 2);

    flat.closeEditor();
    const auto closed = flat.build();
    REQUIRE(closed.exitCode == kExitOk);
    const auto& skipped = closed.answer.at("result").at("links").at(0);
    CHECK(skipped.at("skipped") == true);
    CHECK(skipped.at("status").at("code") == "ok");
    CHECK_FALSE(skipped.at("skipped_reason").get<std::string>().empty());
    REQUIRE(closed.answer.contains("warnings"));
    bool warned = false;
    for (const auto& warning : closed.answer.at("warnings")) {
        warned = warned || warning.at("code") == "link_skipped";
    }
    CHECK(warned);
}

TEST_CASE("a build syncs only into the linked project", "[cli][link][sync]") {
    LinkSample flat("link-build-other", 7048);
    flat.openEditor("Game");
    REQUIRE(flat.send().exitCode == kExitOk);
    flat.openEditor("Castle");
    const auto built = flat.build();
    REQUIRE(built.exitCode == kExitOk);
    CHECK(built.answer.at("result").at("links").at(0).at("skipped") == true);
    CHECK(flat.script.runs() == 1);
}

TEST_CASE("unlink and --sync off stop the sync after a build", "[cli][link][sync]") {
    LinkSample flat("link-unlink", 7068);
    flat.openEditor("Game");
    REQUIRE(flat.send().exitCode == kExitOk);

    REQUIRE(flat.link({"set", "--auto-sync", "off"}).exitCode == kExitOk);
    CHECK_FALSE(flat.build().answer.at("result").contains("links"));
    CHECK(flat.script.runs() == 1);
    REQUIRE(flat.link({"set", "--auto-sync", "on"}).exitCode == kExitOk);

    const auto unlinked = flat.link({"unlink"});
    REQUIRE(unlinked.exitCode == kExitOk);
    CHECK(unlinked.answer.at("result").at("unlinked") == true);
    CHECK(unlinked.answer.at("result").at("target").at("project_name") == "Game");
    CHECK(unlinked.answer.at("result").at("settings").at("target").is_null());
    CHECK_FALSE(flat.options().contains("links"));
    CHECK_FALSE(flat.build().answer.at("result").contains("links"));
    CHECK(flat.script.runs() == 1);

    const auto again = flat.link({"unlink"});
    REQUIRE(again.exitCode == kExitOk);
    CHECK(again.answer.at("result").at("unlinked") == false);
    CHECK(again.answer.at("result").at("target").is_null());
}

TEST_CASE("pack materials off sends no textures", "[cli][link]") {
    LinkSample flat("link-switches", 7050);
    flat.openEditor("Game");
    REQUIRE(flat.link({"set", "--pack-materials", "off"}).exitCode == kExitOk);
    const auto sent = flat.send();
    REQUIRE(sent.exitCode == kExitOk);
    CHECK(sent.answer.at("result").at("pack_materials") == false);
    const nlohmann::json job = flat.script.job();
    CHECK(job.at("pack_materials") == false);
    CHECK(job.at("version") == 4);
    CHECK(job.at("materials_file").is_null());
}






TEST_CASE("a send says why a broken configured library left the kit out", "[cli][link][kit]") {
    LinkSample flat("link-kit-broken-library", 7055);
    const fs::path library = useLibrary(flat);
    std::ofstream(library / "materials" / "materials.db", std::ios::binary) << "not a database";
    flat.openEditor("Game");
    REQUIRE(flat.link({"set", "--kit", "on"}).exitCode == kExitOk);
    const auto sent = flat.send();
    REQUIRE(sent.exitCode == kExitOk);
    const auto& kit = sent.answer.at("result").at("export").at("kit");
    CHECK(kit.at("written") == false);
    const std::string why = kit.at("skipped").get<std::string>();
    CHECK_FALSE(why.empty());
    CHECK(why.find("No library is set") == std::string::npos);
}

TEST_CASE("the link's kit uses a custom opening shape from the configured library", "[cli][link][kit]") {
    LinkSample flat("link-kit-shape-settings", 7056);
    const fs::path library = useLibrary(flat);
    addCustomShapeDoor(flat, library / "shapes", "ghost_link_s1");
    const fs::path fresh = freshCopy(library);
    REQUIRE(flat.link({"set", "--kit", "on"}).exitCode == kExitOk);
    REQUIRE(flat.build().exitCode == kExitOk);

    REQUIRE(plynth::cli::testing::runChecked({"settings", "set", "--library", utf8(fresh)}).exitCode == kExitOk);
    flat.openEditor("Game");
    const auto sent = flat.send();
    REQUIRE(sent.exitCode == kExitOk);
    CHECK(sent.answer.at("result").at("export").at("kit").at("written") == true);
    const fs::path layoutFile = flat.outEnding("_Kit_layout.json");
    REQUIRE_FALSE(layoutFile.empty());
    CHECK(readFile(layoutFile).find("\"kind\": \"opening\"") != std::string::npos);
}

TEST_CASE("the link's kit uses a custom opening shape from --library", "[cli][link][kit]") {
    LinkSample flat("link-kit-shape-option", 7057);
    const fs::path library = useLibrary(flat);
    REQUIRE(plynth::cli::testing::runChecked({"settings", "set", "--library", "none"}).exitCode == kExitOk);
    addCustomShapeDoor(flat, library / "shapes", "ghost_link_o1");
    const fs::path fresh = freshCopy(library);
    REQUIRE(flat.link({"set", "--kit", "on"}).exitCode == kExitOk);
    // The build knows the shape too, or the door would be missing from it and the send refused.
    REQUIRE(flat.build({"--library", utf8(library)}).exitCode == kExitOk);

    flat.openEditor("Game");
    const auto sent = flat.send({"--library", utf8(fresh)});
    REQUIRE(sent.exitCode == kExitOk);
    CHECK(sent.answer.at("result").at("export").at("kit").at("written") == true);
    const fs::path layoutFile = flat.outEnding("_Kit_layout.json");
    REQUIRE_FALSE(layoutFile.empty());
    CHECK(readFile(layoutFile).find("\"kind\": \"opening\"") != std::string::npos);
}


TEST_CASE("link unreal remove takes the building out, unlinks it and needs --yes for the folder", "[cli][link][remove]") {
    LinkSample flat("link-remove", 7063);
    flat.openEditor("Game");
    REQUIRE(flat.send().exitCode == kExitOk);
    const fs::path sent = flat.work() / "sent.json";
    REQUIRE(fs::exists(sent));

    const auto refused = flat.link({"remove", "--with-folder"});
    CHECK(refused.exitCode == kExitBadArguments);
    CHECK(errorCode(refused) == "bad_arguments");
    CHECK(flat.script.runs() == 1);

    const auto removed = flat.link({"remove"});
    REQUIRE(removed.exitCode == kExitOk);
    CHECK(removed.answer.at("command") == "link unreal remove");
    const auto& report = removed.answer.at("result");
    requireSchema("link-report.schema.json", report);
    CHECK(report.at("removed") == true);
    REQUIRE_FALSE(report.at("actors").empty());
    CHECK(report.at("actors").at(0).at("action") == "removed");
    CHECK(report.at("assets").empty());
    CHECK(report.at("export").is_null());
    CHECK(flat.script.job().at("action") == "remove");
    CHECK(flat.script.job().at("remove").at("folder") == false);
    CHECK_FALSE(flat.script.job().contains("meshes"));
    CHECK_FALSE(flat.options().contains("links"));
    CHECK_FALSE(fs::exists(sent));
    // Not linked any more, so a build sends nothing.
    CHECK_FALSE(flat.build().answer.at("result").contains("links"));
    CHECK(flat.script.runs() == 2);
}

TEST_CASE("link unreal remove --with-folder --yes deletes the assets and says what still uses them", "[cli][link][remove]") {
    LinkSample flat("link-remove-folder", 7064);
    flat.openEditor("Game");
    REQUIRE(flat.send().exitCode == kExitOk);
    const auto removed = flat.link({"remove", "--with-folder", "--yes"});
    REQUIRE(removed.exitCode == kExitOk);
    const auto& report = removed.answer.at("result");
    requireSchema("link-report.schema.json", report);
    REQUIRE_FALSE(report.at("assets").empty());
    for (const auto& asset : report.at("assets")) {
        CHECK(asset.at("action") == "removed");
    }
    CHECK(report.at("used_elsewhere") == nlohmann::json::array({"/Game/Maps/L_Town"}));
    CHECK(flat.script.job().at("remove").at("folder") == true);
    bool warned = false;
    for (const auto& warning : removed.answer.at("warnings")) {
        warned = warned || warning.at("code") == "kept_in_use";
    }
    CHECK(warned);

    flat.closeEditor();
    const auto closed = flat.link({"remove"});
    CHECK(closed.exitCode == kExitFailed);
    CHECK(errorCode(closed) == "engine_not_found");
    CHECK(flat.link({"remove", "--screenshot", "shot.png"}).exitCode == kExitBadArguments);
}

TEST_CASE("link unreal clean lists what would go and deletes only with --yes", "[cli][link][clean]") {
    LinkSample flat("link-clean", 7073);
    flat.openEditor("Game");
    REQUIRE(flat.send().exitCode == kExitOk);
    const fs::path sent = flat.work() / "sent.json";
    REQUIRE(fs::exists(sent));

    const int runsBefore = flat.script.runs();
    const auto listed = flat.link({"clean"});
    REQUIRE(listed.exitCode == kExitOk);
    CHECK(listed.answer.at("command") == "link unreal clean");
    const auto& dry = listed.answer.at("result");
    requireSchema("link-report.schema.json", dry);
    CHECK(dry.at("shared_clean") == "dry_run");
    CHECK_FALSE(dry.contains("removed"));
    REQUIRE(dry.at("assets").size() == 3);
    CHECK(dry.at("assets").at(1).at("action") == "would_remove");
    CHECK(flat.script.job().at("action") == "clean_shared");
    CHECK(flat.script.job().at("clean").at("dry_run") == true);
    CHECK_FALSE(flat.script.job().contains("meshes"));
    CHECK_FALSE(flat.script.job().contains("remove"));

    const auto deleted = flat.link({"clean", "--yes"});
    REQUIRE(deleted.exitCode == kExitOk);
    const auto& done = deleted.answer.at("result");
    requireSchema("link-report.schema.json", done);
    CHECK(done.at("shared_clean") == "done");
    CHECK(done.at("assets").at(1).at("action") == "removed");
    CHECK(done.at("assets").at(0).at("action") == "unchanged");
    CHECK(flat.script.job().at("clean").at("dry_run") == false);

    // The building stays linked and sent: a clean touches no building.
    CHECK(fs::exists(sent));
    CHECK(flat.options().contains("links"));
    // Each clean runs at least one script in the editor; a slow runner can add a retry of the connection.
    CHECK(flat.script.runs() >= runsBefore + 2);

    const auto last = flat.link({"report"});
    REQUIRE(last.exitCode == kExitOk);
    CHECK(last.answer.at("result").at("shared_clean") == "done");

    flat.closeEditor();
    const auto closed = flat.link({"clean"});
    CHECK(closed.exitCode == kExitFailed);
    CHECK(errorCode(closed) == "engine_not_found");
}

TEST_CASE("link unreal clean --only deletes just the listed assets and needs --yes", "[cli][link][clean]") {
    LinkSample flat("link-clean-only", 7212);
    flat.openEditor("Game");
    REQUIRE(flat.send().exitCode == kExitOk);

    const auto noYes = flat.link({"clean", "--only", "/Game/Plynth/Shared/Materials/MI_free_1a2b3c4d"});
    CHECK(noYes.exitCode == kExitBadArguments);
    CHECK(errorCode(noYes) == "bad_arguments");

    const auto empty = flat.link({"clean", "--yes", "--only", ","});
    CHECK(errorCode(empty) == "bad_arguments");

    const auto limited = flat.link({"clean", "--yes", "--only", "/Game/Plynth/Shared/Materials/MI_free_1a2b3c4d"});
    REQUIRE(limited.exitCode == kExitOk);
    const auto& done = limited.answer.at("result");
    requireSchema("link-report.schema.json", done);
    CHECK(done.at("shared_clean") == "done");
    CHECK(done.at("assets").at(1).at("action") == "removed");
    CHECK(done.at("assets").at(2).at("action") == "unchanged");
    CHECK(flat.script.job().at("clean").at("dry_run") == false);
    REQUIRE(flat.script.job().at("clean").at("only").size() == 1);
}

TEST_CASE("the link commands never change plan.json or project.json", "[cli][link]") {
    LinkSample flat("link-files", 7059);
    const std::string plan = readFile(flat.sample.folder / "plan.json");
    const std::string project = readFile(flat.sample.folder / "project.json");
    flat.openEditor("Game");
    REQUIRE(flat.link({"set", "--kit", "on", "--send", "shell"}).exitCode == kExitOk);
    REQUIRE(flat.send().exitCode == kExitOk);
    REQUIRE(flat.link({"unlink"}).exitCode == kExitOk);
    REQUIRE(flat.link({"remove", "--editor", flat.editor->nodeId()}).exitCode == kExitOk);
    CHECK(readFile(flat.sample.folder / "plan.json") == plan);
    CHECK(readFile(flat.sample.folder / "project.json") == project);
}

TEST_CASE("the link sends the materials file by name and reports the slots kept with the user's material", "[cli][link][materials]") {
    LinkSample flat("link-materials-file", 7069);
    flat.openEditor("Game");
    const auto sent = flat.send({"--self-check", "--swap-probe", "Wall_w1_Left"});
    REQUIRE(sent.exitCode == kExitOk);
    const nlohmann::json job = flat.script.job();
    CHECK(job.at("version") == 4);
    REQUIRE(job.at("materials_file").is_string());
    CHECK(job.at("materials_file").get<std::string>().ends_with("_materials.json"));
    CHECK(job.at("checks").at("swap_probe") == "Wall_w1_Left");
    const auto& result = sent.answer.at("result");
    CHECK(result.at("export").at("materials_file").is_string());
    REQUIRE(result.at("user_slots").size() == 1);
    CHECK(result.at("user_slots").at(0).at("slot") == "Wall_w1_Left");
    CHECK(result.at("user_slots").at(0).at("state") == "kept");
    bool listed = false;
    for (const auto& asset : result.at("assets")) {
        listed = listed || asset.at("path").get<std::string>().find("/Materials/MI_") != std::string::npos;
    }
    CHECK(listed);
}

TEST_CASE("a slot that is gone gives a warning and a swap probe needs the self check", "[cli][link][materials]") {
    LinkSample flat("link-slot-gone", 7070);
    flat.openEditor("Game");
    const auto refused = flat.send({"--swap-probe", "Wall_w1_Left"});
    CHECK(refused.exitCode == kExitBadArguments);
    const auto sent = flat.send({"--self-check", "--swap-probe", "Gone_Slot"});
    REQUIRE(sent.exitCode == kExitOk);
    CHECK(sent.answer.at("result").at("user_slots").at(0).at("state") == "gone");
    bool warned = false;
    for (const auto& warning : sent.answer.at("warnings")) {
        warned = warned || warning.at("code") == "user_slot_gone";
    }
    CHECK(warned);
}

TEST_CASE("link unreal set stores the packed level switch, shows it, and a send carries it and answers with packed", "[cli][link][packed]") {
    LinkSample flat("link-packed", 7188);
    const auto before = flat.link({"status"});
    REQUIRE(before.exitCode == kExitOk);
    CHECK(before.answer.at("result").at("settings").at("packed_level") == false);

    flat.openEditor("Game");
    const auto plain = flat.send();
    REQUIRE(plain.exitCode == kExitOk);
    CHECK_FALSE(flat.script.job().contains("packed_level"));
    CHECK_FALSE(plain.answer.at("result").contains("packed"));

    const auto on = flat.link({"set", "--packed-level", "on"});
    REQUIRE(on.exitCode == kExitOk);
    CHECK(on.answer.at("result").at("settings").at("packed_level") == true);
    nlohmann::json saved = flat.options();
    requireSchema("export-options.schema.json", saved);
    CHECK(saved.at("links").at("unreal").at("packed_level") == true);

    const auto sent = flat.send();
    REQUIRE(sent.exitCode == kExitOk);
    nlohmann::json job = nlohmann::json::parse(readFile(flat.work() / "unreal_job.json"));
    requireSchema("unreal-job.schema.json", job);
    CHECK(job.at("packed_level") == true);
    requireSchema("link-report.schema.json", sent.answer.at("result"));
    const std::string content = sent.answer.at("result").at("content_path").get<std::string>();
    CHECK(sent.answer.at("result").at("packed").at("blueprint") == content + "/BPP_Game");
    CHECK(sent.answer.at("result").at("packed").at("level") == content + "/LV_Game_Packed");
    const auto again = flat.link({"report"});
    REQUIRE(again.exitCode == kExitOk);
    CHECK(again.answer.at("result").at("packed") == sent.answer.at("result").at("packed"));

    CHECK(flat.link({"set", "--packed-level", "maybe"}).exitCode != kExitOk);
    REQUIRE(flat.link({"set", "--packed-level", "off"}).exitCode == kExitOk);
    CHECK_FALSE(flat.options().at("links").at("unreal").contains("packed_level"));
}

TEST_CASE("link unreal set stores the rooms floor by floor switch and shows it", "[cli][link][floors]") {
    LinkSample flat("link-interior-floors", 7243);
    const auto before = flat.link({"status"});
    REQUIRE(before.exitCode == kExitOk);
    CHECK(before.answer.at("result").at("settings").at("interior_floors") == false);

    const auto on = flat.link({"set", "--interior-floors", "on"});
    REQUIRE(on.exitCode == kExitOk);
    CHECK(on.answer.at("result").at("settings").at("interior_floors") == true);
    const nlohmann::json saved = flat.options();
    requireSchema("export-options.schema.json", saved);
    CHECK(saved.at("links").at("unreal").at("interior_floors") == true);

    CHECK(flat.link({"set", "--interior-floors", "maybe"}).exitCode != kExitOk);
    REQUIRE(flat.link({"set", "--interior-floors", "off"}).exitCode == kExitOk);
    CHECK(flat.options().dump().find("interior_floors") == std::string::npos);
}

TEST_CASE("link unreal set stores a light scale, shows it, a send carries it, and auto puts the sun rule back", "[cli][link][lights]") {
    LinkSample flat("link-light-scale", 7189);
    const auto before = flat.link({"status"});
    REQUIRE(before.exitCode == kExitOk);
    CHECK(before.answer.at("result").at("settings").at("light_scale") == "auto");

    flat.openEditor("Game");
    REQUIRE(flat.send().exitCode == kExitOk);
    CHECK_FALSE(flat.script.job().contains("light_scale"));

    const auto set = flat.link({"set", "--light-scale", "0.005"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("result").at("settings").at("light_scale") == 0.005);
    nlohmann::json saved = flat.options();
    requireSchema("export-options.schema.json", saved);
    CHECK(saved.at("links").at("unreal").at("light_scale") == 0.005);
    CHECK(flat.link({"status"}).answer.at("result").at("settings").at("light_scale") == 0.005);

    REQUIRE(flat.send().exitCode == kExitOk);
    nlohmann::json job = nlohmann::json::parse(readFile(flat.work() / "unreal_job.json"));
    requireSchema("unreal-job.schema.json", job);
    CHECK(job.at("light_scale") == 0.005);

    CHECK(flat.link({"set", "--light-scale", "-0.5"}).exitCode == kExitBadArguments);
    for (const char* value : {"0", "101", "bright", "0.5x"}) {
        INFO(value);
        const auto bad = flat.link({"set", "--light-scale", value});
        CHECK(bad.exitCode == kExitBadArguments);
        CHECK(bad.answer.at("error").at("code") == "bad_arguments");
    }
    CHECK(flat.options().at("links").at("unreal").at("light_scale") == 0.005);

    const auto back = flat.link({"set", "--light-scale", "auto"});
    REQUIRE(back.exitCode == kExitOk);
    CHECK(back.answer.at("result").at("settings").at("light_scale") == "auto");
    CHECK_FALSE(flat.options().at("links").at("unreal").contains("light_scale"));
}

TEST_CASE("link unreal set stores the shadows per room and the all shadows switch, and refuses bad values", "[cli][link][lights]") {
    LinkSample flat("link-shadow-budget", 7231);
    const auto before = flat.link({"status"});
    REQUIRE(before.exitCode == kExitOk);
    CHECK(before.answer.at("result").at("settings").at("shadows_per_room") == 1);
    CHECK(before.answer.at("result").at("settings").at("light_shadows") == "room");

    const auto set = flat.link({"set", "--shadows-per-room", "2", "--light-shadows", "all"});
    REQUIRE(set.exitCode == kExitOk);
    CHECK(set.answer.at("result").at("settings").at("shadows_per_room") == 2);
    CHECK(set.answer.at("result").at("settings").at("light_shadows") == "all");
    nlohmann::json saved = flat.options();
    requireSchema("export-options.schema.json", saved);
    CHECK(saved.at("links").at("unreal").at("shadows_per_room") == 2);
    CHECK(saved.at("links").at("unreal").at("light_shadows") == "all");

    for (const char* value : {"-1", "17", "1.5", "many"}) {
        INFO(value);
        const auto bad = flat.link({"set", "--shadows-per-room", value});
        CHECK(bad.exitCode == kExitBadArguments);
    }
    CHECK(flat.link({"set", "--light-shadows", "some"}).exitCode != kExitOk);
    CHECK(flat.options().at("links").at("unreal").at("shadows_per_room") == 2);

    // Back at the defaults, nothing of them is written.
    REQUIRE(flat.link({"set", "--kit", "on"}).exitCode == kExitOk);
    const auto back = flat.link({"set", "--shadows-per-room", "1", "--light-shadows", "room"});
    REQUIRE(back.exitCode == kExitOk);
    CHECK(back.answer.at("result").at("settings").at("shadows_per_room") == 1);
    // With every setting at its default the file may drop the link entry altogether.
    const nlohmann::json options = flat.options();
    const nlohmann::json unreal = options.contains("links") && options.at("links").contains("unreal")
                                      ? options.at("links").at("unreal")
                                      : nlohmann::json::object();
    CHECK_FALSE(unreal.contains("shadows_per_room"));
    CHECK_FALSE(unreal.contains("light_shadows"));
}

TEST_CASE("link unreal plugin shows the open project's plugin and install puts it in", "[cli][link][plugin]") {
    LinkSample flat("link-plugin", 7111);
    const fs::path source = flat.scripts / "PlynthLink";
    fs::create_directories(source / "Source");
    std::ofstream(source / "PlynthLink.uplugin") << R"({"VersionName": "0.7.0"})";
    std::ofstream(source / "Source" / "Module.cpp") << "int x;";
    flat.openEditor("Game");

    const auto shown = flat.link({"plugin"});
    REQUIRE(shown.exitCode == kExitOk);
    const auto& state = shown.answer.at("result");
    CHECK(state.at("state") == "old");
    CHECK(state.at("editor_open") == true);
    CHECK(state.at("loaded") == true);
    CHECK(state.at("engine_version") == "5.9.0");
    CHECK(state.at("shipped_version") == "0.7.0");
    CHECK(state.at("build") == "source");
    CHECK(state.at("restart_needed") == false);
    CHECK(fs::path(state.at("uproject").get<std::string>()) == flat.editor->projectRoot() / "Game.uproject");

    const auto installed = flat.link({"plugin", "install"});
    REQUIRE(installed.exitCode == kExitOk);
    const auto& after = installed.answer.at("result");
    CHECK(after.at("state") == "installed");
    CHECK(after.at("installed_version") == "0.7.0");
    CHECK(after.at("changed").at("copied") == true);
    CHECK(after.at("restart_needed") == true);
    CHECK(fs::is_regular_file(flat.editor->projectRoot() / "Plugins" / "PlynthLink" / "Source" / "Module.cpp"));

    const fs::path other = flat.sample.temp.path() / "Closed";
    fs::create_directories(other);
    std::ofstream(other / "Closed.uproject") << R"({"FileVersion": 3, "EngineAssociation": "5.9"})";
    const auto closed = flat.link({"plugin", "install", "--uproject", utf8(other / "Closed.uproject")});
    REQUIRE(closed.exitCode == kExitOk);
    CHECK(closed.answer.at("result").at("state") == "installed");
    CHECK(closed.answer.at("result").at("editor_open") == false);
    CHECK(closed.answer.at("result").at("loaded").is_null());
    CHECK(closed.answer.at("result").at("restart_needed") == false);
    CHECK(closed.answer.at("result").at("changed").at("enabled_plugins") == nlohmann::json::array({"PlynthLink", "PythonScriptPlugin"}));
    flat.closeEditor();
    const auto none = flat.link({"plugin"});
    CHECK(none.exitCode == kExitFailed);
    CHECK(errorCode(none) == "not_found");
}

TEST_CASE("the link sends the gameplay data file with gameplay on", "[cli][link][gameplay]") {
    LinkSample flat("link-gameplay-native", 7051);
    flat.openEditor("Game");
    REQUIRE(flat.link({"set", "--gameplay", "on"}).exitCode == kExitOk);
    const auto sent = flat.send();
    REQUIRE(sent.exitCode == kExitOk);
    const auto& gameplay = sent.answer.at("result").at("export").at("gameplay");
    CHECK(gameplay.at("enabled") == true);
    REQUIRE(gameplay.at("file").is_string());
    const fs::path file = plynth::pathFromUtf8(gameplay.at("file").get<std::string>());
    CHECK(file.parent_path().filename() == "out");
    CHECK(fs::exists(file));
    bool listed = false;
    const nlohmann::json job = flat.script.job();
    for (const auto& name : job.at("data_files")) {
        listed = listed || name.get<std::string>().ends_with("_gameplay.json");
    }
    CHECK(listed);
}

TEST_CASE("a send with the kit on and no library leaves the kit out and still succeeds", "[cli][link][kit]") {
    LinkSample flat("link-kit-nolib-native", 7053);
    flat.openEditor("Game");
    REQUIRE(flat.link({"set", "--kit", "on"}).exitCode == kExitOk);
    const auto sent = flat.send();
    REQUIRE(sent.exitCode == kExitOk);
    const auto& kit = sent.answer.at("result").at("export").at("kit");
    CHECK(kit.at("asked") == true);
    CHECK(kit.at("written") == false);
    CHECK_FALSE(kit.at("skipped").is_null());
}

TEST_CASE("link unreal sync needs a send first, then sends the stored building again", "[cli][link][sync]") {
    LinkSample flat("link-sync-native", 7054);
    flat.openEditor("Game");
    const auto early = flat.link({"sync"});
    CHECK(early.exitCode != kExitOk);
    REQUIRE(flat.send().exitCode == kExitOk);
    const auto synced = flat.link({"sync"});
    REQUIRE(synced.exitCode == kExitOk);
    CHECK(flat.editor->commands() == 2);
}

TEST_CASE("a send says which walls are too thin for Unreal Engine's lighting and changes nothing", "[cli][link][lumen]") {
    LinkSample flat("link-lumen", 7043);
    flat.openEditor("Game");
    const auto plain = flat.send();
    REQUIRE(plain.exitCode == kExitOk);
    CHECK_FALSE(plain.answer.at("result").contains("notes"));

    REQUIRE(flat.sample.run({"wall", "set", "w1", "--thickness", "0.06"}).exitCode == kExitOk);
    REQUIRE(flat.build().exitCode == kExitOk);
    const auto thin = flat.send();
    REQUIRE(thin.exitCode == kExitOk);
    const auto& report = thin.answer.at("result");
    requireSchema("link-report.schema.json", report);
    CHECK(report.at("status").at("code") == "ok");
    REQUIRE(report.at("notes").size() == 1);
    CHECK(report.at("notes").at(0) == "Floor 1 has 1 wall thinner than 0.10 m (w1, thinnest 0.06 m): light may leak through it in "
                                      "Unreal Engine. Make it at least 0.10 m thick.");
}

namespace {

// Gives the first material slot of the project's building file a name the naming rules refuse, so the export fails a check.
void breakBuiltNames(const LinkSample& flat) {
    const fs::path built = flat.sample.folder / "build" / "building.glb";
    plynth::GlbRead read = plynth::readGlb(built);
    REQUIRE(read.status.ok());
    REQUIRE_FALSE(read.scene.materials.empty());
    read.scene.materials[0].slot = "Wall One";
    REQUIRE(plynth::writeGlb(read.scene, built).ok());
}

}

TEST_CASE("a blocked link export sends nothing and --force sends past it", "[cli][link]") {
    LinkSample flat("link-blocked", 7045);
    flat.openEditor("Game");
    breakBuiltNames(flat);
    const auto blocked = flat.send();
    CHECK(blocked.exitCode == kExitFailed);
    CHECK(errorCode(blocked) == "quality_failed");
    CHECK(flat.script.runs() == 0);
    CHECK_FALSE(flat.options().contains("links"));
    const auto report = flat.link({"report"});
    REQUIRE(report.exitCode == kExitOk);
    CHECK(report.answer.at("result").at("status").at("code") == "quality_failed");

    const auto forced = flat.send({"--force"});
    REQUIRE(forced.exitCode == kExitOk);
    CHECK(forced.answer.at("result").at("export").at("forced") == true);
    CHECK(flat.script.runs() == 1);
}

TEST_CASE("a send of a changed plan stops until the building is built again, and --force sends the old one", "[cli][link]") {
    LinkSample flat("link-stale", 7241);
    flat.openEditor("Game");
    REQUIRE(flat.sample.run({"wall", "set", "w1", "--thickness", "0.3"}).exitCode == kExitOk);
    const auto stale = flat.send();
    CHECK(stale.exitCode == kExitFailed);
    CHECK(errorCode(stale) == "quality_failed");
    CHECK(stale.answer.at("error").at("message").get<std::string>().find("Build is up to date") != std::string::npos);
    CHECK(flat.script.runs() == 0);

    const auto forced = flat.send({"--force"});
    REQUIRE(forced.exitCode == kExitOk);
    CHECK(forced.answer.at("result").at("export").at("overridden") == nlohmann::json::array({"build_current"}));
    CHECK(flat.script.runs() == 1);

    REQUIRE(flat.build({"--no-sync"}).exitCode == kExitOk);
    CHECK(flat.send().exitCode == kExitOk);
}

TEST_CASE("the link sends the kit and its layout with the kit on", "[cli][link][kit]") {
    LinkSample flat("link-kit-on", 7052);
    useLibrary(flat);
    flat.openEditor("Game");
    REQUIRE(flat.link({"set", "--kit", "on"}).exitCode == kExitOk);
    const auto sent = flat.send();
    REQUIRE(sent.exitCode == kExitOk);
    const auto& kit = sent.answer.at("result").at("export").at("kit");
    CHECK(kit.at("asked") == true);
    CHECK(kit.at("written") == true);
    CHECK(kit.at("skipped").is_null());
    CHECK(kit.at("pieces").get<int>() > 0);
    const fs::path layoutFile = flat.outEnding("_Kit_layout.json");
    REQUIRE_FALSE(layoutFile.empty());
    CHECK(kit.at("layout_file") == utf8(layoutFile));
    requireSchema("kit-layout.schema.json", nlohmann::json::parse(readFile(layoutFile)));
    CHECK(flat.script.job().at("kit").is_object());
}

TEST_CASE("a project that never set the kit sends it, and an explicit off is kept in the file", "[cli][link][kit]") {
    LinkSample flat("link-kit-default", 7060);
    useLibrary(flat);
    flat.openEditor("Game");
    CHECK(flat.sample.run({"export", "kit"}).answer.at("result").at("enabled") == true);
    CHECK_FALSE(fs::exists(flat.sample.folder / "export-options.json"));
    const auto sent = flat.send();
    REQUIRE(sent.exitCode == kExitOk);
    const auto& kit = sent.answer.at("result").at("export").at("kit");
    CHECK(kit.at("asked") == true);
    CHECK(kit.at("written") == true);
    CHECK_FALSE(flat.outEnding("_Kit_layout.json").empty());
    CHECK(flat.script.job().at("kit").is_object());

    REQUIRE(flat.link({"set", "--kit", "off"}).exitCode == kExitOk);
    nlohmann::json saved = flat.options();
    requireSchema("export-options.schema.json", saved);
    CHECK(saved.at("links").at("unreal").at("kit") == false);
    CHECK(flat.link({"status"}).answer.at("result").at("settings").at("kit") == false);
    CHECK(flat.sample.run({"export", "kit"}).answer.at("result").at("enabled") == false);
}

TEST_CASE("link send takes the kit library from --library and refuses a bad one", "[cli][link][kit]") {
    LinkSample flat("link-kit-library-option", 7054);
    const fs::path library = useLibrary(flat);
    REQUIRE(plynth::cli::testing::runChecked({"settings", "set", "--library", "none"}).exitCode == kExitOk);
    flat.openEditor("Game");
    REQUIRE(flat.link({"set", "--kit", "on"}).exitCode == kExitOk);

    const auto without = flat.send();
    REQUIRE(without.exitCode == kExitOk);
    CHECK(without.answer.at("result").at("export").at("kit").at("written") == false);

    const auto with = flat.send({"--library", utf8(library)});
    REQUIRE(with.exitCode == kExitOk);
    CHECK(with.answer.at("result").at("export").at("kit").at("written") == true);
    CHECK_FALSE(flat.outEnding("_Kit_layout.json").empty());

    const int runs = flat.script.runs();
    const auto refused = flat.send({"--library", utf8(flat.sample.temp.path() / "typo")});
    CHECK(refused.exitCode == kExitFailed);
    CHECK(errorCode(refused) == "no_library");
    CHECK(flat.script.runs() == runs);
    CHECK_FALSE(flat.outEnding("_Kit_layout.json").empty());
}

TEST_CASE("link unreal set --kit off removes the kit files at the next send", "[cli][link][kit]") {
    LinkSample flat("link-kit-off", 7058);
    useLibrary(flat);
    flat.openEditor("Game");
    REQUIRE(flat.link({"set", "--kit", "on"}).exitCode == kExitOk);
    REQUIRE(flat.send().exitCode == kExitOk);
    REQUIRE_FALSE(flat.outEnding("_Kit_layout.json").empty());

    REQUIRE(flat.link({"set", "--kit", "off"}).exitCode == kExitOk);
    const auto sent = flat.send();
    REQUIRE(sent.exitCode == kExitOk);
    const auto& kit = sent.answer.at("result").at("export").at("kit");
    CHECK(kit.at("asked") == false);
    CHECK(kit.at("written") == false);
    CHECK(flat.outEnding("_Kit_layout.json").empty());
    CHECK(flat.script.job().at("kit").is_null());
}

TEST_CASE("link unreal set stores the merge parts switch and a send stops merging only when off", "[cli][link][draw]") {
    LinkSample flat("link-merge-parts", 7213);
    const auto before = flat.link({"status"});
    REQUIRE(before.exitCode == kExitOk);
    CHECK(before.answer.at("result").at("settings").at("merge_parts") == true);

    flat.openEditor("Game");
    REQUIRE(flat.send().exitCode == kExitOk);
    CHECK_FALSE(nlohmann::json::parse(readFile(flat.work() / "unreal_job.json")).contains("merge_parts"));

    const auto off = flat.link({"set", "--merge-parts", "off"});
    REQUIRE(off.exitCode == kExitOk);
    CHECK(off.answer.at("result").at("settings").at("merge_parts") == false);
    nlohmann::json saved = flat.options();
    requireSchema("export-options.schema.json", saved);
    CHECK(saved.at("links").at("unreal").at("merge_parts") == false);

    REQUIRE(flat.send().exitCode == kExitOk);
    nlohmann::json job = nlohmann::json::parse(readFile(flat.work() / "unreal_job.json"));
    requireSchema("unreal-job.schema.json", job);
    CHECK(job.at("merge_parts") == false);

    const std::string kept = readFile(flat.sample.folder / "export-options.json");
    CHECK(flat.link({"set", "--merge-parts", "maybe"}).exitCode != kExitOk);
    CHECK(readFile(flat.sample.folder / "export-options.json") == kept);
    REQUIRE(flat.link({"set", "--merge-parts", "on"}).exitCode == kExitOk);
    CHECK_FALSE(flat.options().at("links").at("unreal").contains("merge_parts"));
}

TEST_CASE("link unreal sync sends the stored parts and only what changed", "[cli][link][sync]") {
    LinkSample flat("link-sync-changed", 7064);
    flat.openEditor("Game");
    REQUIRE(flat.send().exitCode == kExitOk);
    CHECK(flat.script.job().at("changed").at("everything") == true);
    REQUIRE(flat.link({"set", "--send", "shell,props"}).exitCode == kExitOk);

    const auto synced = flat.link({"sync"});
    REQUIRE(synced.exitCode == kExitOk);
    CHECK(synced.answer.at("command") == "link unreal sync");
    const auto& report = synced.answer.at("result");
    requireSchema("link-report.schema.json", report);
    CHECK(flat.script.job().at("send") == nlohmann::json{{"shell", true}, {"openings", false}, {"props", true}});
    const nlohmann::json changed = flat.script.job().at("changed");
    CHECK(changed.at("everything") == false);
    REQUIRE_FALSE(changed.at("meshes").empty());
    for (const auto& [name, flag] : changed.at("meshes").items()) CHECK(flag == false);
    CHECK(report.at("sync").at("everything") == false);
    CHECK(report.at("sync").at("meshes").at("changed") == 0);
    CHECK(report.at("sync").at("meshes").at("unchanged").get<int>() > 0);
    CHECK(report.at("timing").at("deliver_ms").get<long long>() >= 0);

    const auto again = flat.link({"sync", "--no-reuse"});
    REQUIRE(again.exitCode == kExitOk);
    CHECK(flat.script.job().at("changed").at("everything") == true);

    CHECK(flat.link({"sync", "--what", "shell"}).exitCode == kExitBadArguments);
}

TEST_CASE("a send says when the building is in Unreal and its furniture is still coming", "[cli][link][standins]") {
    LinkSample flat("link-building-first", 7192);
    flat.openEditor("Game");
    flat.script.leaveBoxes(5);
    const Outcome sent = flat.send();
    REQUIRE(sent.exitCode == kExitOk);
    CHECK(flat.script.runs() == 2);
    const std::string line = "The building is in Game. The furniture is still coming.";
    const std::size_t at = sent.progress.find(line);
    REQUIRE(at != std::string::npos);
    CHECK(sent.progress.find(line, at + 1) == std::string::npos);
    const nlohmann::json timing = sent.answer.at("result").at("timing");
    CHECK(timing.at("building_ms").get<long long>() > 0);

    const Outcome again = flat.send();
    REQUIRE(again.exitCode == kExitOk);
    CHECK(flat.script.runs() == 3);
    CHECK(again.progress.find("still coming") == std::string::npos);
    CHECK_FALSE(again.answer.at("result").at("timing").contains("building_ms"));
}
