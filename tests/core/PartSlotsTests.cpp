#include "FakeBlender.h"
#include "RoofShapeChecks.h"
#include "RoomFixtures.h"
#include "SchemaSupport.h"
#include "SquareFixtures.h"
#include "TestSupport.h"

#include <plynth/core/Export.h>
#include <plynth/core/ExportJob.h>
#include <plynth/core/PartSlots.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/Roofs.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;
namespace fs = std::filesystem;

namespace {

// A built material of a slot: material is the catalog id, empty for the neutral look.
BuiltMaterial slotMaterial(const std::string& name, const std::string& material = "")
{
    BuiltMaterial m;
    m.name = name;
    m.material = material;
    return m;
}

// A built object with its slots.
BuiltObjectSlots builtObject(const std::string& name, const std::vector<std::string>& slots)
{
    return BuiltObjectSlots{name, slots};
}

// The two room house of RoomFixtures.h with a kitchen on the left and a living room on the right.
Plan twoRoomPlan()
{
    Project project = splitHouseProject();
    Floor& floor = project.plan.floors[0];
    Room kitchen;
    kitchen.id = "r1";
    kitchen.type = "kitchen";
    kitchen.walls = {"w1", "w7", "w5", "w6"};
    Room living;
    living.id = "r2";
    living.type = "living";
    living.walls = {"w2", "w3", "w4", "w7"};
    floor.rooms = {kitchen, living};
    floor.openings.push_back(doorOn("w7", 2.0));
    floor.openings.back().id = "o1";
    Opening window = doorOn("w1", 1.5);
    window.id = "o2";
    window.type = OpeningType::Window;
    floor.openings.push_back(window);
    return project.plan;
}

// The materials of the two room house.
std::vector<BuiltMaterial> twoRoomMaterials()
{
    return {slotMaterial("Kitchen_Wall"),  slotMaterial("Living_Wall"),    slotMaterial("Exterior_Wall"), slotMaterial("Wall_Top"),
            slotMaterial("Kitchen_Floor"), slotMaterial("Living_Floor"),   slotMaterial("Kitchen_Ceiling"), slotMaterial("Door"),
            slotMaterial("Frame"),         slotMaterial("Handle"),         slotMaterial("Glass"),         slotMaterial("Soffit"),
            slotMaterial("Trim"),          slotMaterial("Deck")};
}

// The built objects of the two room house.
std::vector<BuiltObjectSlots> twoRoomObjects()
{
    return {builtObject("f1_Walls", {"Kitchen_Wall", "Living_Wall", "Exterior_Wall", "Wall_Top"}),
            builtObject("f1_Thresholds", {"Kitchen_Floor"}),
            builtObject("f1_r1_Floor", {"Kitchen_Floor"}),
            builtObject("f1_r2_Floor", {"Living_Floor"}),
            builtObject("f1_r1_Ceiling", {"Kitchen_Ceiling"}),
            builtObject("f1_o1_Door", {"Door", "Frame", "Handle"}),
            builtObject("f1_o2_Window", {"Frame", "Glass"}),
            builtObject("f1_Slab", {"Exterior_Wall", "Soffit"}),
            builtObject("f1_Skirting", {"Trim"}),
            builtObject("f1_dk1_Deck", {"Deck"})};
}

// The names of a list of part slots.
std::vector<std::string> namesOf(const std::vector<PartSlot>& slots)
{
    std::vector<std::string> out;
    for (const PartSlot& s : slots) out.push_back(s.name);
    return out;
}

// The part slot with this name, or null.
const PartSlot* named(const std::vector<PartSlot>& slots, const std::string& name)
{
    const auto it = std::find_if(slots.begin(), slots.end(), [&](const PartSlot& s) { return s.name == name; });
    return it == slots.end() ? nullptr : &*it;
}

// Checks a job against the job schema.
std::string jobProblem(const Json& job)
{
    return plynth::test::schemaProblem("blender-job.schema.json", nlohmann::json::parse(job.dump()));
}

// Checks a result against the result schema.
std::string resultProblem(const Json& result)
{
    return plynth::test::schemaProblem("blender-result.schema.json", nlohmann::json::parse(result.dump()));
}

// Checks a report file against the report schema.
std::string reportProblem(const fs::path& file)
{
    return plynth::test::schemaProblem("export-report.schema.json", nlohmann::json::parse(plynth::test::readTextFile(file)));
}

}

