#include "FakeUnrealEditor.h"
#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/Build.h>
#include <plynth/core/native/GlbReader.h>
#include <plynth/core/native/GlbWriter.h>
#include <plynth/core/EngineLink.h>
#include <plynth/core/LiveLink.h>
#include <plynth/core/ExportGroups.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/UnrealLink.h>
#include <plynth/core/UnrealPlugin.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

// The quoted parts of a command, in order: the script, then its arguments.
std::vector<std::string> quotedParts(const std::string& command)
{
    std::vector<std::string> parts;
    std::size_t at = 0;
    while ((at = command.find('"', at)) != std::string::npos) {
        const std::size_t end = command.find('"', at + 1);
        if (end == std::string::npos) break;
        parts.push_back(command.substr(at + 1, end - at - 1));
        at = end + 1;
    }
    return parts;
}

// Plays the Plynth script inside the fake editor: reads the job, checks it against the schema and writes a
// result as the real script would. It remembers the assets and actors of earlier runs, so a second send updates.
struct FakeLinkScript {
    std::string mode = "ok"; // "ok", "folder_taken", "plugin_not_loaded", "no_result" or "used_elsewhere" (a remove keeps
                             // the Blueprint)
    std::mutex mutex;
    std::set<std::string> assets;
    std::set<std::string> actors;
    std::string schemaProblem;
    int runs = 0;
    int boxes = 0;              // the next send answers that it left this many library meshes as plain boxes
    std::string modeAfterBoxes; // the mode from the job after that one on, empty to keep it
    std::vector<Json> jobs;     // every job it read, in order

    // Runs one command and returns the lines the editor prints.
    std::vector<std::pair<std::string, std::string>> run(const std::string& command)
    {
        std::lock_guard lock(mutex);
        ++runs;
        const std::vector<std::string> parts = quotedParts(command);
        if (parts.size() != 2) return {{"Error", "plynth_link: error bad_job"}};
        const Json job = Json::parse(readTextFile(pathFromUtf8(parts[1])), nullptr, false);
        if (job.is_discarded()) return {{"Error", "plynth_link: error bad_job"}};
        jobs.push_back(job);
        schemaProblem = plynth::test::schemaProblem("unreal-job.schema.json", nlohmann::json::parse(job.dump()));
        if (mode == "no_result") return {{"Info", "starting"}, {"Error", "plynth_link: error import_failed"}};

        const std::string content = job["content_path"].get<std::string>();
        Json result = {{"format", "plynth-unreal-result"}, {"version", 2}, {"job_id", job["job_id"]}, {"ok", true},
                       {"error", nullptr}, {"engine_version", "5.8.0-test"}, {"project_name", "FakeProject"},
                       {"content_path", content}, {"assets", Json::array()}, {"actors", Json::array()},
                       {"checks", Json::array()}, {"screenshot", nullptr}, {"ms", 1200}};
        if (job["action"] == "clean_shared") {
            // A shared clean lists (dry run) or deletes what nothing uses, and never touches an actor or a building.
            const bool dryRun = job["clean"]["dry_run"].get<bool>();
            result["assets"].push_back(Json{{"path", "/Game/Plynth/Shared/Materials/MI_used_0a1b2c3d"}, {"kind", "material_instance"}, {"action", "unchanged"}});
            // A list the user confirmed limits the delete to the assets on it.
            bool confirmed = true;
            if (job["clean"].contains("only")) {
                confirmed = false;
                for (const Json& path : job["clean"]["only"]) {
                    if (path == "/Game/Plynth/Shared/Textures/T_free_C_5f6a7b8c") confirmed = true;
                }
            }
            result["assets"].push_back(Json{{"path", "/Game/Plynth/Shared/Textures/T_free_C_5f6a7b8c"}, {"kind", "texture"},
                                            {"action", dryRun ? "would_remove" : (confirmed ? "removed" : "unchanged")}});
        } else if (job["action"] == "remove") {
            // A remove takes every actor out, and with the folder every asset, unless another level uses them.
            for (const std::string& label : actors) {
                result["actors"].push_back(Json{{"label", label}, {"asset", content + "/BP_Square"}, {"action", "removed"}});
            }
            actors.clear();
            if (job["remove"]["folder"].get<bool>()) {
                for (const std::string& path : assets) {
                    const bool keep = mode == "used_elsewhere";
                    result["assets"].push_back(Json{{"path", path}, {"kind", "static_mesh"}, {"action", keep ? "unchanged" : "removed"}});
                }
                if (mode == "used_elsewhere") result["used_elsewhere"] = Json::array({"/Game/Maps/L_Town"});
                else assets.clear();
            }
            result["removed"] = true;
        } else if (mode == "plugin_not_loaded") {
            result["ok"] = false;
            result["error"] = Json{{"code", "plugin_not_loaded"}, {"message", std::string(kUnrealPluginOldLoaded)}};
        } else if (mode == "folder_taken") {
            result["ok"] = false;
            result["error"] = Json{{"code", "folder_taken"},
                                   {"message", "Content/Plynth/Square belongs to the Plynth project D:/Other. Rename this project."}};
        } else {
            const auto asset = [&](const std::string& path, const char* kind) {
                const bool known = !assets.insert(path).second;
                result["assets"].push_back(Json{{"path", path}, {"kind", kind}, {"action", known ? "updated" : "created"}});
            };
            for (const Json& mesh : job["meshes"]) {
                for (const Json& listed : mesh["assets"]) asset(content + "/Meshes/" + listed["asset"].get<std::string>(), "static_mesh");
                const std::string path = content + "/Meshes/" + mesh["assets"][0]["asset"].get<std::string>();
                const std::string label = mesh["actor"].get<std::string>();
                const bool kept = !actors.insert(label).second;
                result["actors"].push_back(Json{{"label", label}, {"asset", path}, {"action", kept ? "kept" : "spawned"}});
            }
            // The textures of the export's Textures folder stand for what the module imports from the materials file.
            if (job["materials_file"].is_string()) {
                std::set<std::string> stems;
                std::error_code ec;
                for (const auto& entry : fs::directory_iterator(pathFromUtf8(job["source_folder"].get<std::string>()) / "Textures", ec)) {
                    stems.insert(pathToUtf8(entry.path().stem()));
                }
                for (const std::string& stem : stems) asset(content + "/Textures/" + stem, "texture");
            }
            if (job["checks"].is_object() && job["checks"]["swap_probe"].is_string()) {
                result["user_slots"] = Json::array({Json{{"mesh", content + "/Meshes/" + job["meshes"][0]["assets"][0]["asset"].get<std::string>()},
                                                         {"slot", job["checks"]["swap_probe"]},
                                                         {"material", "/Engine/BasicShapes/BasicShapeMaterial"},
                                                         {"state", "kept"}}});
            }
            if (boxes > 0) {
                result["stand_ins"] = boxes;
                boxes = 0;
                if (!modeAfterBoxes.empty()) mode = modeAfterBoxes;
            }
            if (job["checks"].is_object()) {
                result["checks"].push_back(Json{{"id", "scale"}, {"status", "pass"}, {"message", "The building has the size of its walls."}});
                result["screenshot"] = job["checks"]["screenshot"];
            }
        }
        std::ofstream(pathFromUtf8(job["result_file"].get<std::string>()), std::ios::binary) << result.dump(2);
        if (mode == "folder_taken") return {{"Error", "plynth_link: error folder_taken"}};
        return {{"Info", "plynth_link: ok"}};
    }
};

// A built project folder, a fake Blender for the prepare step, the stand in link script and a fake editor on a
// port of the test's own, listed in a process file of the test's own.
struct LinkFixture {
    LinkFixture(const std::string& tag, int editorPort)
        : tmp(tag), port(editorPort),
          endpoint("PLYNTH_UNREAL_PROCESSES", pathToUtf8(tmp.path() / "unreal-processes.json"))
    {
        projectFolder = tmp.path() / "Project";
        unrealScripts = tmp.path() / "unreal";
        fs::create_directories(unrealScripts);
        std::ofstream(unrealScripts / "plynth_link.py") << "# stand in for the link script\n";
        scriptsVariable = std::make_unique<ScopedEnv>("PLYNTH_UNREAL_SCRIPTS", pathToUtf8(unrealScripts));

        request.projectFolder = projectFolder;
        request.reuse = false;
        request.project = squareProjectWithWalls();
        request.project.settings.name = "Square";
        request.link = std::string(kUnrealLinkId);
        fs::create_directories(projectFolder);
        BuildRequest built;
        built.projectFolder = projectFolder;
        built.project = request.project;
        requireOk(runBuild(built).status);
    }

