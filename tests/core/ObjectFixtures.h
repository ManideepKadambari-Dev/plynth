#pragma once

#include "RoomFixtures.h"
#include "TestSupport.h"

#include <plynth/core/Items.h>
#include <plynth/core/PlanObjects.h>
#include <plynth/core/Plan.h>
#include <plynth/core/Project.h>

namespace plynth::test {

// The split house (6 by 4, walls w1 to w7, points p1 to p6) with two bedrooms (r1 left, r2 right), a door o1 on w1, a chair i1
// with a lamp i2 standing on it, a ceiling light l1 in r2, a lawn ss1 and a fence sb1 with a gate g1 along y 5, and a loose point p9.
inline Project objectsProject()
{
    Project p = splitHouseProject();
    Floor& f = p.plan.floors[0];
    addPoint(f, "p9", 8.0, 8.0);
    Room r1;
    r1.id = "r1";
    r1.type = "bedroom";
    r1.walls = {"w1", "w7", "w5", "w6"};
    Room r2;
    r2.id = "r2";
    r2.type = "bedroom";
    r2.walls = {"w2", "w3", "w4", "w7"};
    f.rooms = {r1, r2};
    Opening o1;
    o1.id = "o1";
    o1.wall = "w1";
    o1.offset = 1.5;
    o1.width = 0.9;
    o1.type = OpeningType::Door;
    f.openings = {o1};
    Item chair;
    chair.id = "i1";
    chair.asset = "oak_chair";
    chair.room = "r1";
    chair.x = 1.5;
    chair.y = 2.0;
    chair.size = {0.5, 0.5, 0.9};
    Item lamp;
    lamp.id = "i2";
    lamp.asset = "desk_lamp";
    lamp.room = "r1";
    lamp.x = 1.5;
    lamp.y = 2.0;
    lamp.z = 0.9;
    lamp.on = "i1";
    lamp.size = {0.2, 0.2, 0.4};
    f.items = {chair, lamp};
    LightMarker light;
    light.id = "l1";
    light.kind = LightKind::Ceiling;
    light.room = "r2";
    light.x = 4.5;
    light.y = 2.0;
    light.z = 2.8;
    f.lights = {light};
    SiteSurface lawn;
    lawn.id = "ss1";
    lawn.kind = SiteSurfaceKind::Lawn;
    lawn.outline = {{1.0, 6.0}, {2.0, 6.0}, {2.0, 7.0}, {1.0, 7.0}};
    p.plan.site.surfaces = {lawn};
    SiteBoundary fence;
    fence.id = "sb1";
    fence.kind = BoundaryKind::Fence;
    fence.points = {{0.0, 5.0}, {10.0, 5.0}};
    Gate gate;
    gate.id = "g1";
    gate.offset = 5.0;
    gate.width = 1.0;
    fence.gates = {gate};
    p.plan.site.boundaries = {fence};
    return p;
}

// A second floor "f2" with no objects, added to the plan.
inline void addSecondFloor(Project& p)
{
    Floor f2;
    f2.id = "f2";
    f2.name = "Upstairs";
    p.plan.floors.push_back(f2);
}

// A reference to an object of floor f1, for comparing lists.
inline ObjectRef ref(ObjectKind kind, const char* id, const char* floor = "f1")
{
    return ObjectRef{kind, id, floor};
}

}