TEST_CASE("part kind names round trip", "[core][export][partslots]") {
    for (const PartKind kind : {PartKind::WallFace, PartKind::WallTop, PartKind::Threshold, PartKind::Fill, PartKind::RoomFloor,
                                PartKind::RoomCeiling, PartKind::Slab, PartKind::Stair, PartKind::Railing, PartKind::Roof,
                                PartKind::Trim, PartKind::BuildPart}) {
        REQUIRE(partKindFromName(partKindName(kind)) == kind);
    }
    REQUIRE(partKindName(PartKind::WallFace) == "wall_face");
    REQUIRE(partKindName(PartKind::BuildPart) == "build_part");
    REQUIRE_FALSE(partKindFromName("Wall_Face"));
    REQUIRE_FALSE(partKindFromName(""));
}

TEST_CASE("a two room plan gets a slot for every wall side, top, floor, ceiling, threshold and door part", "[core][export][partslots]") {
    const std::vector<PartSlot> slots = partSlots(twoRoomPlan(), twoRoomMaterials(), twoRoomObjects());
    const std::vector<std::string> names = namesOf(slots);
    const std::set<std::string> have(names.begin(), names.end());
    REQUIRE(have.size() == names.size());

    for (int i = 1; i <= 7; ++i) {
        REQUIRE(have.count("Wall_w" + std::to_string(i) + "_Left") == 1);
        REQUIRE(have.count("Wall_w" + std::to_string(i) + "_Right") == 1);
    }
    REQUIRE(have.count("WallTop_f1") == 1);
    REQUIRE(have.count("Threshold_o1") == 1);
    REQUIRE(have.count("Threshold_o2") == 1);
    REQUIRE(have.count("Threshold_f1") == 1);
    REQUIRE(have.count("Floor_r1") == 1);
    REQUIRE(have.count("Floor_r2") == 1);
    REQUIRE(have.count("Ceiling_r1") == 1);
    REQUIRE(have.count("Ceiling_r2") == 0);
    REQUIRE(have.count("Door_o1") == 1);
    REQUIRE(have.count("Frame_o1") == 1);
    REQUIRE(have.count("Handle_o1") == 1);
    REQUIRE(have.count("Frame_o2") == 1);
    REQUIRE(have.count("Glass_o2") == 1);
    REQUIRE(have.count("SlabEdge_f1") == 1);
    REQUIRE(have.count("SlabSoffit_f1") == 1);
    REQUIRE(have.count("StairWell_f1") == 0);
    REQUIRE(have.count("Skirting_f1") == 1);
    REQUIRE(have.count("Deck_f1_dk1_Deck") == 1);
    REQUIRE(slots.size() == 14 + 1 + 3 + 3 + 5 + 2 + 1 + 1);
}

TEST_CASE("a part slot says what it matches, which object it is in and what it is", "[core][export][partslots]") {
    const std::vector<PartSlot> slots = partSlots(twoRoomPlan(), twoRoomMaterials(), twoRoomObjects());

    const PartSlot* left = named(slots, "Wall_w3_Left");
    REQUIRE(left);
    REQUIRE(left->kind == PartKind::WallFace);
    REQUIRE(left->object == "f1_Walls");
    REQUIRE(left->match.wall == "w3");
    REQUIRE(left->match.side == WallSide::Left);
    REQUIRE(left->floor == "f1");
    REQUIRE(left->planId == "w3");
    REQUIRE_FALSE(left->label.empty());
    REQUIRE(named(slots, "Wall_w3_Right")->match.side == WallSide::Right);

    const PartSlot* top = named(slots, "WallTop_f1");
    REQUIRE(top);
    REQUIRE(top->kind == PartKind::WallTop);
    REQUIRE(top->match.top);
    REQUIRE(top->match.wall.empty());

    const PartSlot* threshold = named(slots, "Threshold_o1");
    REQUIRE(threshold->kind == PartKind::Threshold);
    REQUIRE(threshold->match.opening == "o1");
    REQUIRE(threshold->object == "f1_Thresholds");
    REQUIRE(named(slots, "Threshold_f1")->match == PartMatch{});

    const PartSlot* frame = named(slots, "Frame_o2");
    REQUIRE(frame->kind == PartKind::Fill);
    REQUIRE(frame->object == "f1_o2_Window");
    REQUIRE(frame->match.slot == "Frame");
    REQUIRE(frame->planId == "o2");

    const PartSlot* floorSlot = named(slots, "Floor_r2");
    REQUIRE(floorSlot->kind == PartKind::RoomFloor);
    REQUIRE(floorSlot->object == "f1_r2_Floor");
    REQUIRE(floorSlot->match == PartMatch{});
    REQUIRE(named(slots, "Ceiling_r1")->kind == PartKind::RoomCeiling);

    const PartSlot* edge = named(slots, "SlabEdge_f1");
    REQUIRE(edge->kind == PartKind::Slab);
    REQUIRE(edge->match.slot == "Exterior_Wall");
    REQUIRE(named(slots, "SlabSoffit_f1")->match.slot == "Soffit");

    REQUIRE(named(slots, "Skirting_f1")->kind == PartKind::Trim);
    REQUIRE(named(slots, "Deck_f1_dk1_Deck")->kind == PartKind::BuildPart);
    REQUIRE(named(slots, "Deck_f1_dk1_Deck")->match.slot == "Deck");
}