    // Starts a fake editor with a project open. Only one runs at a time through this fixture.
    void openEditor(const std::string& project)
    {
        editor.reset();
        editor = std::make_unique<FakeUnrealEditor>(port, project,
                                                    [this](const std::string& command) { return script.run(command); });
        REQUIRE(editor->ready());
    }

    void closeEditor() { editor.reset(); }

    fs::path work() const { return linkFolder(projectFolder, kUnrealLinkId); }
    fs::path jobFile() const { return work() / "unreal_job.json"; }
    fs::path reportFile() const { return work() / "link_report.json"; }
    fs::path lockFile() const { return projectFolder / "build" / "build.lock"; }

    // The stored options of the Unreal link.
    EngineLinkOptions storedOptions() const
    {
        const ExportOptionsRead read = readExportOptions(projectFolder);
        requireOk(read.status);
        return engineLinkOptions(read.options, kUnrealLinkId);
    }

    // What the schema says about a written file. Empty when it passes.
    static std::string fileProblem(const std::string& schema, const fs::path& file)
    {
        const std::string text = readTextFile(file);
        if (text.empty()) return "no file " + pathToUtf8(file);
        return schemaProblemForText(schema, text);
    }

    TempDir tmp;
    int port;
    ScopedEnv endpoint;
    std::unique_ptr<ScopedEnv> scriptsVariable;
    fs::path projectFolder;
    fs::path unrealScripts;
    EngineLinkRequest request;
    FakeLinkScript script;
    std::unique_ptr<FakeUnrealEditor> editor;
};

// A link that does nothing, for the registry tests.
class TestLink final : public EngineLink {
public:
    explicit TestLink(std::string id) : id_(std::move(id)) {}
    std::string_view id() const override { return id_; }
    std::string_view name() const override { return "Test engine"; }
    std::string_view description() const override { return "Does nothing."; }
    ExportProfile profile() const override { return ExportProfile::Plain; }
    EngineEditorSearch findEditors(std::chrono::milliseconds, std::stop_token) const override { return {}; }
    Status deliver(const EngineDelivery&, EngineLinkReport&, const std::function<void(const EngineLinkProgress&)>&,
                   std::stop_token) const override
    {
        return {};
    }

private:
    std::string id_;
};

}

TEST_CASE("the Unreal Engine link is registered and links are entries of a registry", "[core][link]")
{
    const EngineLink* unreal = findEngineLink("unreal");
    REQUIRE(unreal);
    CHECK(unreal->id() == "unreal");
    CHECK(unreal->name() == "Unreal Engine");
    CHECK(unreal->profile() == ExportProfile::Unreal);
    CHECK_FALSE(unreal->description().empty());
    CHECK(findEngineLink("unity") == nullptr);

    CHECK_FALSE(registerEngineLink(nullptr));
    CHECK_FALSE(registerEngineLink(std::make_unique<TestLink>("unreal")));
    CHECK_FALSE(registerEngineLink(std::make_unique<TestLink>("Bad-Id")));
    CHECK_FALSE(registerEngineLink(std::make_unique<TestLink>("")));
    CHECK(registerEngineLink(std::make_unique<TestLink>("zz_registry_test")));
    CHECK(findEngineLink("zz_registry_test") != nullptr);
    CHECK(findEngineLink("unreal") == unreal);

    const std::vector<const EngineLink*> all = allEngineLinks();
    REQUIRE(all.size() >= 2);
    for (std::size_t i = 1; i < all.size(); ++i) CHECK(all[i - 1]->id() < all[i]->id());

    CHECK(engineLinkStageName(EngineLinkStage::Finding) == "finding");
    CHECK(engineLinkStageName(EngineLinkStage::Preparing) == "preparing");
    CHECK(engineLinkStageName(EngineLinkStage::Delivering) == "delivering");
    CHECK(engineLinkStageName(EngineLinkStage::Done) == "done");
    CHECK(linkFolder("D:/P", "unreal") == fs::path("D:/P") / "build" / "links" / "unreal");
}

TEST_CASE("a second send updates the assets in place and keeps the actors", "[core][link]")
{
    LinkFixture f("link-twice", 6922);
    f.openEditor("Cottage");
    const EngineLinkReport first = runEngineLink(f.request);
    requireOk(first.status);
    const EngineLinkReport second = runEngineLink(f.request);
    requireOk(second.status);

    CHECK(second.jobId != first.jobId);
    CHECK(f.editor->commands() == 2);
    REQUIRE_FALSE(second.assets.empty());
    CHECK(second.assets.size() == first.assets.size());
    CHECK(second.assets[0].path.rfind("/Game/Plynth/Square/Meshes/", 0) == 0);
    for (const EngineAssetResult& asset : second.assets) CHECK(asset.action == "updated");
    REQUIRE(second.actors.size() == 1);
    CHECK(second.actors[0].action == "kept");
    REQUIRE(second.target);
    CHECK(second.target->projectName == "Cottage");
    CHECK(f.storedOptions().target == first.target);

    const EngineLinkReportRead read = readEngineLinkReport(f.projectFolder, kUnrealLinkId);
    requireOk(read.status);
    CHECK(read.report.jobId == second.jobId);
}

TEST_CASE("a sync goes into the stored editor and is skipped without an error when it is not open", "[core][link][sync]")
{
    LinkFixture f("link-sync-none", 6923);
    CHECK(syncEngineLinks(f.request).empty());

    f.openEditor("Cottage");
    const EngineLinkReport sent = runEngineLink(f.request);
    requireOk(sent.status);

    const std::vector<EngineLinkReport> synced = syncEngineLinks(f.request);
    REQUIRE(synced.size() == 1);
    requireOk(synced[0].status);
    CHECK_FALSE(synced[0].skipped);
    CHECK(f.editor->commands() == 2);
    CHECK(synced[0].assets[0].action == "updated");

    f.closeEditor();
    const std::vector<EngineLinkReport> skipped = syncEngineLinks(f.request);
    REQUIRE(skipped.size() == 1);
    requireOk(skipped[0].status);
    CHECK(skipped[0].skipped);
    CHECK(skipped[0].link == "unreal");
    CHECK(skipped[0].skippedReason == "Unreal Engine is not open, so the building was not updated.");
    CHECK(skipped[0].exported.jobId.empty());
    CHECK(skipped[0].assets.empty());
    REQUIRE(skipped[0].target);
    CHECK(skipped[0].target->projectName == "Cottage");
    CHECK(schemaProblem("link-report.schema.json", nlohmann::json::parse(engineLinkReportToJson(skipped[0]).dump())).empty());

    // A skipped run leaves the report of the last real one.
    const EngineLinkReportRead read = readEngineLinkReport(f.projectFolder, kUnrealLinkId);
    requireOk(read.status);
    CHECK(read.report.jobId == synced[0].jobId);
    CHECK(f.storedOptions().target == sent.target);
}

TEST_CASE("a sync with another project open is skipped and sends nothing", "[core][link][sync]")
{
    LinkFixture f("link-sync-other", 6924);
    f.openEditor("Cottage");
    requireOk(runEngineLink(f.request).status);

    f.openEditor("Castle");
    const std::vector<EngineLinkReport> synced = syncEngineLinks(f.request);
    REQUIRE(synced.size() == 1);
    requireOk(synced[0].status);
    CHECK(synced[0].skipped);
    CHECK(synced[0].skippedReason.find("another project open") != std::string::npos);
    CHECK(synced[0].skippedReason.find("Cottage") != std::string::npos);
    CHECK(f.editor->commands() == 0);
    REQUIRE(f.storedOptions().target);
    CHECK(f.storedOptions().target->projectName == "Cottage");

    // A sync is skipped too when the link's sync is switched off, because it is not run at all.
    ExportOptionsRead read = readExportOptions(f.projectFolder);
    requireOk(read.status);
    read.options.links[std::string(kUnrealLinkId)].syncAfterBuild = false;
    requireOk(writeExportOptions(f.projectFolder, read.options));
    CHECK(syncEngineLinks(f.request).empty());
}

