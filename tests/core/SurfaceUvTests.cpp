#include "CatalogSupport.h"
#include "MaterialCatalogSupport.h"
#include "PlanToolsFixtures.h"
#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/Build.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/CommandStack.h>
#include <plynth/core/PartSlots.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/Selection.h>
#include <plynth/core/SurfaceUvs.h>
#include <plynth/core/catalog/MaterialCatalog.h>
#include <plynth/core/catalog/MaterialInfo.h>
#include <plynth/core/commands/SelectionCommands.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;

namespace {

// A placement of a slot.
SurfaceUv placement(const std::string& slot, double u, double v, double rotation, std::optional<double> tile = std::nullopt)
{
    SurfaceUv uv;
    uv.slot = slot;
    uv.offsetU = u;
    uv.offsetV = v;
    uv.rotation = rotation;
    uv.tileSize = tile;
    return uv;
}

// The slots of the plan's placements in list order.
std::vector<std::string> slotsOf(const Plan& plan)
{
    std::vector<std::string> out;
    for (const SurfaceUv& uv : plan.surfaceUvs) out.push_back(uv.slot);
    return out;
}

// The surface_uvs entry of a build job for a slot, or null.
const Json* jobEntry(const Json& job, const std::string& slot)
{
    const Json& params = job.at("params");
    if (!params.contains("surface_uvs")) return nullptr;
    for (const Json& entry : params.at("surface_uvs")) {
        if (entry.at("slot") == slot) return &entry;
    }
    return nullptr;
}

// The materials entry of a build job for a library material, or null.
const Json* materialEntry(const Json& job, const std::string& id)
{
    for (const Json& entry : job.at("params").at("materials")) {
        if (entry.at("id") == id) return &entry;
    }
    return nullptr;
}

}

TEST_CASE("a surface placement is checked in plain sentences", "[core][surfaceuv]")
{
    CHECK(checkSurfaceUv(placement("Wall_w3_Left", 0.25, -0.5, 45.0, 0.8), "").ok());
    CHECK(checkSurfaceUv(placement("Roof_f2_00_01", -1000.0, 1000.0, -360.0), "").ok());

    const Status emptySlot = checkSurfaceUv(placement("", 0.0, 0.0, 0.0), "/surface_uvs/0");
    CHECK(emptySlot.code == ErrorCode::InvalidValue);
    CHECK(emptySlot.where == "/surface_uvs/0/slot");
    CHECK_FALSE(checkSurfaceUv(placement("Wall w3", 0.0, 0.0, 0.0), "").ok());
    CHECK_FALSE(checkSurfaceUv(placement(std::string(129, 'a'), 0.0, 0.0, 0.0), "").ok());

    const Status farOff = checkSurfaceUv(placement("Floor_r2", 1000.5, 0.0, 0.0), "/x");
    CHECK(farOff.where == "/x/offset");
    CHECK(checkSurfaceUv(placement("Floor_r2", 0.0, 0.0, 361.0), "/x").where == "/x/rotation");
    CHECK(checkSurfaceUv(placement("Floor_r2", 0.0, 0.0, 0.0, 0.005), "/x").where == "/x/tile_size");
    CHECK(checkSurfaceUv(placement("Floor_r2", 0.0, 0.0, 0.0, 101.0), "/x").where == "/x/tile_size");
    CHECK_FALSE(checkSurfaceUv(placement("Floor_r2", std::nan(""), 0.0, 0.0), "").ok());
}

TEST_CASE("the slot names of wall sides and room floors are the part slot names", "[core][surfaceuv]")
{
    CHECK(wallSideSlot("w3", WallSide::Left) == "Wall_w3_Left");
    CHECK(wallSideSlot("w-3", WallSide::Right) == "Wall_w_3_Right");
    CHECK(roomFloorSlot("r2") == "Floor_r2");
    CHECK(roomCeilingSlot("r2") == "Ceiling_r2");
}