TEST_CASE("the wall side labels say which rooms the side faces", "[core][export][partslots]") {
    const std::vector<PartSlot> slots = partSlots(twoRoomPlan(), twoRoomMaterials(), twoRoomObjects());
    const std::string a = named(slots, "Wall_w7_Left")->label;
    const std::string b = named(slots, "Wall_w7_Right")->label;
    REQUIRE(a != b);
    const std::string both = a + " | " + b;
    REQUIRE(both.find("Kitchen r1") != std::string::npos);
    REQUIRE(both.find("Living r2") != std::string::npos);
    REQUIRE(a.rfind("Wall w7, ", 0) == 0);
    // The outside of the kitchen's top wall looks into no room.
    const std::string outside = named(slots, "Wall_w1_Left")->label + named(slots, "Wall_w1_Right")->label;
    REQUIRE(outside.find("facing outside") != std::string::npos);
}

TEST_CASE("slots are listed in object order and then name order", "[core][export][partslots]") {
    const std::vector<PartSlot> slots = partSlots(twoRoomPlan(), twoRoomMaterials(), twoRoomObjects());
    REQUIRE(slots.front().object == "f1_Walls");
    std::vector<std::string> objects;
    for (const PartSlot& s : slots) {
        if (objects.empty() || objects.back() != s.object) objects.push_back(s.object);
    }
    const std::vector<BuiltObjectSlots> built = twoRoomObjects();
    std::size_t at = 0;
    for (const std::string& object : objects) {
        const auto it = std::find_if(built.begin() + static_cast<std::ptrdiff_t>(at), built.end(),
                                     [&](const BuiltObjectSlots& b) { return b.object == object; });
        REQUIRE(it != built.end());
        at = static_cast<std::size_t>(it - built.begin());
    }
    std::vector<std::string> walls;
    for (const PartSlot& s : slots) {
        if (s.object == "f1_Walls") walls.push_back(s.name);
    }
    REQUIRE(std::is_sorted(walls.begin(), walls.end()));
    REQUIRE(partSlots(twoRoomPlan(), twoRoomMaterials(), twoRoomObjects()) == slots);
}