TEST_CASE("a send with no editor, or with several and none chosen, names the problem", "[core][link]")
{
    LinkFixture f("link-no-editor", 6926);
    const EngineLinkReport none = runEngineLink(f.request);
    CHECK(none.status.code == ErrorCode::EngineNotFound);
    CHECK(none.status.message.find("Unreal Engine is not open") != std::string::npos);
    CHECK_FALSE(none.skipped);
    CHECK_FALSE(fs::exists(f.reportFile()));
    CHECK_FALSE(fs::exists(f.work() / "out"));

    f.openEditor("Cottage");
    FakeUnrealEditor castle(7026, "Castle", [&f](const std::string& command) { return f.script.run(command); });
    REQUIRE(castle.ready());
    const EngineLinkReport several = runEngineLink(f.request);
    CHECK(several.status.code == ErrorCode::EngineNotFound);
    CHECK(several.status.message.find("Cottage (6926)") != std::string::npos);
    CHECK(several.status.message.find("Castle (7026)") != std::string::npos);

    f.request.editor = castle.nodeId();
    const EngineLinkReport chosen = runEngineLink(f.request);
    requireOk(chosen.status);
    CHECK(castle.commands() == 1);
    CHECK(f.editor->commands() == 0);
    REQUIRE(f.storedOptions().target);
    CHECK(f.storedOptions().target->projectName == "Castle");

    // With a stored target, a send by hand goes to that editor even when others are open.
    f.request.editor.clear();
    requireOk(runEngineLink(f.request).status);
    CHECK(castle.commands() == 2);
    CHECK(f.editor->commands() == 0);
}

TEST_CASE("a building folder owned by another project is not written and the editor's reason is given", "[core][link]")
{
    LinkFixture f("link-taken", 6927);
    f.openEditor("Cottage");
    f.script.mode = "folder_taken";
    const EngineLinkReport report = runEngineLink(f.request);
    CHECK(report.status.code == ErrorCode::EngineFailed);
    CHECK(report.status.message == "Content/Plynth/Square belongs to the Plynth project D:/Other. Rename this project.");
    CHECK(report.assets.empty());
    CHECK_FALSE(f.storedOptions().target);
    const nlohmann::json written = nlohmann::json::parse(readTextFile(f.reportFile()));
    CHECK(written["status"]["code"] == "engine_failed");

    f.script.mode = "plugin_not_loaded";
    const EngineLinkReport unloaded = runEngineLink(f.request);
    CHECK(unloaded.status.code == ErrorCode::EnginePluginMissing);
    CHECK(unloaded.status.message == kUnrealPluginOldLoaded);
    CHECK(nlohmann::json::parse(readTextFile(f.reportFile()))["status"]["code"] == "engine_plugin_missing");

    f.script.mode = "no_result";
    const EngineLinkReport silent = runEngineLink(f.request);
    CHECK(silent.status.code == ErrorCode::EngineFailed);
    CHECK(silent.status.message.find("wrote no result") != std::string::npos);
    CHECK(silent.status.message.find("plynth_link: error import_failed") != std::string::npos);
}

TEST_CASE("the link's own switches give a grouped send without materials", "[core][link]")
{
    LinkFixture f("link-switches", 6928);
    ExportOptions options;
    options.links[std::string(kUnrealLinkId)].packMaterials = false;
    options.links[std::string(kUnrealLinkId)].grouped = true;
    requireOk(writeExportOptions(f.projectFolder, options));
    REQUIRE(f.request.project.settings.exportMode == ExportMode::Single);

    f.openEditor("Cottage");
    const EngineLinkReport report = runEngineLink(f.request);
    requireOk(report.status);
    CHECK(report.grouped);
    CHECK_FALSE(report.packMaterials);
    CHECK(report.exported.exporter == "grouped");

    const nlohmann::json job = nlohmann::json::parse(readTextFile(f.jobFile()));
    CHECK(schemaProblem("unreal-job.schema.json", job).empty());
    CHECK_FALSE(job.contains("grouped"));
    CHECK(job["pack_materials"] == false);
    CHECK(job["materials_file"].is_null());
    // A native send has no group files: the meshes of the building are one entry, the link bundle.
    REQUIRE(job["meshes"].size() == 1);
    CHECK(job["meshes"][0]["group"] == "shell");
    CHECK_FALSE(job["meshes"][0]["assets"].empty());
    for (const EngineAssetResult& asset : report.assets) CHECK(asset.kind == "static_mesh");
    CHECK(report.actors.size() == job["meshes"].size());
}

TEST_CASE("a self check send asks the script for checks and keeps them in the report", "[core][link]")
{
    LinkFixture f("link-self-check", 6929);
    f.openEditor("Cottage");
    f.request.selfCheck = true;
    f.request.screenshot = f.tmp.path() / "shot.png";
    const EngineLinkReport report = runEngineLink(f.request);
    requireOk(report.status);

    const nlohmann::json job = nlohmann::json::parse(readTextFile(f.jobFile()));
    CHECK(schemaProblem("unreal-job.schema.json", job).empty());
    REQUIRE(job["checks"].is_object());
    REQUIRE(job["checks"]["expected_bounds"].is_object());
    CHECK(job["checks"]["expected_bounds"]["max"][0].get<double>() > 3.9);
    CHECK(pathFromUtf8(job["checks"]["screenshot"].get<std::string>()) == f.request.screenshot);

    REQUIRE(report.checks.size() == 1);
    CHECK(report.checks[0] == EngineCheckResult{"scale", "pass", "The building has the size of its walls."});
    CHECK(report.screenshot == f.request.screenshot);
    CHECK(LinkFixture::fileProblem("link-report.schema.json", f.reportFile()) == "");

    const EngineLinkReportRead read = readEngineLinkReport(f.projectFolder, kUnrealLinkId);
    requireOk(read.status);
    CHECK(read.report.checks == report.checks);
    CHECK(read.report.screenshot == report.screenshot);
}

TEST_CASE("a send names the materials file in its job and report", "[core][link][materials]")
{
    LinkFixture f("link-materials-file", 6932);
    f.openEditor("Cottage");
    const EngineLinkReport report = runEngineLink(f.request);
    requireOk(report.status);

    const nlohmann::json job = nlohmann::json::parse(readTextFile(f.jobFile()));
    CHECK(schemaProblem("unreal-job.schema.json", job).empty());
    CHECK(job["version"] == 4);
    CHECK(job["materials_file"] == "Square_materials.json");
    CHECK(job["checks"].is_null());
    CHECK(fs::is_regular_file(f.work() / "out" / "Square_materials.json"));
    CHECK(report.exported.materialsFile.filename() == "Square_materials.json");
    CHECK(report.userSlots.empty());

    const nlohmann::json materials = nlohmann::json::parse(readTextFile(f.work() / "out" / "Square_materials.json"));
    INFO(schemaProblem("export-materials.schema.json", materials));
    CHECK(schemaProblem("export-materials.schema.json", materials).empty());
    CHECK(materials["building"] == "Square");

    const EngineLinkReportRead read = readEngineLinkReport(f.projectFolder, kUnrealLinkId);
    requireOk(read.status);
    CHECK(read.report.exported.materialsFile == report.exported.materialsFile);
}

TEST_CASE("a swap probe reaches the job and the slots the script kept come back in the report", "[core][link][materials]")
{
    LinkFixture f("link-swap-probe", 6933);
    f.openEditor("Cottage");
    f.request.selfCheck = true;
    f.request.swapProbe = "Wall_w3_Left";
    const EngineLinkReport report = runEngineLink(f.request);
    requireOk(report.status);

    const nlohmann::json job = nlohmann::json::parse(readTextFile(f.jobFile()));
    CHECK(schemaProblem("unreal-job.schema.json", job).empty());
    CHECK(job["checks"]["swap_probe"] == "Wall_w3_Left");

    REQUIRE(report.userSlots.size() == 1);
    const std::string firstMesh = "/Game/Plynth/Square/Meshes/" + job["meshes"][0]["assets"][0]["asset"].get<std::string>();
    CHECK(report.userSlots[0] == EngineSlotResult{firstMesh, "Wall_w3_Left", "/Engine/BasicShapes/BasicShapeMaterial", "kept"});
    INFO(LinkFixture::fileProblem("link-report.schema.json", f.reportFile()));
    CHECK(LinkFixture::fileProblem("link-report.schema.json", f.reportFile()) == "");
    const EngineLinkReportRead read = readEngineLinkReport(f.projectFolder, kUnrealLinkId);
    requireOk(read.status);
    CHECK(read.report.userSlots == report.userSlots);

    // Without a self check the probe is not sent.
    f.request.selfCheck = false;
    requireOk(runEngineLink(f.request).status);
    CHECK(nlohmann::json::parse(readTextFile(f.jobFile()))["checks"].is_null());
}

