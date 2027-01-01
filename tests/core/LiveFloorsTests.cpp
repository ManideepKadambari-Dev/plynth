#include "MaterialCatalogSupport.h"
#include "MaterialFixtures.h"

#include "../../core/src/SlotNames.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/MaterialSlots.h>

#include <catch2/catch_test_macros.hpp>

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