TEST_CASE("names stay the same after a material change and after adding an unrelated wall", "[core][export][partslots]") {
    const Plan plan = twoRoomPlan();
    const std::vector<PartSlot> before = partSlots(plan, twoRoomMaterials(), twoRoomObjects());

    // Two rooms now show different wall materials, so the build added the material to the shared slot names.
    std::vector<BuiltMaterial> materials = twoRoomMaterials();
    materials[1] = slotMaterial("Living_Wall_OakPlanks", "oak_planks");
    materials[0] = slotMaterial("Kitchen_Wall_Plaster", "plaster");
    materials[4] = slotMaterial("Kitchen_Floor_GreyTile", "grey_tile");
    std::vector<BuiltObjectSlots> objects = twoRoomObjects();
    objects[0] = builtObject("f1_Walls", {"Kitchen_Wall_Plaster", "Living_Wall_OakPlanks", "Exterior_Wall", "Wall_Top"});
    objects[1] = builtObject("f1_Thresholds", {"Kitchen_Floor_GreyTile"});
    const std::vector<PartSlot> changed = partSlots(plan, materials, objects);
    REQUIRE(namesOf(changed) == namesOf(before));
    REQUIRE(named(changed, "Wall_w1_Right")->match == named(before, "Wall_w1_Right")->match);

    // A fill slot with its material added keeps its name.
    materials.push_back(slotMaterial("Frame_WhitePaint", "white_paint"));
    objects[6] = builtObject("f1_o2_Window", {"Frame_WhitePaint", "Glass"});
    const std::vector<PartSlot> framed = partSlots(plan, materials, objects);
    REQUIRE(namesOf(framed) == namesOf(before));
    REQUIRE(named(framed, "Frame_o2")->match.slot == "Frame_WhitePaint");

    // An unrelated wall adds its own two slots and changes none of the others.
    Plan more = plan;
    addPoint(more.floors[0], "p9", 1.0, 1.0);
    addPoint(more.floors[0], "p10", 2.0, 1.0);
    addWall(more.floors[0], "w8", "p9", "p10", 0.2);
    const std::vector<PartSlot> extended = partSlots(more, twoRoomMaterials(), twoRoomObjects());
    REQUIRE(extended.size() == before.size() + 2);
    for (const PartSlot& s : before) {
        const PartSlot* same = named(extended, s.name);
        REQUIRE(same);
        REQUIRE(same->match == s.match);
        REQUIRE(same->object == s.object);
    }
    REQUIRE(named(extended, "Wall_w8_Left"));
    REQUIRE(named(extended, "Wall_w8_Right"));
}

TEST_CASE("a name another slot already has gets a number, ignoring case", "[core][export][partslots]") {
    Plan plan = twoRoomPlan();
    Floor& floor = plan.floors[0];
    floor.openings.clear();
    Opening a = doorOn("w7", 1.0);
    a.id = "oA";
    Opening b = doorOn("w7", 2.5);
    b.id = "oa";
    Opening c = doorOn("w1", 1.0);
    c.id = "o-1";
    Opening d = doorOn("w1", 2.5);
    d.id = "o_1";
    floor.openings = {a, b, c, d};
    const std::vector<PartSlot> slots = partSlots(plan, twoRoomMaterials(), twoRoomObjects());
    const std::vector<std::string> names = namesOf(slots);

    std::set<std::string> lower;
    for (std::string name : names) {
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        REQUIRE(lower.insert(name).second);
    }
    REQUIRE(named(slots, "Threshold_o_1"));
    REQUIRE(named(slots, "Threshold_o_1_2"));
    REQUIRE(named(slots, "Threshold_oA"));
    REQUIRE(named(slots, "Threshold_oa_2"));
    REQUIRE(named(slots, "Threshold_o_1")->match.opening != named(slots, "Threshold_o_1_2")->match.opening);
}

TEST_CASE("an id with other characters gets underscores in its slot names", "[core][export][partslots]") {
    Plan plan = twoRoomPlan();
    plan.floors[0].walls[0].id = "w-1";
    for (Room& room : plan.floors[0].rooms) {
        std::replace(room.walls.begin(), room.walls.end(), std::string("w1"), std::string("w-1"));
    }
    const std::vector<PartSlot> slots = partSlots(plan, twoRoomMaterials(), twoRoomObjects());
    const PartSlot* left = named(slots, "Wall_w_1_Left");
    REQUIRE(left);
    REQUIRE(left->match.wall == "w-1");
}

TEST_CASE("an object that is not built gets no slot and one that is not known is a build part", "[core][export][partslots]") {
    std::vector<BuiltObjectSlots> objects = {builtObject("f1_Walls", {"Exterior_Wall"}), builtObject("Foundation", {"Foundation"}),
                                             builtObject("Site_Ground", {"Ground"})};
    const std::vector<PartSlot> slots = partSlots(twoRoomPlan(), {slotMaterial("Exterior_Wall"), slotMaterial("Foundation"), slotMaterial("Ground")},
                                                  objects);
    REQUIRE(named(slots, "Floor_r1") == nullptr);
    REQUIRE(named(slots, "Threshold_o1") == nullptr);
    const PartSlot* foundation = named(slots, "Foundation_Foundation");
    REQUIRE(foundation);
    REQUIRE(foundation->kind == PartKind::BuildPart);
    REQUIRE(foundation->floor.empty());
    REQUIRE(named(slots, "Ground_Site_Ground"));
    REQUIRE(partSlots(twoRoomPlan(), {}, {}).empty());
}