TEST_CASE("the link report reads back, and unlink forgets the target", "[core][link]")
{
    LinkFixture f("link-report", 6930);
    CHECK(readEngineLinkReport(f.projectFolder, kUnrealLinkId).status.code == ErrorCode::NotFound);
    requireOk(unlinkEngine(f.projectFolder, kUnrealLinkId));

    f.openEditor("Cottage");
    const EngineLinkReport sent = runEngineLink(f.request);
    requireOk(sent.status);

    const EngineLinkReportRead read = readEngineLinkReport(f.projectFolder, kUnrealLinkId);
    requireOk(read.status);
    const EngineLinkReport& back = read.report;
    CHECK(back.status.ok());
    CHECK(back.link == "unreal");
    CHECK(back.jobId == sent.jobId);
    CHECK(back.startedAt == sent.startedAt);
    CHECK(back.elapsedMs == sent.elapsedMs);
    CHECK(back.target == sent.target);
    CHECK(back.contentPath == sent.contentPath);
    CHECK(back.packMaterials == sent.packMaterials);
    CHECK(back.grouped == sent.grouped);
    CHECK(back.assets == sent.assets);
    CHECK(back.actors == sent.actors);
    CHECK(back.reportFile == sent.reportFile);
    CHECK(back.logFile == sent.logFile);
    CHECK(back.exported.jobId == sent.exported.jobId);
    CHECK(back.exported.profile == ExportProfile::Unreal);
    CHECK(back.exported.exported);
    CHECK(back.exported.fileOutputs.size() == sent.exported.fileOutputs.size());
    CHECK(back.exported.files == sent.exported.files);

    std::ofstream(f.reportFile(), std::ios::binary) << R"({"format": "plynth-link-report", "version": 2})";
    CHECK(readEngineLinkReport(f.projectFolder, kUnrealLinkId).status.code == ErrorCode::BadFile);

    requireOk(unlinkEngine(f.projectFolder, kUnrealLinkId));
    CHECK_FALSE(f.storedOptions().target);
    CHECK(syncEngineLinks(f.request).empty());
    // Nothing else was set, so the options file is gone again.
    CHECK_FALSE(fs::exists(f.projectFolder / "export-options.json"));
    requireOk(unlinkEngine(f.projectFolder, kUnrealLinkId));
}

TEST_CASE("a send by hand does not go to another project unless that editor is chosen", "[core][link]")
{
    LinkFixture f("link-other-project", 6931);
    f.openEditor("Cottage");
    requireOk(runEngineLink(f.request).status);
    REQUIRE(f.storedOptions().target);

    f.openEditor("Castle");
    const EngineLinkReport refused = runEngineLink(f.request);
    CHECK(refused.status.code == ErrorCode::EngineNotFound);
    CHECK(refused.status.message.find("Castle") != std::string::npos);
    CHECK(refused.status.message.find("Cottage") != std::string::npos);
    CHECK(f.editor->commands() == 0);
    CHECK(f.storedOptions().target->projectName == "Cottage");

    f.request.editor = f.editor->nodeId();
    requireOk(runEngineLink(f.request).status);
    CHECK(f.editor->commands() == 1);
    CHECK(f.storedOptions().target->projectName == "Castle");
}

TEST_CASE("a link that does not ask for shaping gets hidden face removal only", "[core][link][budget]")
{
    class PlainLink final : public EngineLink {
    public:
        std::string_view id() const override { return "plainlink"; }
        std::string_view name() const override { return "Plain"; }
        std::string_view description() const override { return "A link with no wishes."; }
        ExportProfile profile() const override { return ExportProfile::Plain; }
        EngineEditorSearch findEditors(std::chrono::milliseconds, std::stop_token) const override { return {}; }
        Status deliver(const EngineDelivery&, EngineLinkReport&, const std::function<void(const EngineLinkProgress&)>&,
                       std::stop_token) const override
        {
            return {};
        }
    };
    const PlainLink link;
    CHECK(link.shaping() == ExportShaping{});
    CHECK(link.shaping().removeHiddenFaces);
    CHECK_FALSE(link.shaping().instances);
    CHECK(link.shaping().maxMeshSlots == 0);
}

TEST_CASE("a send of the shell or the parts reaches the job and the report, and a sync repeats it", "[core][link][shellparts]")
{
    LinkFixture f("link-send-part", 6942);
    f.openEditor("Cottage");
    CHECK(findEngineLink(kUnrealLinkId)->shaping().partsApart);

    f.request.part = EngineSendPart::Shell;
    const EngineLinkReport shell = runEngineLink(f.request);
    requireOk(shell.status);
    CHECK(shell.parts == std::vector<std::string>{"shell"});
    CHECK(nlohmann::json::parse(readTextFile(f.jobFile()))["send"] == nlohmann::json{{"shell", true}, {"openings", false}, {"props", false}});
    CHECK(nlohmann::json::parse(readTextFile(f.reportFile()))["parts"] == nlohmann::json::array({"shell"}));

    // A sync sends the project's stored parts, not the one off part of the last send.
    const std::vector<EngineLinkReport> synced = syncEngineLinks(f.request);
    REQUIRE(synced.size() == 1);
    requireOk(synced[0].status);
    CHECK(synced[0].parts == std::vector<std::string>{"shell", "parts"});
    CHECK(nlohmann::json::parse(readTextFile(f.jobFile()))["send"] == nlohmann::json{{"shell", true}, {"openings", true}, {"props", true}});

    f.request.part = EngineSendPart::Parts;
    const EngineLinkReport parts = runEngineLink(f.request);
    requireOk(parts.status);
    CHECK(parts.parts == std::vector<std::string>{"parts"});
    CHECK(nlohmann::json::parse(readTextFile(f.jobFile()))["send"] == nlohmann::json{{"shell", false}, {"openings", true}, {"props", true}});

    f.request.part = EngineSendPart::All;
    const EngineLinkReport all = runEngineLink(f.request);
    requireOk(all.status);
    CHECK(all.parts == std::vector<std::string>{"shell", "parts"});
    const std::vector<EngineLinkReport> syncedAll = syncEngineLinks(f.request);
    REQUIRE(syncedAll.size() == 1);
    CHECK(nlohmann::json::parse(readTextFile(f.jobFile()))["send"] == nlohmann::json{{"shell", true}, {"openings", true}, {"props", true}});
}

TEST_CASE("an old send part stands for a send set", "[core][link][send]")
{
    CHECK(sendSetOfPart(EngineSendPart::All) == EngineSendSet{true, true, true});
    CHECK(sendSetOfPart(EngineSendPart::Shell) == EngineSendSet{true, false, false});
    CHECK(sendSetOfPart(EngineSendPart::Parts) == EngineSendSet{false, true, true});
    CHECK(engineActionName(EngineAction::Send) == "send");
    CHECK(engineActionName(EngineAction::Remove) == "remove");

    EngineLinkRequest request;
    CHECK(request.action == EngineAction::Send);
    CHECK(effectiveSendSet(request) == EngineSendSet{});
    request.part = EngineSendPart::Parts;
    CHECK(effectiveSendSet(request) == EngineSendSet{false, true, true});
    request.send = EngineSendSet{true, true, false};
    CHECK(effectiveSendSet(request) == EngineSendSet{false, true, false});
    request.part = EngineSendPart::All;
    CHECK(effectiveSendSet(request) == EngineSendSet{true, true, false});
}