TEST_CASE("placing a texture keeps the list sorted with each slot once and undoes in one step", "[core][surfaceuv]")
{
    Project p = roomProject();
    const Project before = p;
    CommandStack stack;
    requireOk(stack.push(std::make_unique<SetSurfaceUvCommand>("Wall_w12_Left", placement("ignored", 0.5, 0.0, 0.0)), p));
    requireOk(stack.push(std::make_unique<SetSurfaceUvCommand>("Floor_r1", placement("", 0.0, 0.0, 90.0)), p));
    requireOk(stack.push(std::make_unique<SetSurfaceUvCommand>("Wall_w11_Left", placement("", 0.0, 0.0, 0.0, 0.5)), p));
    CHECK(slotsOf(p.plan) == std::vector<std::string>{"Floor_r1", "Wall_w11_Left", "Wall_w12_Left"});
    CHECK(p.plan.surfaceUvs[2].slot == "Wall_w12_Left");
    CHECK(p.plan.surfaceUvs[2].offsetU == 0.5);
    requireOk(checkPlan(p.plan));

    requireOk(stack.push(std::make_unique<SetSurfaceUvCommand>("Floor_r1", placement("", 0.1, 0.2, 30.0)), p));
    CHECK(p.plan.surfaceUvs.size() == 3);
    CHECK(findSurfaceUv(p.plan, "Floor_r1")->rotation == 30.0);

    // A placement that changes nothing takes the slot off, like a reset.
    requireOk(stack.push(std::make_unique<SetSurfaceUvCommand>("Wall_w11_Left", placement("", 0.0, 0.0, 0.0)), p));
    CHECK(slotsOf(p.plan) == std::vector<std::string>{"Floor_r1", "Wall_w12_Left"});
    requireOk(stack.push(std::make_unique<SetSurfaceUvCommand>("Wall_w12_Left", std::nullopt), p));
    CHECK(slotsOf(p.plan) == std::vector<std::string>{"Floor_r1"});
    requireOk(stack.push(std::make_unique<SetSurfaceUvCommand>("Wall_w99_Left", std::nullopt), p));
    CHECK(slotsOf(p.plan) == std::vector<std::string>{"Floor_r1"});

    stack.undo(p);
    stack.undo(p);
    CHECK(slotsOf(p.plan) == std::vector<std::string>{"Floor_r1", "Wall_w12_Left"});
    while (stack.canUndo()) stack.undo(p);
    CHECK(p == before);
}

TEST_CASE("a placement the check refuses changes nothing", "[core][surfaceuv]")
{
    Project p = roomProject();
    const Project before = p;
    CommandStack stack;
    const Status refused = stack.push(std::make_unique<SetSurfaceUvCommand>("Floor_r1", placement("", 0.0, 0.0, 400.0)), p);
    CHECK(refused.code == ErrorCode::InvalidValue);
    CHECK_FALSE(stack.push(std::make_unique<SetSurfaceUvCommand>("bad slot", std::nullopt), p).ok());
    CHECK(p == before);
}

TEST_CASE("a plan with a slot placed twice is refused", "[core][surfaceuv][plan]")
{
    Project p = roomProject();
    p.plan.surfaceUvs = {placement("Floor_r1", 0.1, 0.0, 0.0), placement("Floor_r1", 0.2, 0.0, 0.0)};
    const Status s = checkPlan(p.plan);
    CHECK(s.code == ErrorCode::InvalidValue);
    CHECK(s.where == "/surface_uvs/1/slot");
}

TEST_CASE("placements survive plan.json and a plan without them writes no key", "[core][surfaceuv][json]")
{
    Project p = roomProject();
    const std::string plain = planToJson(p.plan).dump();
    CHECK(plain.find("surface_uvs") == std::string::npos);
    p.plan.surfaceUvs = {placement("Floor_r1", 0.25, -0.5, 45.0), placement("Wall_w11_Left", 0.0, 0.0, 0.0, 0.6)};
    const Json json = planToJson(p.plan);
    CHECK(json["surface_uvs"][0]["offset"] == Json::array({0.25, -0.5}));
    CHECK(json["surface_uvs"][1]["tile_size"] == 0.6);
    const std::string problem = schemaProblem("plan.schema.json", nlohmann::json::parse(json.dump()));
    INFO(problem);
    CHECK(problem.empty());
}

