#include "FakeBlender.h"
#include "FakeUnrealEditor.h"
#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/EngineLink.h>
#include <plynth/core/ExportGroups.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/UnrealLink.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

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