TEST_CASE("a send set on the request reaches the job and the report", "[core][link][send]")
{
    LinkFixture f("link-send-set", 6951);
    f.openEditor("Cottage");
    f.request.send = EngineSendSet{false, true, false};
    const EngineLinkReport report = runEngineLink(f.request);
    requireOk(report.status);
    CHECK(report.parts == std::vector<std::string>{"parts"});
    const nlohmann::json job = nlohmann::json::parse(readTextFile(f.jobFile()));
    CHECK(job["send"] == nlohmann::json{{"shell", false}, {"openings", true}, {"props", false}});
    CHECK(job["action"] == "send");
    CHECK(job["blueprint"]["name"] == "BP_Square");
}

TEST_CASE("a sync sends the stored send set and a run's own set wins for that run only", "[core][link][send][sync]")
{
    LinkFixture f("link-send-stored", 6952);
    f.openEditor("Cottage");
    requireOk(runEngineLink(f.request).status);
    ExportOptionsRead read = readExportOptions(f.projectFolder);
    requireOk(read.status);
    read.options.links[std::string(kUnrealLinkId)].send = EngineSendSet{true, false, true};
    requireOk(writeExportOptions(f.projectFolder, read.options));

    const std::vector<EngineLinkReport> synced = syncEngineLinks(f.request);
    REQUIRE(synced.size() == 1);
    requireOk(synced[0].status);
    CHECK(nlohmann::json::parse(readTextFile(f.jobFile()))["send"] == nlohmann::json{{"shell", true}, {"openings", false}, {"props", true}});

    f.request.send = EngineSendSet{false, true, false};
    requireOk(runEngineLink(f.request).status);
    CHECK(nlohmann::json::parse(readTextFile(f.jobFile()))["send"] == nlohmann::json{{"shell", false}, {"openings", true}, {"props", false}});
    f.request.send.reset();
    requireOk(runEngineLink(f.request).status);
    CHECK(nlohmann::json::parse(readTextFile(f.jobFile()))["send"] == nlohmann::json{{"shell", true}, {"openings", false}, {"props", true}});
}

TEST_CASE("a send with nothing selected is refused before anything runs", "[core][link][send]")
{
    LinkFixture f("link-send-none", 6953);
    f.openEditor("Cottage");
    f.request.send = EngineSendSet{false, false, false};
    const EngineLinkReport report = runEngineLink(f.request);
    CHECK(report.status.code == ErrorCode::InvalidValue);
    CHECK(f.script.runs == 0);
    CHECK_FALSE(fs::exists(f.reportFile()));
}

TEST_CASE("the link report of version 2 keeps the Blueprint, mesh counts and old actors and a version 1 report still reads", "[core][link][contract]")
{
    TempDir tmp("link-report-v2");
    EngineLinkReport report;
    report.link = std::string(kUnrealLinkId);
    report.jobId = "link-3f9a07c1";
    report.contentPath = "/Game/Plynth/Flat";
    report.reportFile = linkFolder(tmp.path(), kUnrealLinkId) / pathFromUtf8(kLinkReportFileName);
    const Json plain = engineLinkReportToJson(report);
    CHECK(plain["version"] == 2);
    for (const char* key : {"blueprint", "changed_meshes", "unchanged_meshes", "removed", "shared_clean", "old_actors_elsewhere", "used_elsewhere"}) {
        CHECK_FALSE(plain.contains(key));
    }

    report.blueprint = "/Game/Plynth/Flat/BP_Flat";
    report.changedMeshes = 2;
    report.unchangedMeshes = 7;
    report.removed = true;
    report.sharedClean = "dry_run";
    report.oldActorsElsewhere = {"L_Town", "L_Village"};
    report.usedElsewhere = {"/Game/Maps/L_Town"};
    const Json json = engineLinkReportToJson(report);
    INFO(schemaProblem("link-report.schema.json", nlohmann::json::parse(json.dump())));
    CHECK(schemaProblem("link-report.schema.json", nlohmann::json::parse(json.dump())).empty());
    CHECK(json["blueprint"] == "/Game/Plynth/Flat/BP_Flat");
    CHECK(json["changed_meshes"] == 2);
    CHECK(json["unchanged_meshes"] == 7);
    CHECK(json["removed"] == true);
    CHECK(json["shared_clean"] == "dry_run");
    fs::create_directories(report.reportFile.parent_path());
    std::ofstream(report.reportFile, std::ios::binary) << json.dump(2);
    const EngineLinkReportRead read = readEngineLinkReport(tmp.path(), kUnrealLinkId);
    requireOk(read.status);
    CHECK(read.report.blueprint == report.blueprint);
    CHECK(read.report.changedMeshes == 2);
    CHECK(read.report.unchangedMeshes == 7);
    CHECK(read.report.removed);
    CHECK(read.report.sharedClean == "dry_run");
    CHECK(read.report.oldActorsElsewhere == report.oldActorsElsewhere);
    CHECK(read.report.usedElsewhere == report.usedElsewhere);

    // A report written before Unreal 2.0 reads with the new fields empty and fits the version 1 schema.
    Json old = plain;
    old["version"] = 1;
    std::ofstream(report.reportFile, std::ios::binary) << old.dump(2);
    const EngineLinkReportRead older = readEngineLinkReport(tmp.path(), kUnrealLinkId);
    requireOk(older.status);
    CHECK(older.report.blueprint.empty());
    CHECK(older.report.changedMeshes == 0);
    CHECK_FALSE(older.report.removed);
    CHECK(schemaProblem("link-report.v1.schema.json", nlohmann::json::parse(old.dump())).empty());
    CHECK_FALSE(schemaProblem("link-report.schema.json", nlohmann::json::parse(old.dump())).empty());
}

TEST_CASE("the sent record reads back only for its own target", "[core][link][sent]")
{
    TempDir tmp("link-sent");
    const fs::path root = tmp.path() / "Game";
    CHECK(readSentRecord(tmp.path(), kUnrealLinkId, root).empty());

    const std::map<std::string, std::string> assets{{"/Game/Plynth/Flat/Meshes/SM_Flat_Shell_f1", std::string(40, 'a')},
                                                    {"/Game/Plynth/Kit/Wall/SM_Kit_Wall_300x300x20_a1b2c3d4e5f6", std::string(40, 'b')}};
    const Json json = sentRecordToJson(root, assets);
    CHECK(json["format"] == "plynth-link-sent");
    CHECK(json["version"] == 1);
    fs::create_directories(linkFolder(tmp.path(), kUnrealLinkId));
    const fs::path file = linkFolder(tmp.path(), kUnrealLinkId) / pathFromUtf8(kLinkSentFileName);
    std::ofstream(file, std::ios::binary) << json.dump(2);
    CHECK(readSentRecord(tmp.path(), kUnrealLinkId, root) == assets);
    // Another editor project: everything counts as changed.
    CHECK(readSentRecord(tmp.path(), kUnrealLinkId, tmp.path() / "Other").empty());

    std::ofstream(file, std::ios::binary) << R"({"format": "plynth-link-sent", "version": 2, "target": "x", "assets": {}})";
    CHECK(readSentRecord(tmp.path(), kUnrealLinkId, root).empty());
    std::ofstream(file, std::ios::binary) << "not json";
    CHECK(readSentRecord(tmp.path(), kUnrealLinkId, root).empty());
    Json badHash = json;
    badHash["assets"]["/Game/x"] = 3;
    std::ofstream(file, std::ios::binary) << badHash.dump();
    CHECK(readSentRecord(tmp.path(), kUnrealLinkId, root).empty());
}

