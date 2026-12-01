#pragma once

#include <plynth/core/ProjectJson.h>

#include <nlohmann/json.hpp>

#include <initializer_list>

namespace plynth::test {

// Removes the fields plan format 9 added from a plan file's JSON and marks it version 8.
inline void planBackTo8(Json& plan)
{
    plan["version"] = 8;
    for (Json& floor : plan["floors"]) {
        for (Json& opening : floor["openings"]) {
            for (const char* key : {"fit", "trim", "depth"}) opening.erase(key);
        }
        for (Json& item : floor["items"]) {
            for (const char* key : {"materials", "hidden_parts"}) item.erase(key);
        }
        for (Json& stair : floor["stairs"]) stair.erase("asset");
        if (!floor.contains("railings")) continue;
        for (Json& railing : floor["railings"]) {
            for (const char* key : {"post_asset", "panel_asset"}) railing.erase(key);
        }
    }
}

// Removes the fields project format 8 added from a project file's JSON and marks it version 7.
inline void projectBackTo7(Json& project)
{
    project["version"] = 7;
    project.erase("lighting");
    project.erase("budget");
}

// Removes the fields plan format 8 added from a plan file's JSON and marks it version 7.
inline void planBackTo7(Json& plan)
{
    planBackTo8(plan);
    plan["version"] = 7;
    for (Json& floor : plan["floors"]) {
        for (const char* key : {"decks", "railings", "canopies", "dormers", "light_strips"}) floor.erase(key);
        for (Json& wall : floor["walls"]) wall.erase("cladding");
        for (Json& opening : floor["openings"]) opening.erase("fill");
        for (Json& item : floor["items"]) item.erase("on");
        for (Json& stair : floor["stairs"]) {
            for (const char* key : {"rise", "cheeks", "railing"}) stair.erase(key);
        }
    }
    const auto dropRoofFields = [](Json& settings) {
        for (const char* key : {"second_pitch", "break_ratio", "ridge_offset", "rise"}) settings.erase(key);
    };
    if (plan.contains("roof")) dropRoofFields(plan["roof"]);
    if (plan.contains("roof_sections")) {
        for (Json& section : plan["roof_sections"]) dropRoofFields(section["settings"]);
    }
    for (const char* key : {"ground_floor", "site", "foundation"}) plan.erase(key);
}

// Removes the fields project format 7 added from a project file's JSON and marks it version 6.
inline void projectBackTo6(Json& project)
{
    projectBackTo7(project);
    project["version"] = 6;
    if (!project.contains("materials")) return;
    for (const char* key : {"deck", "foundation", "ground", "paving", "fence", "boundary_wall"}) project["materials"].erase(key);
}

}
