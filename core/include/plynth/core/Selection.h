#pragma once

#include "Geometry.h"
#include "Items.h"
#include "Plan.h"
#include "Project.h"
#include "Status.h"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Selecting parts by rule and changing them together (issue 82). A filter picks walls, openings, items or rooms
// by floor, room, side of the house by compass, type or asset; selectParts lists what matches, and
// BulkChangeCommand (commands/SelectionCommands.h) changes all of them as one undo step.
//
// Side of the house: every direction is a compass bearing worked out with the project's north (the sun's
// "north" in project.json lighting, Lighting.h): the plan direction "north" degrees clockwise from up the plan
// image points north, so with north 0 the top of the image is north, and with north 90 the right edge is. A wall is
// on a side when its outward face points that way: the face that looks into no room, on a wall that has a room on
// one side only. Walls between two rooms, free standing walls and loose walls have no side and match no side
// filter. An opening is on the side of its wall. A cardinal side (north, east, south, west) takes bearings within
// 45 degrees of it, an intercardinal side (north_east and so on) within 22.5 degrees, both ends included.

enum class SelectKind { Wall, Opening, Item, Room };

// The name used in files and the CLI: "wall", "opening", "item", "room".
std::string_view selectKindName(SelectKind kind);
std::optional<SelectKind> selectKindFromName(std::string_view name);

enum class Compass { North, NorthEast, East, SouthEast, South, SouthWest, West, NorthWest };

// The name used in the CLI: "north", "north_east", "east", "south_east", "south", "south_west", "west",
// "north_west".
std::string_view compassName(Compass side);
std::optional<Compass> compassFromName(std::string_view name);

// The bearing in degrees clockwise from north, from 0 up to 360, of a plan direction when the plan's north lies
// northDegrees clockwise from up the image.
double compassBearing(Vec2 direction, double northDegrees);

// Says whether a bearing is within the side's range.
bool bearingOnSide(double bearing, Compass side);

// The compass bearing a wall's outward face points to, or empty when the wall has no outward face (see above).
std::optional<double> wallOutwardBearing(const Floor& floor, const Wall& wall, double northDegrees);

// What to select. Each field that is set must match. ids, when not empty, limits the selection to those parts.
//   floor    parts of this floor
//   room     walls and openings on a wall of the room, items standing in it, or that room itself
//   side     walls and openings on this side of the house; refused for items and rooms
//   type     openings: "door", "window" or "plain"; rooms: the room type id; refused for walls and items
//   asset    items: the asset id; openings: the frame asset id; refused for walls and rooms
struct PartFilter {
    SelectKind kind = SelectKind::Opening;
    std::optional<Id> floor;
    std::optional<Id> room;
    std::optional<Compass> side;
    std::optional<std::string> type;
    std::optional<std::string> asset;
    std::vector<Id> ids;

    bool operator==(const PartFilter&) const = default;
};

struct PartRef {
    Id id;
    Id floor;

    bool operator==(const PartRef&) const = default;
};

struct PartSelection {
    Status status; // NotFound for an unknown floor, room or id, InvalidValue for a field the kind does not take
    std::vector<PartRef> parts; // in plan order: floors from the lowest, then the order of the floor's list
};

// Lists the parts a filter matches. Never changes the project.
PartSelection selectParts(const Project& project, const PartFilter& filter);

// What to change on every selected part. An empty field leaves that value as it is. Text fields that name
// materials or assets take an empty text to clear the value. Which fields a kind takes:
//   wall     thickness, height, clearHeight, materialInside, materialOutside
//   opening  type, shape, width, height, sill, asset
//   item     asset (with assetSize, the library's measured size, which the caller looks up)
//   room     type, floorMaterial, wallMaterial, ceilingMaterial
// Walls and rooms also take the texture placement of their surfaces (SurfaceUvs.h): uvOffset, uvRotation,
// uvTileSize (0 gives back the material's) and uvReset, on the surfaces uvSurface names ("left" or "right" for
// walls, "floor" or "ceiling" for rooms; empty: both). Fields not given keep each surface's own values.
struct PartChange {
    std::optional<double> thickness;
    std::optional<double> height;
    bool clearHeight = false; // walls: height back to the floor's ceiling height
    std::optional<double> width;
    std::optional<double> sill;
    std::optional<std::string> type;
    std::optional<std::string> shape;
    std::optional<std::string> asset;
    std::optional<ItemSize> assetSize;
    std::optional<std::string> materialInside;
    std::optional<std::string> materialOutside;
    std::optional<std::string> floorMaterial;
    std::optional<std::string> wallMaterial;
    std::optional<std::string> ceilingMaterial;
    std::optional<std::array<double, 2>> uvOffset;
    std::optional<double> uvRotation;
    std::optional<double> uvTileSize;
    bool uvReset = false;
    std::optional<std::string> uvSurface;

    bool operator==(const PartChange&) const = default;
};

// Says whether a change sets anything at all.
bool changeIsEmpty(const PartChange& change);

// Checks a change fits a kind: something is set, and nothing that the kind does not take. InvalidValue naming
// the field.
Status checkPartChange(SelectKind kind, const PartChange& change);

}