TEST_CASE("the build job says which faces each placement takes", "[core][surfaceuv][build][json]")
{
    Project p = roomProject();
    p.plan.surfaceUvs = {placement("Floor_r1", 0.25, -0.5, 45.0), placement("Unbuilt_Thing", 0.1, 0.0, 0.0),
                         placement("Wall_w11_Left", 0.0, 0.0, 90.0, 0.5), placement("WallTop_f1", 0.0, 0.0, 10.0)};
    TempDir tmp("surfaceuv-job");
    const BuildPlan plan = makeBuildPlan(p, {});
    const Json job = makeBuildJob(p, plan, BuildSettings{}, tmp.path(), "build-1a2b3c4d", tmp.path() / "result.json");

    const Json* floor = jobEntry(job, "Floor_r1");
    REQUIRE(floor);
    CHECK(floor->at("object") == "f1_r1_Floor");
    CHECK(floor->at("match") == Json::object());
    CHECK(floor->at("offset") == Json::array({0.25, -0.5}));
    CHECK(floor->at("rotation") == 45.0);

    const Json* wall = jobEntry(job, "Wall_w11_Left");
    REQUIRE(wall);
    CHECK(wall->at("object") == "f1_Walls");
    CHECK(wall->at("match").at("wall") == "w11");
    CHECK(wall->at("match").at("side") == "left");
    CHECK(wall->at("tile_size") == 0.5);

    const Json* top = jobEntry(job, "WallTop_f1");
    REQUIRE(top);
    CHECK(top->at("match").at("top") == true);

    const Json* unknown = jobEntry(job, "Unbuilt_Thing");
    REQUIRE(unknown);
    CHECK_FALSE(unknown->contains("object"));
    CHECK_FALSE(unknown->contains("match"));

    const std::string problem = schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
    INFO(problem);
    CHECK(problem.empty());
}

TEST_CASE("slots that need the last build's material slots are found from build/materials.json", "[core][surfaceuv][build]")
{
    Project p = roomProject();
    TempDir tmp("surfaceuv-last-build");
    const std::vector<PartSlot> first = buildPartSlots(p.plan, tmp.path());
    CHECK(std::none_of(first.begin(), first.end(), [](const PartSlot& s) { return s.name == "SlabEdge_f1"; }));

    writeBytes(tmp.path() / "build" / "materials.json", R"({"format": "plynth-build-materials", "version": 1,
        "materials": [{"name": "Exterior_Wall", "material": null, "surface": "Wall_Outside", "maps": {"base_color": "a.png",
                       "normal": "b.png", "roughness": "c.png", "metallic": "d.png", "opacity": null, "occlusion": null},
                       "alpha_mode": "opaque"}],
        "objects": [{"name": "f1_Slab", "slots": ["Exterior_Wall"]}]})");
    const std::vector<PartSlot> slots = buildPartSlots(p.plan, tmp.path());
    const auto edge = std::find_if(slots.begin(), slots.end(), [](const PartSlot& s) { return s.name == "SlabEdge_f1"; });
    REQUIRE(edge != slots.end());
    CHECK(edge->object == "f1_Slab");
    CHECK(edge->match.slot == "Exterior_Wall");
    CHECK(std::any_of(slots.begin(), slots.end(), [](const PartSlot& s) { return s.name == "Wall_w12_Right"; }));
    CHECK(std::any_of(slots.begin(), slots.end(), [](const PartSlot& s) { return s.name == "Ceiling_r1"; }));
}

