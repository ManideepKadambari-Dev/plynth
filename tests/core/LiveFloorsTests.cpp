#include "MaterialCatalogSupport.h"
#include "MaterialFixtures.h"

#include "../../core/src/SlotNames.h"
#include "../../core/src/links/LinkShaping.h"
#include "../../core/src/links/LivePaint.h"
#include "../../core/src/native/NativeLiveFloors.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/Library.h>
#include <plynth/core/LiveLink.h>
#include <plynth/core/MaterialSlots.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/UnrealLink.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>

using namespace plynth;
using namespace plynth::test;

namespace {

// Two bedrooms side by side, so both show their walls in one slot.
Project twoBedrooms()
{
    Project project = splitRoomProject();
    for (Room& room : project.plan.floors[0].rooms) {
        room.type = "bedroom";
        room.wallMaterial = "white";
    }
    return project;
}

// The build plan of a project, where every material exists.
BuildPlan planOf(const Project& project)
{
    return makeBuildPlan(project, BuildAssetSource{}, [](std::string_view id) {
        BuildMaterialState state;
        state.material.id = std::string(id);
        return std::optional<BuildMaterialState>(std::move(state));
    });
}

// Says whether a plan has a slot of a name.
bool hasSlot(const BuildPlan& plan, const std::string& name)
{
    return std::any_of(plan.materialSlots.begin(), plan.materialSlots.end(), [&](const BuildSlot& slot) { return slot.name == name; });
}

// What a full send of a project would have kept, with the whole building made the way a live change makes its floors.
LiveBase sentBase(const Project& project, const std::filesystem::path& folder, const LibraryPaths& library)
{
    const EngineLink* link = findEngineLink(kUnrealLinkId);
    REQUIRE(link);
    const livefloors::WholeNames names = livefloors::wholeNames(project, library);
    livefloors::FloorsRequest request;
    request.send.projectFolder = folder;
    request.send.project = project;
    request.send.library = library;
    applyLinkOptions(request.send, *link, EngineLinkOptions{}, SharedExportOptions{});
    request.names = &names;
    request.work = folder / "whole";
    const livefloors::FloorsMade made = livefloors::makeFloors(request, {});
    INFO(made.status.message);
    REQUIRE(made.status.ok());
    const ExportAssembly assembly = nativeSceneToAssembly(made.scene, {});

    LiveBase base;
    base.jobId = "link-floors";
    base.contentPath = "/Game/Plynth/House";
    base.plan = project.plan;
    base.settings = settingsToJson(project.settings).dump();
    base.paint.slotList = liveSlots(project);
    base.meshes = assembly.meshes;
    for (const AssemblyComponent& c : assembly.components) {
        if (c.kind != AssemblyComponentKind::Light) base.components.push_back(c);
    }
    for (const AssemblyMaterial& m : assembly.materials) base.materials.insert(m.key);
    return base;
}

// The whole difference between a project and what was sent, as a live run works it out.
LiveChange changeOf(const LiveBase& base, const std::filesystem::path& folder, const Project& project, const std::optional<LibraryPaths>& library)
{
    LiveChange change = liveChange(base, project.plan);
    livePaint(base, project, change);
    liveFloors(base, folder, kUnrealLinkId, project, library, change);
    return change;
}

}

TEST_CASE("Painting one room of a shared slot leaves the name of the other room's slot", "[live][floors]")
{
    Project project = twoBedrooms();
    SlotNames names;
    {
        const SlotNameScope note(&names);
        CHECK(hasSlot(planOf(project), "Bedroom_Wall"));
    }
    REQUIRE(names.count("Bedroom_Wall"));
    CHECK(names["Bedroom_Wall"]["white"] == "Bedroom_Wall");

    project.plan.floors[0].rooms[0].wallMaterial = "brick";
    CHECK_FALSE(hasSlot(planOf(project), "Bedroom_Wall"));
    {
        const SlotNameScope known(names);
        const BuildPlan plan = planOf(project);
        CHECK(hasSlot(plan, "Bedroom_Wall"));
        CHECK(hasSlot(plan, slotNameWithMaterial("Bedroom_Wall", "brick")));
    }
    CHECK(SlotNameScope::known() == nullptr);
    CHECK_FALSE(hasSlot(planOf(project), "Bedroom_Wall"));
}

