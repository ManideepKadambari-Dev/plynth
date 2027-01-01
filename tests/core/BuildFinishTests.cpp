#include "BuildFixtures.h"
#include "SchemaSupport.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/Kit.h>
#include <plynth/core/LightOutput.h>
#include <plynth/core/Rooms.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <cmath>
#include <string>
#include <vector>

using namespace plynth;
using Catch::Matchers::WithinAbs;

namespace {

// The square room of the build fixtures with only its door, no window and no items.
Project finishProject()
{
    Project p = test::buildProject();
    Floor& f = p.plan.floors[0];
    f.openings.resize(1);
    f.items.clear();
    f.rooms.resize(1);
    return p;
}

// A source with the sofa, a door, a wide door, a shelf and books, each with its size, and the lamp broken.
BuildAssetSource sizedSource()
{
    return [](std::string_view id) -> std::optional<BuildAssetState> {
        const std::string path = "D:/Library/assets/items/" + std::string(id) + "/asset.blend";
        if (id == "lamp") return BuildAssetState{path, true, "asset.blend is missing.", {}, std::nullopt};
        if (id == "door_a") return BuildAssetState{path, false, "", {}, ItemSize{0.9, 0.05, 2.1}};
        if (id == "door_wide") return BuildAssetState{path, false, "", {}, ItemSize{1.2, 0.05, 2.1}};
        if (id == "shelf") return BuildAssetState{path, false, "", {}, ItemSize{0.8, 0.3, 1.8}};
        if (id == "books") return BuildAssetState{path, false, "", {}, ItemSize{0.1, 0.2, 0.25}};
        if (id == "sofa") return BuildAssetState{path, false, "", {}, std::nullopt};
        return std::nullopt;
    };
}


// The problems of a plan with a code.
std::vector<BuildProblem> problemsWith(const BuildPlan& plan, const std::string& code)
{
    std::vector<BuildProblem> out;
    for (const BuildProblem& p : plan.problems) {
        if (p.code == code) out.push_back(p);
    }
    return out;
}

// Says whether the slot table has a slot.
bool hasSlot(const BuildPlan& plan, const std::string& name, const std::string& material, const std::string& surface)
{
    return std::any_of(plan.materialSlots.begin(), plan.materialSlots.end(), [&](const BuildSlot& s) {
        return s.name == name && s.material == material && s.surface == surface;
    });
}

}






namespace {

// Replaces every copy of a text.
std::string replaced(std::string text, const std::string& from, const std::string& to)
{
    for (std::size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) text.replace(at, from.size(), to);
    return text;
}


// Where the finishing job for the Blender tests is kept.
std::filesystem::path finishFixtureFile()
{
    return std::filesystem::path(PLYNTH_TEST_DATA_DIR) / "buildjob" / "from_core_finish.json";
}

}



