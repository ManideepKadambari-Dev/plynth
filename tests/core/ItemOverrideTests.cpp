#include "BuildFixtures.h"
#include "SchemaSupport.h"
#include "TestSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/commands/GeneratorCommands.h>
#include <plynth/core/commands/ItemCommands.h>
#include <plynth/core/commands/ItemOverrideCommands.h>
#include <plynth/core/catalog/ItemOverrides.h>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace plynth;
using namespace plynth::test;

namespace {

// A sofa asset with two material slots and three parts.
AssetInfo sofaInfo(bool withParts = true)
{
    AssetInfo info;
    info.id = "sofa";
    info.materials = {"Fabric", "Wood"};
    if (withParts) {
        info.parts = std::vector<AssetPart>{{"sofa_01", {"Fabric"}, 100}, {"sofa_02", {"Wood"}, 50}, {"sofa_03", {"Fabric"}, 10}};
    }
    return info;
}

// The build state of the sofa with those slots and parts.
BuildAssetSource sofaSource(bool withParts = true)
{
    return [withParts](std::string_view id) -> std::optional<BuildAssetState> {
        if (id != "sofa") return std::nullopt;
        BuildAssetState state;
        state.blendFile = "D:/Library/assets/items/sofa/asset.blend";
        const AssetInfo info = sofaInfo(withParts);
        state.materialNames = info.materials;
        state.parts = info.parts;
        return state;
    };
}

Item* itemOf(Project& project, const Id& id)
{
    return findItem(project.plan.floors[0], id);
}

// The codes of a list of problems.
std::vector<std::string> codesOf(const std::vector<BuildProblem>& problems)
{
    std::vector<std::string> out;
    for (const BuildProblem& p : problems) out.push_back(p.code);
    return out;
}

// Problems about one object with one code.
std::vector<BuildProblem> problemsOf(const BuildPlan& plan, const std::string& code, const Id& object)
{
    std::vector<BuildProblem> out;
    for (const BuildProblem& p : plan.problems) {
        if (p.code == code && p.object == object) out.push_back(p);
    }
    return out;
}

}

TEST_CASE("an item material is set sorted, replaced, taken off and undone", "[core][items][look]") {
    Project project = buildProject();
    SetItemMaterialCommand wood("i1", "Wood", "oak_planks");
    requireOk(wood.apply(project));
    SetItemMaterialCommand fabric("i1", "Fabric", "tile");
    requireOk(fabric.apply(project));
    REQUIRE(itemOf(project, "i1")->materials == std::vector<ItemMaterial>{{"Fabric", "tile"}, {"Wood", "oak_planks"}});
    REQUIRE(wood.changes() == Change::Items);
    REQUIRE(wood.floorId() == "f1");

    SetItemMaterialCommand again("i1", "Wood", "concrete");
    requireOk(again.apply(project));
    REQUIRE(itemOf(project, "i1")->materials[1].material == "concrete");
    again.undo(project);
    REQUIRE(itemOf(project, "i1")->materials[1].material == "oak_planks");

    SetItemMaterialCommand off("i1", "Fabric", std::nullopt);
    requireOk(off.apply(project));
    REQUIRE(itemOf(project, "i1")->materials == std::vector<ItemMaterial>{{"Wood", "oak_planks"}});
    off.undo(project);
    REQUIRE(itemOf(project, "i1")->materials.size() == 2);

    SetItemMaterialCommand missing("i1", "Nothing", std::nullopt);
    requireOk(missing.apply(project));
    REQUIRE(itemOf(project, "i1")->materials.size() == 2);
}

TEST_CASE("setting the material a slot already has changes nothing", "[core][items][look]") {
    Project project = buildProject();
    requireOk(SetItemMaterialCommand("i1", "Wood", "oak_planks").apply(project));
    const Item before = *itemOf(project, "i1");
    SetItemMaterialCommand same("i1", "Wood", "oak_planks");
    requireOk(same.apply(project));
    REQUIRE(*itemOf(project, "i1") == before);
    same.undo(project);
    REQUIRE(*itemOf(project, "i1") == before);
}