TEST_CASE("select set places textures on the surfaces of walls and rooms in one undo step", "[core][surfaceuv][selection]")
{
    Project p = roomProject();
    const Project before = p;
    CommandStack stack;

    PartChange change;
    change.uvOffset = std::array<double, 2>{0.3, 0.0};
    change.uvRotation = 90.0;
    requireOk(checkPartChange(SelectKind::Wall, change));
    requireOk(stack.push(std::make_unique<BulkChangeCommand>(SelectKind::Wall, std::vector<PartRef>{{"w11", "f1"}, {"w12", "f1"}}, change), p));
    CHECK(slotsOf(p.plan) == std::vector<std::string>{"Wall_w11_Left", "Wall_w11_Right", "Wall_w12_Left", "Wall_w12_Right"});
    CHECK(findSurfaceUv(p.plan, "Wall_w12_Right")->rotation == 90.0);

    // Fields left out keep each surface's own values.
    PartChange tile;
    tile.uvTileSize = 0.5;
    tile.uvSurface = "left";
    requireOk(stack.push(std::make_unique<BulkChangeCommand>(SelectKind::Wall, std::vector<PartRef>{{"w11", "f1"}}, tile), p));
    CHECK(findSurfaceUv(p.plan, "Wall_w11_Left")->tileSize == 0.5);
    CHECK(findSurfaceUv(p.plan, "Wall_w11_Left")->offsetU == 0.3);
    CHECK_FALSE(findSurfaceUv(p.plan, "Wall_w11_Right")->tileSize);

    PartChange room;
    room.uvRotation = 45.0;
    room.uvSurface = "floor";
    requireOk(stack.push(std::make_unique<BulkChangeCommand>(SelectKind::Room, std::vector<PartRef>{{"r1", "f1"}}, room), p));
    CHECK(findSurfaceUv(p.plan, "Floor_r1")->rotation == 45.0);
    CHECK_FALSE(findSurfaceUv(p.plan, "Ceiling_r1"));

    PartChange reset;
    reset.uvReset = true;
    requireOk(stack.push(std::make_unique<BulkChangeCommand>(SelectKind::Wall, std::vector<PartRef>{{"w11", "f1"}, {"w12", "f1"}}, reset), p));
    CHECK(slotsOf(p.plan) == std::vector<std::string>{"Floor_r1"});

    while (stack.canUndo()) stack.undo(p);
    CHECK(p == before);
}

TEST_CASE("select set refuses texture changes that do not fit the kind", "[core][surfaceuv][selection]")
{
    PartChange change;
    change.uvRotation = 10.0;
    CHECK_FALSE(checkPartChange(SelectKind::Opening, change).ok());
    CHECK_FALSE(checkPartChange(SelectKind::Item, change).ok());
    change.uvSurface = "floor";
    CHECK_FALSE(checkPartChange(SelectKind::Wall, change).ok());
    CHECK(checkPartChange(SelectKind::Room, change).ok());
    change.uvReset = true;
    CHECK_FALSE(checkPartChange(SelectKind::Room, change).ok());

    PartChange farOff;
    farOff.uvOffset = std::array<double, 2>{2000.0, 0.0};
    CHECK_FALSE(checkPartChange(SelectKind::Wall, farOff).ok());
    PartChange tiny;
    tiny.uvTileSize = 0.001;
    CHECK_FALSE(checkPartChange(SelectKind::Wall, tiny).ok());
    PartChange back;
    back.uvTileSize = 0.0;
    CHECK(checkPartChange(SelectKind::Wall, back).ok());
    PartChange onlySurface;
    onlySurface.uvSurface = "left";
    CHECK_FALSE(checkPartChange(SelectKind::Wall, onlySurface).ok());
}

