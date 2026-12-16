#pragma once

#include "Geometry.h"
#include "Plan.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Issues 304 and 306: every object a user can pick on a floor's plan, by kind and id, so a selection rectangle,
// select all, move, copy, paste and duplicate work the same in the app and the CLI. Floors, roof sections, stair
// cores, frames, flats and decals are not plan objects here.

// Names in the CLI and in clips: "point", "wall", "room", "opening", "item", "stair", "light", "light_strip",
// "canopy", "deck", "railing", "dormer", "site", "cladding", "slat_screen", "column", "pergola", "awning", "band",
// "light_well", "bay_window", "floor_void", "fixture_set", "shell". Site is a fence, boundary wall, gate or site
// surface; the ground plane is not an object.
enum class ObjectKind { Point, Wall, Room, Opening, Item, Stair, Light, LightStrip, Canopy, Deck, Railing, Dormer, Site,
                        Cladding, SlatScreen, Column, Pergola, Awning, Band, LightWell, BayWindow, FloorVoid,
                        FixtureSet, Shell };

std::string_view objectKindName(ObjectKind kind);
std::optional<ObjectKind> objectKindFromName(std::string_view name);

// One object. floor is the floor whose list holds it; for a site object, the ground level floor (groundLevelFloor).
struct ObjectRef {
    ObjectKind kind = ObjectKind::Wall;
    Id id;
    Id floor;

    bool operator==(const ObjectRef&) const = default;
};

// The object with this id, or empty when no plan object has it.
std::optional<ObjectRef> findObject(const Plan& plan, std::string_view id);

// A rectangle on the plan in metres, its corners a and b in any order.
struct PlanRect {
    Vec2 a;
    Vec2 b;

    bool operator==(const PlanRect&) const = default;
};

// Every object of the floor whose whole outline on the plan lies inside the rectangle, edges included: a wall's centre
// line with its curve, a room's walls, an opening's span on its wall, an item's turned footprint, every point of a
// line or outline, a marker's place. Site objects count only on the ground level floor. A point is listed only when no
// listed wall uses it. Order: by ObjectKind, each in its list order, the site last. Empty for an unknown floor.
std::vector<ObjectRef> objectsInRect(const Plan& plan, std::string_view floorId, PlanRect rect);

// Every object of the floor, for select all, in the same order and with the same point rule.
std::vector<ObjectRef> objectsOnFloor(const Plan& plan, std::string_view floorId);

// The short name of an object for labels and lists, never its id: "Wall", "Door", "Window", the room's name
// (roomDisplayName), "Cove strip", "Ceiling light", "Deck", "Fence", "Gate", "Path", "Lawn", an item's asset in words
// (wordsFromId). Empty when the object is gone.
std::string objectLabel(const Plan& plan, const ObjectRef& object);

}