TEST_CASE("item materials are refused for an unknown item, a generator item or a bad value", "[core][items][look]") {
    Project project = buildProject();
    SetItemMaterialCommand unknown("nope", "Wood", "oak_planks");
    REQUIRE(unknown.apply(project).code == ErrorCode::NotFound);

    SetItemMaterialCommand badName("i1", "Wood", "Not A Name");
    REQUIRE(badName.apply(project).code == ErrorCode::InvalidValue);
    REQUIRE(itemOf(project, "i1")->materials.empty());

    SetItemMaterialCommand longSlot("i1", std::string(129, 'x'), "oak_planks");
    REQUIRE(longSlot.apply(project).code == ErrorCode::InvalidValue);
    SetItemMaterialCommand emptySlot("i1", "", "oak_planks");
    REQUIRE(emptySlot.apply(project).code == ErrorCode::InvalidValue);
    REQUIRE(itemOf(project, "i1")->materials.empty());

    Item& item = *itemOf(project, "i1");
    item.asset.clear();
    item.generator = GeneratorUse{"chair", {}};
    SetItemMaterialCommand onGenerator("i1", "Wood", "oak_planks");
    REQUIRE(onGenerator.apply(project).code == ErrorCode::InvalidValue);
    SetItemPartHiddenCommand hideOnGenerator("i1", "sofa_01", true);
    REQUIRE(hideOnGenerator.apply(project).code == ErrorCode::InvalidValue);
}

TEST_CASE("a part is hidden sorted, shown again and undone", "[core][items][look]") {
    Project project = buildProject();
    SetItemPartHiddenCommand b("i1", "sofa_02", true);
    SetItemPartHiddenCommand a("i1", "sofa_01", true);
    requireOk(b.apply(project));
    requireOk(a.apply(project));
    REQUIRE(itemOf(project, "i1")->hiddenParts == std::vector<std::string>{"sofa_01", "sofa_02"});
    REQUIRE(a.changes() == Change::Items);

    SetItemPartHiddenCommand twice("i1", "sofa_01", true);
    requireOk(twice.apply(project));
    REQUIRE(itemOf(project, "i1")->hiddenParts.size() == 2);

    SetItemPartHiddenCommand show("i1", "sofa_01", false);
    requireOk(show.apply(project));
    REQUIRE(itemOf(project, "i1")->hiddenParts == std::vector<std::string>{"sofa_02"});
    show.undo(project);
    REQUIRE(itemOf(project, "i1")->hiddenParts.size() == 2);

    SetItemPartHiddenCommand showShown("i1", "sofa_03", false);
    requireOk(showShown.apply(project));
    REQUIRE(itemOf(project, "i1")->hiddenParts.size() == 2);

    SetItemPartHiddenCommand unknown("nope", "sofa_01", true);
    REQUIRE(unknown.apply(project).code == ErrorCode::NotFound);
    SetItemPartHiddenCommand bad("i1", "Sofa 01", true);
    REQUIRE(bad.apply(project).code == ErrorCode::InvalidValue);
    REQUIRE(itemOf(project, "i1")->hiddenParts.size() == 2);
}

TEST_CASE("reset look empties both lists in one undo step", "[core][items][look]") {
    Project project = buildProject();
    requireOk(SetItemMaterialCommand("i1", "Wood", "oak_planks").apply(project));
    requireOk(SetItemPartHiddenCommand("i1", "sofa_01", true).apply(project));
    ResetItemLookCommand reset("i1");
    requireOk(reset.apply(project));
    REQUIRE(itemOf(project, "i1")->materials.empty());
    REQUIRE(itemOf(project, "i1")->hiddenParts.empty());
    REQUIRE(reset.floorId() == "f1");
    reset.undo(project);
    REQUIRE(itemOf(project, "i1")->materials.size() == 1);
    REQUIRE(itemOf(project, "i1")->hiddenParts.size() == 1);
    REQUIRE(ResetItemLookCommand("nope").apply(project).code == ErrorCode::NotFound);
}

TEST_CASE("swapping the asset clears the look and the same asset keeps it", "[core][items][look]") {
    Project project = buildProject();
    requireOk(SetItemMaterialCommand("i1", "Wood", "oak_planks").apply(project));
    requireOk(SetItemPartHiddenCommand("i1", "sofa_01", true).apply(project));

    SwapItemAssetCommand resize("i1", "sofa", {1.9, 0.9, 0.8});
    requireOk(resize.apply(project));
    REQUIRE(itemOf(project, "i1")->materials.size() == 1);
    REQUIRE(itemOf(project, "i1")->hiddenParts.size() == 1);

    SwapItemAssetCommand swap("i1", "chair", {0.5, 0.5, 0.9});
    requireOk(swap.apply(project));
    REQUIRE(itemOf(project, "i1")->materials.empty());
    REQUIRE(itemOf(project, "i1")->hiddenParts.empty());
    swap.undo(project);
    REQUIRE(itemOf(project, "i1")->materials.size() == 1);
    REQUIRE(itemOf(project, "i1")->hiddenParts.size() == 1);
}