TEST_CASE("a material's texture placement is kept in info.json only when set", "[core][surfaceuv][materials]")
{
    MaterialTestLibrary lib("surfaceuv-material");
    lib.add("oak_planks", "Oak planks");
    const std::filesystem::path info = lib.folder("oak_planks") / "info.json";
    const std::string plain = readTextFile(info);
    CHECK(plain.find("uv_offset") == std::string::npos);

    const MaterialState stateBefore = lib.catalog->material("oak_planks")->state;
    MaterialEdit edit;
    edit.uvOffset = std::array<double, 2>{0.25, -0.5};
    edit.uvRotation = 30.0;
    requireOk(lib.catalog->editMaterial("oak_planks", edit));
    const MaterialInfoRead read = lib.catalog->info("oak_planks");
    requireOk(read.status);
    REQUIRE(read.info.uvOffset);
    CHECK((*read.info.uvOffset)[1] == -0.5);
    CHECK(read.info.uvRotation == 30.0);
    CHECK(lib.catalog->material("oak_planks")->state == stateBefore);
    const std::string problem = schemaProblemForText("material-info.schema.json", readTextFile(info));
    INFO(problem);
    CHECK(problem.empty());

    const BuildMaterialSource source = buildMaterialSourceFor(*lib.catalog);
    const std::optional<BuildMaterialState> state = source("oak_planks");
    REQUIRE(state);
    CHECK(state->material.uvOffset == std::array<double, 2>{0.25, -0.5});
    CHECK(state->material.uvRotation == 30.0);

    MaterialEdit clear;
    clear.uvOffset = std::array<double, 2>{0.0, 0.0};
    clear.uvRotation = 0.0;
    requireOk(lib.catalog->editMaterial("oak_planks", clear));
    CHECK(readTextFile(info).find("uv_") == std::string::npos);

    MaterialEdit bad;
    bad.uvRotation = 720.0;
    CHECK(lib.catalog->editMaterial("oak_planks", bad).code == ErrorCode::InvalidValue);
}

TEST_CASE("an offset is read from text such as 0.25,-0.5", "[core][surfaceuv][materials]")
{
    std::array<double, 2> offset{};
    requireOk(parseUvOffset("0.25,-0.5", offset));
    CHECK(offset == std::array<double, 2>{0.25, -0.5});
    requireOk(parseUvOffset(" 1 , 2 ", offset));
    CHECK(offset == std::array<double, 2>{1.0, 2.0});
    CHECK_FALSE(parseUvOffset("0.25", offset).ok());
    CHECK_FALSE(parseUvOffset("a,b", offset).ok());
    CHECK_FALSE(parseUvOffset("5000,0", offset).ok());
}

TEST_CASE("a library material's placement goes into the build job only when it has one", "[core][surfaceuv][build][json]")
{
    Project p = roomProject();
    p.plan.floors[0].rooms[0].floorMaterial = "oak_planks";
    const BuildMaterialSource plainSource = [](std::string_view id) -> std::optional<BuildMaterialState> {
        BuildMaterialState state;
        state.material.id = std::string(id);
        state.material.baseColor = "D:/L/base_color.png";
        state.material.normal = "D:/L/normal.png";
        state.material.roughness = "D:/L/roughness.png";
        state.material.metallic = "D:/L/metallic.png";
        return state;
    };
    TempDir tmp("surfaceuv-material-job");
    const Json plainJob = makeBuildJob(p, makeBuildPlan(p, {}, plainSource), BuildSettings{}, tmp.path(), "build-1a2b3c4d",
                                       tmp.path() / "result.json");
    const Json* oak = materialEntry(plainJob, "oak_planks");
    REQUIRE(oak);
    CHECK_FALSE(oak->contains("uv_offset"));
    CHECK_FALSE(oak->contains("uv_rotation"));

    const BuildMaterialSource placedSource = [&](std::string_view id) {
        std::optional<BuildMaterialState> state = plainSource(id);
        state->material.uvOffset = std::array<double, 2>{0.5, 0.0};
        state->material.uvRotation = 90.0;
        return state;
    };
    const Json placedJob = makeBuildJob(p, makeBuildPlan(p, {}, placedSource), BuildSettings{}, tmp.path(), "build-1a2b3c4d",
                                        tmp.path() / "result.json");
    const Json* material = materialEntry(placedJob, "oak_planks");
    REQUIRE(material);
    CHECK(material->at("uv_offset") == Json::array({0.5, 0.0}));
    CHECK(material->at("uv_rotation") == 90.0);
    const std::string problem = schemaProblem("blender-job.schema.json", nlohmann::json::parse(placedJob.dump()));
    INFO(problem);
    CHECK(problem.empty());
}