TEST_CASE("a remove takes the building out of the editor, forgets the target and the sent record", "[core][link][remove]")
{
    LinkFixture f("link-remove", 6941);
    EngineLinkReport none;
    EngineLinkRequest unknown = f.request;
    unknown.link = "nothing";
    CHECK(removeFromEngine(unknown, none).code == ErrorCode::NotFound);

    f.openEditor("Cottage");
    f.request.reuse = true;
    requireOk(runEngineLink(f.request).status);
    REQUIRE(f.storedOptions().target);
    const fs::path sent = f.work() / pathFromUtf8(kLinkSentFileName);
    REQUIRE(fs::exists(sent));

    EngineLinkRequest request = f.request;
    request.removeFolder = true;
    EngineLinkReport report;
    requireOk(removeFromEngine(request, report));
    CHECK(report.removed);
    CHECK(report.contentPath == "/Game/Plynth/Square");
    REQUIRE(report.actors.size() == 1);
    CHECK(report.actors[0].action == "removed");
    REQUIRE_FALSE(report.assets.empty());
    for (const EngineAssetResult& asset : report.assets) CHECK(asset.action == "removed");
    CHECK(report.usedElsewhere.empty());
    CHECK(f.editor->commands() == 2);

    // The job is a remove job of the schema: the folder switch and no meshes.
    INFO(f.script.schemaProblem);
    CHECK(f.script.schemaProblem.empty());
    const Json job = Json::parse(readTextFile(f.jobFile()));
    CHECK(job["action"] == "remove");
    CHECK(job["remove"]["folder"] == true);
    CHECK_FALSE(job.contains("meshes"));

    CHECK_FALSE(f.storedOptions().target);
    CHECK_FALSE(fs::exists(sent));
    INFO(LinkFixture::fileProblem("link-report.schema.json", f.reportFile()));
    CHECK(LinkFixture::fileProblem("link-report.schema.json", f.reportFile()) == "");
    const EngineLinkReportRead read = readEngineLinkReport(f.projectFolder, kUnrealLinkId);
    requireOk(read.status);
    CHECK(read.report.removed);

    // runEngineLink with the remove action is the same run; without the folder only the actors go.
    request.action = EngineAction::Remove;
    request.removeFolder = false;
    const EngineLinkReport again = runEngineLink(request);
    requireOk(again.status);
    CHECK(Json::parse(readTextFile(f.jobFile()))["remove"]["folder"] == false);
}

TEST_CASE("a shared clean lists first, deletes on request, and leaves the building and its record alone", "[core][link][clean]")
{
    LinkFixture f("link-clean", 6945);
    CHECK(engineActionName(EngineAction::CleanShared) == "clean_shared");
    EngineLinkReport none;
    EngineLinkRequest unknown = f.request;
    unknown.link = "nothing";
    CHECK(cleanSharedInEngine(unknown, none).code == ErrorCode::NotFound);

    f.openEditor("Cottage");
    f.request.reuse = true;
    requireOk(runEngineLink(f.request).status);
    const fs::path sent = f.work() / pathFromUtf8(kLinkSentFileName);
    REQUIRE(fs::exists(sent));
    REQUIRE(f.storedOptions().target);

    EngineLinkReport report;
    requireOk(cleanSharedInEngine(f.request, report));
    CHECK(report.sharedClean == "dry_run");
    CHECK_FALSE(report.removed);
    REQUIRE(report.assets.size() == 2);
    CHECK(report.assets[0].action == "unchanged");
    CHECK(report.assets[1].action == "would_remove");
    CHECK(report.actors.empty());
    INFO(f.script.schemaProblem);
    CHECK(f.script.schemaProblem.empty());
    Json job = Json::parse(readTextFile(f.jobFile()));
    CHECK(job["action"] == "clean_shared");
    CHECK(job["clean"] == Json{{"dry_run", true}});
    CHECK_FALSE(job.contains("meshes"));
    CHECK_FALSE(job.contains("remove"));

    EngineLinkRequest request = f.request;
    request.cleanDelete = true;
    requireOk(cleanSharedInEngine(request, report));
    CHECK(report.sharedClean == "done");
    CHECK(report.assets[1].action == "removed");
    job = Json::parse(readTextFile(f.jobFile()));
    CHECK(job["clean"] == Json{{"dry_run", false}});
    INFO(f.script.schemaProblem);
    CHECK(f.script.schemaProblem.empty());

    // The building stays linked and recorded, and the report reads back.
    CHECK(fs::exists(sent));
    CHECK(f.storedOptions().target);
    INFO(LinkFixture::fileProblem("link-report.schema.json", f.reportFile()));
    CHECK(LinkFixture::fileProblem("link-report.schema.json", f.reportFile()) == "");
    const EngineLinkReportRead read = readEngineLinkReport(f.projectFolder, kUnrealLinkId);
    requireOk(read.status);
    CHECK(read.report.sharedClean == "done");
    CHECK(read.report.assets.size() == 2);

    // It needs no build, and it is never a sync.
    fs::remove(f.projectFolder / "build" / "building.blend");
    requireOk(cleanSharedInEngine(f.request, report));
    request.action = EngineAction::CleanShared;
    request.sync = true;
    CHECK(runEngineLink(request).status.code == ErrorCode::InvalidValue);
}

TEST_CASE("a shared clean deletes only what the user confirmed and refuses a list from another project", "[core][link][clean]")
{
    LinkFixture f("link-clean-only", 6947);
    f.openEditor("Cottage");
    f.request.reuse = true;
    requireOk(runEngineLink(f.request).status);

    EngineLinkReport report;
    EngineLinkRequest request = f.request;
    request.cleanDelete = true;
    request.cleanOnly = {"/Game/Plynth/Shared/Textures/T_other_C_00000000"};
    requireOk(cleanSharedInEngine(request, report));
    CHECK(report.assets[1].action == "unchanged");
    Json job = Json::parse(readTextFile(f.jobFile()));
    CHECK(job["clean"] == Json{{"dry_run", false}, {"only", Json::array({"/Game/Plynth/Shared/Textures/T_other_C_00000000"})}});
    INFO(f.script.schemaProblem);
    CHECK(f.script.schemaProblem.empty());

    request.cleanOnly = {"/Game/Plynth/Shared/Textures/T_free_C_5f6a7b8c"};
    requireOk(cleanSharedInEngine(request, report));
    CHECK(report.assets[1].action == "removed");

    EngineTarget other;
    other.projectName = "Castle";
    other.projectRoot = f.projectFolder / "elsewhere";
    request.cleanTarget = other;
    const Status refused = cleanSharedInEngine(request, report);
    CHECK(refused.code == ErrorCode::InvalidValue);
    CHECK(refused.message.find("List them again") != std::string::npos);

    request.cleanTarget.reset();
    request.cleanDelete = false;
    CHECK(cleanSharedInEngine(request, report).code == ErrorCode::InvalidValue);
}

TEST_CASE("a remove needs no build, names what still uses the building, and is never a sync", "[core][link][remove]")
{
    LinkFixture f("link-remove-kept", 6943);
    fs::remove(f.projectFolder / "build" / "building.blend");
    EngineLinkReport report;
    CHECK(removeFromEngine(f.request, report).code == ErrorCode::EngineNotFound);
    CHECK_FALSE(report.removed);

    f.openEditor("Cottage");
    f.script.mode = "used_elsewhere";
    f.script.assets.insert("/Game/Plynth/Square/BP_Square");
    EngineLinkRequest request = f.request;
    request.removeFolder = true;
    requireOk(removeFromEngine(request, report));
    CHECK(report.removed);
    CHECK(report.usedElsewhere == std::vector<std::string>{"/Game/Maps/L_Town"});
    CHECK_FALSE(f.storedOptions().target);
    INFO(LinkFixture::fileProblem("link-report.schema.json", f.reportFile()));
    CHECK(LinkFixture::fileProblem("link-report.schema.json", f.reportFile()) == "");
    CHECK(readEngineLinkReport(f.projectFolder, kUnrealLinkId).report.usedElsewhere == report.usedElsewhere);

    request.action = EngineAction::Remove;
    request.sync = true;
    CHECK(runEngineLink(request).status.code == ErrorCode::InvalidValue);
}

TEST_CASE("a send to an editor without Plynth Link loaded stops before anything is sent", "[core][link][plugin]")
{
    LinkFixture f("link-unloaded", 6990);
    f.editor = std::make_unique<FakeUnrealEditor>(6990, "Cottage", [&f](const std::string& command) { return f.script.run(command); }, false);
    const EngineLinkReport report = runEngineLink(f.request);
    CHECK(report.status.code == ErrorCode::EnginePluginMissing);
    CHECK(report.status.message == kUnrealPluginNotLoaded);
    CHECK(f.script.runs == 0);
    CHECK_FALSE(f.storedOptions().target);
}

