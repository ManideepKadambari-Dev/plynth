#pragma once

#include "RoomFixtures.h"

#include <plynth/core/Choices.h>
#include <plynth/core/Geometry.h>
#include <plynth/core/Items.h>
#include <plynth/core/Plan.h>
#include <plynth/core/Project.h>

#include <algorithm>
#include <array>
#include <string>
#include <vector>

namespace plynth::test {

// A project whose first floor holds one closed room r1 of type bedroom: 0.2 m walls w11 (top), w12 (right), w13
// (bottom) and w14 (left) with centre lines from (0, 0) to (width, depth). The floor inside the walls runs from
// 0.1 to width minus 0.1 across and from 0.1 to depth minus 0.1 down.
inline Project roomProject(double width = 5.0, double depth = 4.0)
{
    Project p = makeNewProject();
    Floor& f = p.plan.floors[0];
    addRectangle(f, 1, 0.0, 0.0, width, depth, 0.2);
    Room room;
    room.id = "r1";
    room.type = "bedroom";
    room.walls = {"w11", "w12", "w13", "w14"};
    f.rooms.push_back(room);
    return p;
}

// Adds an opening to a floor.
inline void addOpeningTo(Floor& f, const std::string& id, const std::string& wall, double offset, OpeningType type,
                         double width, double height, double sill)
{
    Opening o;
    o.id = id;
    o.wall = wall;
    o.offset = offset;
    o.type = type;
    o.width = width;
    o.height = height;
    o.sill = sill;
    f.openings.push_back(o);
}

// An asset the library offers a build.
inline AssetChoice choice(const std::string& id, const std::string& category, double width, double depth, double height)
{
    AssetChoice a;
    a.id = id;
    a.categories = {category};
    a.size = {width, depth, height};
    return a;
}

// Furniture of every category the furnishing presets use.
inline std::vector<AssetChoice> furnitureChoices()
{
    return {choice("bed_a", "bed", 1.6, 2.0, 0.5),         choice("bed_b", "bed", 1.4, 1.9, 0.5),
            choice("wardrobe_a", "wardrobe", 1.2, 0.6, 2.0), choice("desk_a", "desk", 1.4, 0.7, 0.75),
            choice("chair_a", "chair", 0.5, 0.5, 0.9),      choice("tv_a", "tv", 1.2, 0.1, 0.7),
            choice("sofa_a", "sofa", 2.0, 0.9, 0.85),       choice("table_a", "table", 1.1, 0.6, 0.4),
            choice("armchair_a", "armchair", 0.8, 0.8, 0.9), choice("shelf_a", "shelf", 0.9, 0.35, 1.8),
            choice("unit_a", "kitchen_unit", 0.6, 0.6, 0.9), choice("fridge_a", "appliance", 0.7, 0.7, 1.8),
            choice("cabinet_a", "cabinet", 0.9, 0.45, 1.0)};
}

// The smallest box round an item's footprint: {min x, min y, max x, max y}.
inline std::array<double, 4> boxOf(const Item& item)
{
    const ItemFootprint fp = itemFootprint(item);
    std::array<double, 4> box{1e9, 1e9, -1e9, -1e9};
    for (const Vec2& c : fp.corners) {
        box[0] = std::min(box[0], c.x);
        box[1] = std::min(box[1], c.y);
        box[2] = std::max(box[2], c.x);
        box[3] = std::max(box[3], c.y);
    }
    return box;
}

// Says whether two boxes {min x, min y, max x, max y} share more than a hair of area.
inline bool boxesOverlap(const std::array<double, 4>& a, const std::array<double, 4>& b)
{
    const double w = std::min(a[2], b[2]) - std::max(a[0], b[0]);
    const double h = std::min(a[3], b[3]) - std::max(a[1], b[1]);
    return w > 0.005 && h > 0.005;
}

}