TEST_CASE("making an asset item a generator item clears the look", "[core][items][look]") {
    Project project = buildProject();
    requireOk(SetItemMaterialCommand("i1", "Wood", "oak_planks").apply(project));
    requireOk(SetItemPartHiddenCommand("i1", "sofa_01", true).apply(project));
    SetItemGeneratorCommand generator("i1", GeneratorUse{"chair", {}}, {0.5, 0.5, 0.9});
    requireOk(generator.apply(project));
    REQUIRE(itemOf(project, "i1")->materials.empty());
    REQUIRE(itemOf(project, "i1")->hiddenParts.empty());
    generator.undo(project);
    REQUIRE(itemOf(project, "i1")->materials.size() == 1);
    REQUIRE(itemOf(project, "i1")->hiddenParts.size() == 1);
}

TEST_CASE("checkItemSlot and checkItemPart name what the asset has", "[core][items][look]") {
    const AssetInfo info = sofaInfo();
    requireOk(checkItemSlot(info, "Fabric"));
    const Status slot = checkItemSlot(info, "Leather");
    REQUIRE(slot.code == ErrorCode::NotFound);
    REQUIRE(slot.message == "The asset sofa has no material called Leather. It has: Fabric, Wood.");

    requireOk(checkItemPart(info, "sofa_02"));
    const Status part = checkItemPart(info, "sofa_09");
    REQUIRE(part.code == ErrorCode::NotFound);
    REQUIRE(part.message == "The asset sofa has no part called sofa_09. It has: sofa_01, sofa_02, sofa_03.");

    const Status unknown = checkItemPart(sofaInfo(false), "sofa_01");
    REQUIRE(unknown.code == ErrorCode::InvalidValue);
    REQUIRE(unknown.message == "This asset was imported before parts were listed. Refresh it in the Assets window first.");

    AssetInfo bare;
    bare.id = "bare";
    REQUIRE(checkItemSlot(bare, "Fabric").message == "The asset bare has no material called Fabric. It has: none.");
}

TEST_CASE("itemLookProblems finds slots and parts the asset lost", "[core][items][look]") {
    Project project = buildProject();
    Item& item = *itemOf(project, "i1");
    item.materials = {{"Fabric", "tile"}, {"Leather", "tile"}};
    item.hiddenParts = {"sofa_01", "sofa_09"};
    const std::vector<BuildProblem> problems = itemLookProblems(project.plan.floors[0], item, sofaInfo());
    REQUIRE(codesOf(problems) == std::vector<std::string>{"item_slot_missing", "item_part_missing"});
    for (const BuildProblem& p : problems) {
        REQUIRE(p.severity == BuildSeverity::Warning);
        REQUIRE(p.floor == "f1");
        REQUIRE(p.object == "i1");
        REQUIRE(p.step == kCheckStep);
    }
    REQUIRE(problems[0].message.find("Leather") != std::string::npos);
    REQUIRE(problems[1].message.find("sofa_09") != std::string::npos);

    const std::vector<BuildProblem> unknownParts = itemLookProblems(project.plan.floors[0], item, sofaInfo(false));
    REQUIRE(codesOf(unknownParts) == std::vector<std::string>{"item_slot_missing"});
}


TEST_CASE("a single look material takes the plain slot name", "[core][build][items][look]") {
    Project project = buildProject();
    itemOf(project, "i1")->materials = {{"Fabric", "oak_planks"}};
    const BuildPlan plan = makeBuildPlan(project, sofaSource(), sampleMaterialSource());
    for (const ItemBuild& i : plan.floors[0].items) {
        if (i.id == "i1") REQUIRE(i.materials[0].buildSlot == "Furniture");
    }
}




TEST_CASE("an asset with unknown parts keeps the hidden parts and reports none", "[core][build][items][look]") {
    Project project = buildProject();
    itemOf(project, "i1")->hiddenParts = {"sofa_01"};
    const BuildPlan plan = makeBuildPlan(project, sofaSource(false), sampleMaterialSource());
    REQUIRE(problemsOf(plan, "item_part_missing", "i1").empty());
    for (const ItemBuild& i : plan.floors[0].items) {
        if (i.id == "i1") REQUIRE(i.hiddenParts == std::vector<std::string>{"sofa_01"});
    }
}

TEST_CASE("the same library material on two items shares one slot", "[core][build][items][look]") {
    Project project = buildProject();
    itemOf(project, "i1")->materials = {{"Fabric", "oak_planks"}};
    itemOf(project, "i4")->materials = {{"Fabric", "oak_planks"}};
    const BuildPlan plan = makeBuildPlan(project, sofaSource(), sampleMaterialSource());
    int count = 0;
    for (const BuildSlot& slot : plan.materialSlots) {
        if (slot.name.rfind("Furniture", 0) == 0) ++count;
    }
    REQUIRE(count == 1);
}