TEST_CASE("items, generator items and anything with a furniture material keep their own slots", "[core][export][partslots]") {
    Plan plan = twoRoomPlan();
    Item column;
    column.id = "i1";
    column.asset = "";
    GeneratorUse use;
    use.name = "column";
    column.generator = use;
    plan.floors[0].items.push_back(column);

    BuiltMaterial fabric = slotMaterial("Fabric");
    fabric.asset = "sofa";
    std::vector<BuiltMaterial> materials = twoRoomMaterials();
    materials.push_back(fabric);
    materials.push_back(slotMaterial("Column_Material"));
    std::vector<BuiltObjectSlots> objects = twoRoomObjects();
    objects.push_back(builtObject("column_i1", {"Column_Material"}));
    objects.push_back(builtObject("sofa_i2", {"Fabric"}));
    const std::vector<PartSlot> slots = partSlots(plan, materials, objects);
    for (const PartSlot& s : slots) {
        REQUIRE(s.object != "column_i1");
    }
    REQUIRE(slots == partSlots(twoRoomPlan(), twoRoomMaterials(), twoRoomObjects()));
}

TEST_CASE("a stair built from an asset gets no Stair slot and the rest of the names stay", "[core][export][partslots]") {
    Plan plain = twoRoomPlan();
    Stair stair;
    stair.id = "s1";
    plain.floors[0].stairs.push_back(stair);
    Plan withAsset = plain;
    StairAsset asset;
    asset.id = "straight_stair";
    asset.size = ItemSize{1.0, 3.0, 2.8};
    asset.top = 2.8;
    withAsset.floors[0].stairs[0].asset = asset;

    std::vector<BuiltMaterial> materials = twoRoomMaterials();
    materials.push_back(slotMaterial("Stair_Wood"));
    materials.push_back(slotMaterial("Guard_Metal"));
    std::vector<BuiltObjectSlots> objects = twoRoomObjects();
    objects.push_back(builtObject("f1_s1_Stair", {"Stair_Wood"}));
    objects.push_back(builtObject("f1_s1_Guard", {"Guard_Metal"}));

    const std::vector<PartSlot> before = partSlots(plain, materials, objects);
    const std::vector<PartSlot> after = partSlots(withAsset, materials, objects);
    REQUIRE(named(before, "Stair_s1"));
    REQUIRE(named(after, "Stair_s1") == nullptr);
    REQUIRE(named(after, "Guard_s1"));
    for (const PartSlot& s : after) {
        REQUIRE(s.object != "f1_s1_Stair");
    }
    std::vector<PartSlot> expected;
    for (const PartSlot& s : before) {
        if (s.name != "Stair_s1") expected.push_back(s);
    }
    REQUIRE(after == expected);
}

TEST_CASE("a gable roof gets a slot for each covering plane and for its fascia", "[core][export][partslots]") {
    Plan plan = roofshape::rectanglePlan();
    plan.roof.type = "gable";
    const std::vector<RoofBuild> roofs = floorRoofs(plan, 0, floorElevations(plan)).roofs;
    REQUIRE(roofs.size() == 1);
    std::vector<int> covering;
    bool edge = false;
    bool underside = false;
    bool gable = false;
    for (std::size_t i = 0; i < roofs[0].faces.size(); ++i) {
        const RoofPart part = roofs[0].faces[i].part;
        if (part == RoofPart::Covering) covering.push_back(static_cast<int>(i));
        edge = edge || part == RoofPart::Edge;
        underside = underside || part == RoofPart::Underside;
        gable = gable || part == RoofPart::Gable;
    }
    REQUIRE(covering.size() == 2);
    REQUIRE(edge);

    const std::vector<BuiltMaterial> materials = {slotMaterial("Roof"), slotMaterial("Fascia"), slotMaterial("Soffit"),
                                                  slotMaterial("Exterior_Wall")};
    const std::vector<BuiltObjectSlots> objects = {builtObject("f1_Roof_00", {"Roof", "Fascia", "Soffit", "Exterior_Wall"})};
    const std::vector<PartSlot> slots = partSlots(plan, materials, objects);

    const PartSlot* first = named(slots, "Roof_f1_00_00");
    const PartSlot* second = named(slots, "Roof_f1_00_01");
    REQUIRE(first);
    REQUIRE(second);
    REQUIRE(first->kind == PartKind::Roof);
    REQUIRE(first->object == "f1_Roof_00");
    REQUIRE(first->match.roofFace == covering[0]);
    REQUIRE(second->match.roofFace == covering[1]);
    REQUIRE(named(slots, "Roof_f1_00_02") == nullptr);

    const PartSlot* fascia = named(slots, "Fascia_f1_00");
    REQUIRE(fascia);
    REQUIRE(fascia->match.slot == "Fascia");
    REQUIRE((named(slots, "RoofSoffit_f1_00") != nullptr) == underside);
    REQUIRE((named(slots, "Gable_f1_00") != nullptr) == gable);
    REQUIRE(named(slots, "Glazing_f1_00") == nullptr);

    // Roof faces without a face index fall back to the covering slot.
    const PartSlot* fallback = named(slots, "Roof_f1_00");
    REQUIRE(fallback);
    REQUIRE(fallback->match.slot == "Roof");
    REQUIRE_FALSE(fallback->match.roofFace);
}