TEST_CASE("a send says so when Unreal closes while the building is prepared", "[core][link][plugin]")
{
    LinkFixture f("link-closed", 6991);
    f.openEditor("Cottage");
    const EngineLinkReport report = runEngineLink(f.request, [&](const EngineLinkProgress& p) {
        if (p.stage == EngineLinkStage::Preparing) f.editor.reset();
    });
    CHECK(report.status.code == ErrorCode::EngineNotFound);
    CHECK(report.status.message == kUnrealClosed);
    CHECK(f.script.runs == 0);
}

TEST_CASE("a send prepares the native export, runs the script in the editor and stores the target", "[core][link]")
{
    LinkFixture f("link-send-native", 6921);
    f.openEditor("Cottage");
    std::vector<EngineLinkStage> stages;
    const EngineLinkReport report = runEngineLink(f.request, [&](const EngineLinkProgress& p) {
        if (stages.empty() || stages.back() != p.stage) stages.push_back(p.stage);
    });
    requireOk(report.status);
    CHECK(stages == std::vector<EngineLinkStage>{EngineLinkStage::Finding, EngineLinkStage::Preparing,
                                                 EngineLinkStage::Delivering, EngineLinkStage::Done});
    CHECK_FALSE(report.skipped);
    CHECK(report.jobId.rfind("link-", 0) == 0);
    REQUIRE(report.target);
    CHECK(report.target->projectName == "Cottage");
    CHECK(report.contentPath == "/Game/Plynth/Square");

    CHECK(report.exported.profile == ExportProfile::Unreal);
    CHECK(report.exported.exported);
    CHECK(fs::is_regular_file(report.exported.linkBundleFile));
    CHECK(report.exported.linkBundleFile.parent_path() == f.work() / "out");
    CHECK_FALSE(fs::exists(f.projectFolder / "export"));
    CHECK_FALSE(fs::exists(f.lockFile()));
    CHECK_FALSE(report.assets.empty());
    CHECK_FALSE(report.actors.empty());

    REQUIRE(f.editor->commands() == 1);
    const std::vector<std::string> parts = quotedParts(f.editor->lastCommand());
    REQUIRE(parts.size() == 2);
    CHECK(pathFromUtf8(parts[0]) == f.unrealScripts / "plynth_link.py");
    CHECK(pathFromUtf8(parts[1]) == f.jobFile());
    INFO(f.script.schemaProblem);
    CHECK(f.script.schemaProblem.empty());
    INFO(LinkFixture::fileProblem("unreal-job.schema.json", f.jobFile()));
    CHECK(LinkFixture::fileProblem("unreal-job.schema.json", f.jobFile()) == "");
    CHECK(LinkFixture::fileProblem("link-report.schema.json", f.reportFile()) == "");
    CHECK(readTextFile(report.logFile).find("plynth_link: ok") != std::string::npos);

    const EngineLinkOptions stored = f.storedOptions();
    REQUIRE(stored.target);
    CHECK(stored.target->projectName == "Cottage");
    CHECK(stored.target->engineVersion == "5.9.0"); // the version the editor reports
}

TEST_CASE("a send of an unchanged building keeps the export and a changed plan makes it again", "[core][link]")
{
    LinkFixture f("link-send-kept", 6961);
    f.openEditor("Cottage");
    f.request.reuse = true;
    const EngineLinkReport first = runEngineLink(f.request);
    requireOk(first.status);
    CHECK_FALSE(first.exported.kept);
    const EngineLinkReport second = runEngineLink(f.request);
    requireOk(second.status);
    CHECK(second.exported.kept);
    CHECK(f.editor->commands() == 2);
    f.request.project.plan.floors[0].walls[0].thickness = 0.3;
    BuildRequest again;
    again.projectFolder = f.projectFolder;
    again.project = f.request.project;
    requireOk(runBuild(again).status);
    const EngineLinkReport third = runEngineLink(f.request);
    requireOk(third.status);
    CHECK_FALSE(third.exported.kept);
}

TEST_CASE("a send with no build is refused and nothing runs in the editor", "[core][link]")
{
    LinkFixture f("link-send-nobuild", 6962);
    f.openEditor("Cottage");
    fs::remove_all(f.projectFolder / "build" / "building.glb");
    const EngineLinkReport report = runEngineLink(f.request);
    CHECK(report.status.code == ErrorCode::NotFound);
    CHECK(report.status.message.find("Build the project first.") != std::string::npos);
    CHECK(f.editor->commands() == 0);
}

namespace {

// Rebuilds the fixture's project after a change of the plan, so the building file follows it.
void rebuildWith(LinkFixture& f, double wallThickness)
{
    f.request.project.plan.floors[0].walls[0].thickness = wallThickness;
    BuildRequest again;
    again.projectFolder = f.projectFolder;
    again.project = f.request.project;
    requireOk(runBuild(again).status);
}

}

TEST_CASE("a blocked export sends nothing and stores no target", "[core][link]")
{
    LinkFixture f("link-blocked", 6935);
    f.openEditor("Cottage");
    // A material slot with a name the naming rules refuse makes a check fail.
    const fs::path built = f.projectFolder / "build" / "building.glb";
    GlbRead read = readGlb(built);
    requireOk(read.status);
    REQUIRE_FALSE(read.scene.materials.empty());
    read.scene.materials[0].slot = "Wall One";
    requireOk(writeGlb(read.scene, built));

    const EngineLinkReport report = runEngineLink(f.request);
    CHECK(report.status.code == ErrorCode::QualityFailed);
    CHECK(report.exported.status.code == ErrorCode::QualityFailed);
    CHECK_FALSE(report.exported.exported);
    CHECK_FALSE(report.skipped);
    CHECK(report.jobId.empty());
    CHECK(report.assets.empty());
    CHECK(f.editor->commands() == 0);
    CHECK_FALSE(fs::exists(f.jobFile()));
    CHECK_FALSE(f.storedOptions().target);
    CHECK_FALSE(fs::exists(f.lockFile()));

    INFO(LinkFixture::fileProblem("link-report.schema.json", f.reportFile()));
    CHECK(LinkFixture::fileProblem("link-report.schema.json", f.reportFile()) == "");
    const nlohmann::json written = nlohmann::json::parse(readTextFile(f.reportFile()));
    CHECK(written["status"]["code"] == "quality_failed");
    CHECK(written["export"]["error"]["code"] == "quality_failed");
    CHECK(written["assets"].empty());

    // Forcing goes past the failed check and sends.
    f.request.settings.force = true;
    requireOk(runEngineLink(f.request).status);
    CHECK(f.editor->commands() == 1);
}

TEST_CASE("a forced send of an older build leaves nothing for live changes to start from", "[core][link][live]")
{
    LinkFixture f("link-forced-old", 6953);
    f.openEditor("Cottage");
    requireOk(runEngineLink(f.request).status);
    CHECK(hasLiveBase(f.projectFolder, kUnrealLinkId));

    // The plan went on, but the build did not.
    f.request.project.plan.floors[0].ceilingHeight += 0.25;
    f.request.settings.force = true;
    requireOk(runEngineLink(f.request).status);
    CHECK_FALSE(hasLiveBase(f.projectFolder, kUnrealLinkId));
}