TEST_CASE("A part of the building keeps the slot names of the whole", "[live][floors]")
{
    Project project = twoBedrooms();
    project.plan.floors[0].rooms[1].wallMaterial = "brick";
    SlotNames names;
    {
        const SlotNameScope note(&names);
        planOf(project);
    }
    const std::string white = slotNameWithMaterial("Bedroom_Wall", "white");
    CHECK(names["Bedroom_Wall"]["white"] == white);

    project.plan.floors[0].rooms[1].type = "bath";
    CHECK(hasSlot(planOf(project), "Bedroom_Wall"));
    const SlotNameScope known(names);
    const BuildPlan plan = planOf(project);
    CHECK(hasSlot(plan, white));
    // A slot the building did not have keeps its plain name.
    CHECK(hasSlot(plan, "Bath_Wall"));
}

TEST_CASE("The names noted from a plan give the same plan again, for a door with glass of its own too", "[live][floors]")
{
    Project project = twoBedrooms();
    Opening& door = project.plan.floors[0].openings.front();
    door.fill = "sliding_door";
    door.width = 1.8;
    SlotNames names;
    BuildPlan whole;
    {
        const SlotNameScope note(&names);
        whole = planOf(project);
    }
    const SlotNameScope known(names);
    CHECK(planOf(project) == whole);
}

TEST_CASE("A changed wall shows live in the meshes that were sent", "[live][floors]")
{
    TempDir dir("livefloors");
    const LibraryPaths library = libraryPaths(dir.path() / "library");
    const Project project = twoBedrooms();
    const LiveBase base = sentBase(project, dir.path(), library);
    REQUIRE_FALSE(base.components.empty());

    LiveChange change = changeOf(base, dir.path(), project, library);
    CHECK(change.empty());
    CHECK(change.waits.empty());

    Project changed = project;
    changed.plan.floors[0].walls[0].thickness += 0.05;
    change = changeOf(base, dir.path(), changed, library);
    CHECK(change.waits == "");
    CHECK(change.needsBuild);
    CHECK(change.onlyFar);
    REQUIRE_FALSE(change.floors.swaps.empty());
    REQUIRE_FALSE(change.floors.meshes.empty());
    CHECK(std::filesystem::is_regular_file(change.floors.bundle));
    for (const LiveSwap& swap : change.floors.swaps) {
        CHECK(std::any_of(base.meshes.begin(), base.meshes.end(), [&](const AssemblyMesh& m) { return m.asset == swap.mesh; }));
    }
    const auto json = nlohmann::json::parse(liveChangeJson(change));
    CHECK(json["floors"]["swaps"].size() == change.floors.swaps.size());
    CHECK(json["floors"]["meshes"][0]["slot_names"].size() == change.floors.meshes[0].slotNames.size());

    // Undone, nothing is left of it.
    change = changeOf(base, dir.path(), project, library);
    CHECK(change.empty());
    CHECK_FALSE(change.needsBuild);
}

TEST_CASE("What floors made alone cannot show waits with a reason", "[live][floors]")
{
    TempDir dir("livefloorswait");
    const Project project = twoBedrooms();
    LiveBase base;
    base.jobId = "link-wait";
    base.contentPath = "/Game/Plynth/House";
    base.plan = project.plan;
    base.settings = settingsToJson(project.settings).dump();

    Project changed = project;
    changed.plan.floors[0].walls[0].thickness += 0.05;
    LiveChange change = changeOf(base, dir.path(), changed, std::nullopt);
    CHECK(change.needsBuild);
    CHECK(change.floors.empty());
    CHECK(change.waits.find("library") != std::string::npos);

    changed = project;
    changed.plan.floors[0].ceilingHeight += 0.2;
    change = changeOf(base, dir.path(), changed, std::nullopt);
    CHECK(change.waits.find("heights") != std::string::npos);
    CHECK_FALSE(nlohmann::json::parse(liveChangeJson(change)).contains("floors"));
}

TEST_CASE("Paint that already shows is taken out of the rest of a change", "[live][floors]")
{
    const Project project = twoBedrooms();
    LiveBase base;
    base.plan = project.plan;
    base.settings = settingsToJson(project.settings).dump();
    base.paint.slotList = liveSlots(project);
    Project changed = project;
    for (Room& room : changed.plan.floors[0].rooms) room.wallMaterial = "brick";
    changed.plan.floors[0].walls[0].thickness += 0.05;
    LiveChange change;
    change.paint.push_back({"Bedroom_Wall", "brick", "{}", {}, {}});
    const std::optional<Project> rest = withoutShownPaint(base, project, changed, change);
    REQUIRE(rest);
    CHECK(rest->plan.floors[0].rooms == project.plan.floors[0].rooms);
    CHECK(rest->plan.floors[0].walls[0].thickness == changed.plan.floors[0].walls[0].thickness);
}