TEST_CASE("a slot of a roof keeps its name when the build added a material to it", "[core][export][partslots]") {
    Plan plan = roofshape::rectanglePlan();
    plan.roof.type = "gable";
    const std::vector<BuiltMaterial> materials = {slotMaterial("Roof_ClayTiles", "clay_tiles"), slotMaterial("Fascia")};
    const std::vector<BuiltObjectSlots> objects = {builtObject("f1_Roof_00", {"Roof_ClayTiles", "Fascia"})};
    const std::vector<PartSlot> slots = partSlots(plan, materials, objects);
    REQUIRE(named(slots, "Roof_f1_00_01"));
    REQUIRE(named(slots, "Roof_f1_00")->match.slot == "Roof_ClayTiles");
    REQUIRE(named(slots, "Fascia_f1_00"));
}

TEST_CASE("partSlotsToJob writes the match fields that are set", "[core][export][partslots]") {
    const std::vector<PartSlot> slots = partSlots(twoRoomPlan(), twoRoomMaterials(), twoRoomObjects());
    const Json list = partSlotsToJob(slots);
    REQUIRE(list.is_array());
    REQUIRE(list.size() == slots.size());
    for (const Json& entry : list) {
        REQUIRE(entry.size() == 3);
        REQUIRE(entry.contains("name"));
        REQUIRE(entry.contains("object"));
        REQUIRE(entry["match"].is_object());
    }
    const auto find = [&](const std::string& name) {
        return *std::find_if(list.begin(), list.end(), [&](const Json& e) { return e["name"] == name; });
    };
    REQUIRE(find("Wall_w3_Left")["match"] == Json{{"wall", "w3"}, {"side", "left"}});
    REQUIRE(find("WallTop_f1")["match"] == Json{{"top", true}});
    REQUIRE(find("Floor_r1")["match"] == Json::object());
    REQUIRE(find("Threshold_o1")["match"] == Json{{"opening", "o1"}});
    REQUIRE(find("Frame_o2")["match"] == Json{{"slot", "Frame"}});
    REQUIRE(find("Frame_o2")["object"] == "f1_o2_Window");
    REQUIRE(partSlotsToJob({}) == Json::array());
}