TEST_CASE("a second send tells the editor that nothing changed, and a changed mesh is sent again", "[core][link][sync][fingerprint]")
{
    LinkFixture f("link-fingerprint", 6954);
    f.openEditor("Cottage");
    f.request.reuse = true;

    const EngineLinkReport first = runEngineLink(f.request);
    requireOk(first.status);
    CHECK(f.script.schemaProblem.empty());
    const nlohmann::json firstJob = nlohmann::json::parse(readTextFile(f.jobFile()));
    CHECK(firstJob["changed"]["everything"] == true);
    REQUIRE(first.sync.has_value());
    CHECK(first.sync->everything);
    CHECK(first.sync->changedMeshes > 0);
    CHECK(first.sync->unchangedMeshes == 0);
    REQUIRE(first.timing.has_value());
    CHECK(first.timing->deliverMs >= 0);
    CHECK(first.timing->editorMs == 1200);
    const EngineLinkReportRead written = readEngineLinkReport(f.projectFolder, kUnrealLinkId);
    requireOk(written.status);
    CHECK(written.report.sync == first.sync);
    CHECK(written.report.timing == first.timing);
    CHECK(f.fileProblem("link-report.schema.json", f.reportFile()) == "");
    const auto record = readSentRecord(f.projectFolder, kUnrealLinkId, first.target->projectRoot);
    CHECK_FALSE(record.empty());

    const EngineLinkReport second = runEngineLink(f.request);
    requireOk(second.status);
    const nlohmann::json secondJob = nlohmann::json::parse(readTextFile(f.jobFile()));
    CHECK(secondJob["changed"]["everything"] == false);
    REQUIRE_FALSE(secondJob["changed"]["meshes"].empty());
    for (const auto& [name, changed] : secondJob["changed"]["meshes"].items()) CHECK_FALSE(changed.get<bool>());
    for (const auto& [name, changed] : secondJob["changed"]["materials"].items()) CHECK_FALSE(changed.get<bool>());
    REQUIRE(second.sync.has_value());
    CHECK_FALSE(second.sync->everything);
    CHECK(second.sync->changedMeshes == 0);
    CHECK(second.sync->unchangedMeshes == first.sync->changedMeshes);

    // A thicker wall gives the wall meshes other data, so the next send marks some meshes changed and keeps the rest.
    rebuildWith(f, 0.3);
    const EngineLinkReport third = runEngineLink(f.request);
    requireOk(third.status);
    const nlohmann::json thirdJob = nlohmann::json::parse(readTextFile(f.jobFile()));
    bool anyChanged = false;
    for (const auto& [name, changed] : thirdJob["changed"]["meshes"].items()) anyChanged = anyChanged || changed.get<bool>();
    CHECK(anyChanged);

    // Sending everything again ignores the record.
    f.request.reuse = false;
    requireOk(runEngineLink(f.request).status);
    CHECK(nlohmann::json::parse(readTextFile(f.jobFile()))["changed"]["everything"] == true);
}

TEST_CASE("a send that failed does not replace the record of the last good one", "[core][link][sync][fingerprint]")
{
    LinkFixture f("link-fingerprint-fail", 6955);
    f.openEditor("Cottage");
    f.request.reuse = true;
    requireOk(runEngineLink(f.request).status);
    const EngineLinkReport good = readEngineLinkReport(f.projectFolder, kUnrealLinkId).report;
    REQUIRE(good.target);
    const auto before = readSentRecord(f.projectFolder, kUnrealLinkId, good.target->projectRoot);
    REQUIRE_FALSE(before.empty());

    rebuildWith(f, 0.3);
    f.script.mode = "folder_taken";
    const EngineLinkReport failed = runEngineLink(f.request);
    CHECK_FALSE(failed.status.ok());
    CHECK(readSentRecord(f.projectFolder, kUnrealLinkId, good.target->projectRoot) == before);

    f.script.mode = "ok";
    requireOk(runEngineLink(f.request).status);
    CHECK(readSentRecord(f.projectFolder, kUnrealLinkId, good.target->projectRoot) != before);
}

TEST_CASE("a send whose furniture waits runs a second job and reads like one send", "[core][link][standins]")
{
    LinkFixture f("link-building-first", 6994);
    f.openEditor("Cottage");
    f.script.boxes = 3;
    std::vector<EngineLinkProgress> steps;
    const EngineLinkReport report = runEngineLink(f.request, [&](const EngineLinkProgress& p) { steps.push_back(p); });
    requireOk(report.status);
    CHECK(f.editor->commands() == 2);

    std::vector<std::string> shown;
    for (const EngineLinkProgress& p : steps) {
        if (p.buildingShown) shown.push_back(p.message);
    }
    CHECK(shown == std::vector<std::string>{"The building is in Cottage. The furniture is still coming."});
    CHECK(steps.back().stage == EngineLinkStage::Done);

    // What the first job made counts as made, though the second one found it there.
    REQUIRE_FALSE(report.assets.empty());
    for (const EngineAssetResult& asset : report.assets) CHECK(asset.action == "created");
    REQUIRE(report.actors.size() == 1);
    CHECK(report.actors[0].action == "spawned");

    REQUIRE(report.timing);
    CHECK(report.timing->editorMs == 2400);
    CHECK(report.timing->buildingMs >= report.timing->exportMs);
    CHECK(report.timing->buildingMs < report.elapsedMs);
    CHECK(LinkFixture::fileProblem("link-report.schema.json", f.reportFile()) == "");
    const EngineLinkReportRead written = readEngineLinkReport(f.projectFolder, kUnrealLinkId);
    requireOk(written.status);
    CHECK(written.report.timing == report.timing);
    REQUIRE(report.target);
    CHECK_FALSE(readSentRecord(f.projectFolder, kUnrealLinkId, report.target->projectRoot).empty());

    // The next send has nothing that waits, so it is one job and its report has no time for the building alone.
    const EngineLinkReport next = runEngineLink(f.request);
    requireOk(next.status);
    CHECK(f.editor->commands() == 3);
    REQUIRE(next.timing);
    CHECK(next.timing->buildingMs == 0);
    CHECK_FALSE(nlohmann::json::parse(readTextFile(f.reportFile()))["timing"].contains("building_ms"));
}

TEST_CASE("the job after the quick one is the same job without quick_first", "[core][link][standins]")
{
    LinkFixture f("link-building-first-job", 6995);
    f.openEditor("Cottage");
    const EngineLinkReport made = runEngineLink(f.request);
    requireOk(made.status);
    f.script.jobs.clear();
    f.script.assets.clear();
    f.script.actors.clear();
    f.script.boxes = 1;

    ExportReport exported = made.exported;
    exported.libraryManifestFile = f.work() / "out" / "Square_library.json";
    std::ofstream(exported.libraryManifestFile)
        << R"({"format": "plynth-library-manifest", "version": 1, "assets": [], "materials": [], "textures": []})";
    EngineDelivery delivery;
    delivery.projectFolder = f.projectFolder;
    delivery.project = f.request.project;
    const EngineLink* unreal = findEngineLink(kUnrealLinkId);
    REQUIRE(unreal);
    const EngineEditorSearch search = unreal->findEditors(std::chrono::seconds(5), {});
    REQUIRE(search.editors.size() == 1);
    delivery.editor = search.editors[0];
    delivery.exported = &exported;
    delivery.workFolder = f.work();
    delivery.jobId = "link-3f9a07c1";
    EngineLinkReport report;
    requireOk(unreal->deliver(delivery, report, {}, {}));

    CHECK(f.script.schemaProblem.empty());
    REQUIRE(f.script.jobs.size() == 2);
    Json first = f.script.jobs[0];
    CHECK(first["quick_first"] == true);
    first.erase("quick_first");
    CHECK(first == f.script.jobs[1]);
}

TEST_CASE("a send stopped after the building came in says so and is not recorded as sent", "[core][link][standins]")
{
    LinkFixture f("link-building-first-stop", 6996);
    f.openEditor("Cottage");
    f.script.boxes = 3;
    std::stop_source stop;
    const EngineLinkReport report = runEngineLink(
        f.request, [&](const EngineLinkProgress& p) { if (p.buildingShown) stop.request_stop(); }, stop.get_token());
    CHECK(report.status.code == ErrorCode::Cancelled);
    CHECK(report.status.message.find("plain boxes in place of its furniture. Send it again") != std::string::npos);
    CHECK(f.editor->commands() == 1);
    CHECK_FALSE(f.storedOptions().target);
    CHECK_FALSE(fs::exists(f.lockFile()));

    // The next send finishes the building.
    requireOk(runEngineLink(f.request).status);
    CHECK(f.editor->commands() == 2);
}

TEST_CASE("a send whose second job fails is a failed send that says what is in Unreal", "[core][link][standins]")
{
    LinkFixture f("link-building-first-fail", 6997);
    f.openEditor("Cottage");
    f.script.boxes = 3;
    f.script.modeAfterBoxes = "no_result";
    const EngineLinkReport report = runEngineLink(f.request);
    CHECK(report.status.code == ErrorCode::EngineFailed);
    CHECK(report.status.message.find("plain boxes in place of its furniture") != std::string::npos);
    REQUIRE(report.timing);
    CHECK(report.timing->buildingMs > 0);
    CHECK(f.editor->commands() == 2);
    CHECK_FALSE(f.storedOptions().target);
}