TEST_CASE("the export job carries part_slots and validates", "[core][export][partslots][schema]") {
    TempDir tmp("partslots-job");
    Project project = squareProjectWithWalls();
    project.settings.name = "Flat";
    ExportGroup group;
    group.id = "building";
    group.file = "Flat.fbx";

    Plan plan = roofshape::rectanglePlan();
    plan.roof.type = "gable";
    std::vector<PartSlot> slots = partSlots(twoRoomPlan(), twoRoomMaterials(), twoRoomObjects());
    const std::vector<PartSlot> roofSlots = partSlots(plan, {slotMaterial("Roof"), slotMaterial("Fascia")},
                                                      {builtObject("f1_Roof_00", {"Roof", "Fascia"})});
    slots.insert(slots.end(), roofSlots.begin(), roofSlots.end());

    const Json job = makeExportJob(project, {group}, {}, ExportBuildState{}, ExportSettings{}, tmp.path(), tmp.path() / "s",
                                   "export-1a2b3c4d", tmp.path() / "result.json", nullptr, nullptr, &slots);
    INFO(jobProblem(job));
    REQUIRE(jobProblem(job).empty());
    REQUIRE(job["params"]["part_slots"] == partSlotsToJob(slots));
    REQUIRE(job["params"]["part_slots"].size() == slots.size());

    const Json none = makeExportJob(project, {group}, {}, ExportBuildState{}, ExportSettings{}, tmp.path(), tmp.path() / "s",
                                    "export-1a2b3c4d", tmp.path() / "result.json");
    REQUIRE_FALSE(none["params"].contains("part_slots"));
    const std::vector<PartSlot> empty;
    const Json emptyList = makeExportJob(project, {group}, {}, ExportBuildState{}, ExportSettings{}, tmp.path(), tmp.path() / "s",
                                         "export-1a2b3c4d", tmp.path() / "result.json", nullptr, nullptr, &empty);
    REQUIRE_FALSE(emptyList["params"].contains("part_slots"));
    REQUIRE(jobProblem(emptyList).empty());

    Json bad = job;
    bad["params"]["part_slots"][0]["name"] = "Wall w1";
    REQUIRE_FALSE(jobProblem(bad).empty());
    bad = job;
    bad["params"]["part_slots"][0]["match"]["side"] = "middle";
    REQUIRE_FALSE(jobProblem(bad).empty());
    bad = job;
    bad["params"]["part_slots"][0]["match"]["colour"] = "red";
    REQUIRE_FALSE(jobProblem(bad).empty());
}

TEST_CASE("a result with part_slots reads back and one without reads as none", "[core][export][partslots][schema]") {
    const fs::path file = fs::path(PLYNTH_TEST_DATA_DIR) / "export" / "result-valid.json";
    Json result = Json::parse(plynth::test::readTextFile(file));
    REQUIRE(readExportResult(result, "export-00000001").partSlots.empty());

    result["output"]["part_slots"] = Json::array({Json{{"name", "Wall_w3_Left"}, {"base", "Living_Wall"}, {"object", "f1_Walls"}},
                                                  Json{{"name", "Floor_r1"}, {"base", "Living_Floor"}, {"object", "f1_r1_Floor"}}});
    INFO(resultProblem(result));
    REQUIRE(resultProblem(result).empty());
    const ExportWorkerOutput out = readExportResult(result, "export-00000001");
    requireOk(out.header.status);
    REQUIRE(out.partSlots == std::vector<UsedPartSlot>{{"Wall_w3_Left", "Living_Wall", "f1_Walls"}, {"Floor_r1", "Living_Floor", "f1_r1_Floor"}});

    Json missing = result;
    missing["output"]["part_slots"][0].erase("base");
    REQUIRE_FALSE(resultProblem(missing).empty());
    REQUIRE(readExportResult(missing, "export-00000001").header.status.code == ErrorCode::BadFile);
    Json notList = result;
    notList["output"]["part_slots"] = "Wall_w3_Left";
    REQUIRE_FALSE(resultProblem(notList).empty());
    REQUIRE(readExportResult(notList, "export-00000001").header.status.code == ErrorCode::BadFile);
}

TEST_CASE("runExport sends the part slots of the built plan and reports what the worker made", "[core][export][partslots][run]") {
    TempDir tmp("partslots-run");
    const fs::path folder = tmp.path() / "Project";
    fs::create_directories(folder / "build");
    std::ofstream(folder / "build" / "building.blend", std::ios::binary) << "FAKEBLEND";
    Json materials = Json::parse(plynth::test::readTextFile(fs::path(PLYNTH_TEST_DATA_DIR) / "export" / "materials.json"));
    materials["objects"] = Json::array({Json{{"name", "f1_Walls"}, {"slots", Json::array({"Living_Floor", "Glass"})}}});
    std::ofstream(folder / "build" / "materials.json", std::ios::binary) << materials.dump(2);

    const fs::path blenderFolder = tmp.path() / "blender";
    ExportRequest request;
    request.projectFolder = folder;
    request.reuse = false;
    request.project = squareProjectWithWalls();
    request.project.settings.name = "Square";
    request.blender = inspectBlender(makeFakeBlender(blenderFolder, "5.2.0"));
    request.run.scriptsFolder = makeFakeScripts(tmp.path() / "scripts");

    // Without a built plan there is nothing to name.
    const auto lastParams = [&]() {
        std::ifstream in(blenderFolder / "fake_jobs.log");
        std::string line, last;
        while (std::getline(in, line)) {
            if (!line.empty()) last = line;
        }
        return Json::parse(last)["params"];
    };
    ExportReport first = runExport(request);
    requireOk(first.status);
    REQUIRE_FALSE(lastParams().contains("part_slots"));
    REQUIRE(first.partSlots.empty());

    std::ofstream(folder / "build" / "built-plan.json", std::ios::binary)
        << Json{{"plan_fingerprint", planFingerprint(request.project)}, {"plan", planToJson(request.project.plan)}}.dump();
    const ExportReport report = runExport(request);
    requireOk(report.status);
    REQUIRE(report.exported);
    const Json params = lastParams();
    REQUIRE(params.contains("part_slots"));
    REQUIRE(params["part_slots"].size() == 9);
    std::set<std::string> names;
    for (const Json& slot : params["part_slots"]) {
        names.insert(slot["name"].get<std::string>());
        REQUIRE(slot["object"] == "f1_Walls");
    }
    REQUIRE(names.count("Wall_w1_Left") == 1);
    REQUIRE(names.count("Wall_w4_Right") == 1);
    REQUIRE(names.count("WallTop_f1") == 1);

    REQUIRE(report.partSlots.size() == 9);
    REQUIRE(report.partSlots[0].object == "f1_Walls");
    REQUIRE_FALSE(report.partSlots[0].base.empty());
    REQUIRE(report.materialsFile == folder / "export" / "Square_materials.json");
    const auto wallFace = std::ranges::find_if(report.partSlots, [](const UsedPartSlot& s) { return s.name == "Wall_w1_Left"; });
    REQUIRE(wallFace != report.partSlots.end());
    REQUIRE(wallFace->label.find("Wall w1") == 0);
    for (const UsedPartSlot& used : report.partSlots) REQUIRE_FALSE(used.label.empty());

    const fs::path reportFile = folder / "export" / "export_report.json";
    INFO(reportProblem(reportFile));
    REQUIRE(reportProblem(reportFile).empty());
    const nlohmann::json written = nlohmann::json::parse(plynth::test::readTextFile(reportFile));
    REQUIRE(written["part_slots"].size() == 9);
    REQUIRE(pathFromUtf8(written["materials_file"].get<std::string>()) == report.materialsFile);
    for (const nlohmann::json& slot : written["part_slots"]) REQUIRE_FALSE(slot["label"].get<std::string>().empty());

    // The materials file lists every shared slot and every part slot; the fake worker gives the part slots a
    // shared slot the build did not make, so they share one neutral entry of class other.
    const nlohmann::json file = nlohmann::json::parse(plynth::test::readTextFile(report.materialsFile));
    INFO(plynth::test::schemaProblem("export-materials.schema.json", file));
    REQUIRE(plynth::test::schemaProblem("export-materials.schema.json", file).empty());
    std::set<std::string> keys;
    for (const nlohmann::json& m : file["materials"]) keys.insert(m["key"].get<std::string>());
    REQUIRE(keys == std::set<std::string>{"Fake_Shared", "Neutral_Glass", "OakPlanks", "Sofa_Fabric"});
    nlohmann::json faceSlot = nullptr;
    for (const nlohmann::json& slot : file["slots"]) {
        if (slot["slot"] == "Wall_w1_Left") faceSlot = slot;
    }
    REQUIRE(faceSlot.is_object());
    REQUIRE(faceSlot["material"] == "Fake_Shared");
    REQUIRE(faceSlot["base"] == "Fake_Shared");
    REQUIRE(faceSlot["part"]["kind"] == "wall_face");
    REQUIRE(faceSlot["part"]["side"] == "left");
    REQUIRE(faceSlot["part"]["plan_id"] == "w1");

    const ExportReportRead again = readExportReport(folder);
    requireOk(again.status);
    REQUIRE(again.report.partSlots == report.partSlots);

    nlohmann::json counted = written;
    counted["part_slot_count"] = 9;
    std::ofstream(folder / "export" / "counted.json", std::ios::binary) << counted.dump();
    REQUIRE(reportProblem(folder / "export" / "counted.json").empty());
}
