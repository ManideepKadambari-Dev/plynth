#pragma once

#include "StepKit.h"

#include "plynth/core/PartSlots.h"

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace plynth::nativekit {

// Tells which part slot a face of a built object belongs to, by where the face stands: a wall face by the edge of the floor's
// wall rings it lies on, a face inside an opening's hole by the opening, a threshold by the opening whose floor piece it is
// in, a roof face by the plane of the roof section it lies on. Everything else goes by its shared slot, then to the entry for
// the whole object. Bevels and joints lie on no plane exactly and take the nearest one. The build uses it to place textures
// and the export to give every part a material slot of its own, so both always mean the same faces.
class PartFaces {
public:
    // matches are the entries of the object, in list order; the first that fits a face wins. roofIndex is the section's
    // index for a roof and ignored for every other kind.
    PartFaces(const BuildPlan& plan, std::string_view kind, const Id& floor, int roofIndex, const std::vector<PartMatch>& matches);

    // The place in matches of the entry a triangle takes, or -1 when none does. World coordinates.
    int entryOf(Vec3 a, Vec3 b, Vec3 c, const std::string& slot) const;

private:
    // A wall edge with the line it stands on.
    struct EdgeLine {
        Vec2 a;
        Vec2 direction; // unit
        Vec2 outward;   // unit, to the right of the edge
        double length = 0.0;
        WallEdge edge;
    };
    // The box of an opening's hole.
    struct Hole {
        Id wall;
        Vec2 centre;
        Vec2 tangent;
        Vec2 right;
        double halfWidth = 0.0;
        double halfThickness = 0.0;
        double bottom = 0.0;
        double top = 0.0;
    };
    struct Threshold {
        Id opening;
        std::vector<Vec2> outline;
        Vec2 middle;
    };
    struct Plane {
        int face = 0;
        Vec3 normal;
        double offset = 0.0;
        int drop = 2; // the axis left out to see the plane flat
        std::vector<Vec2> outline;
    };

    int wallEntry(Vec3 mid, Vec3 normal) const;
    int wallSideEntry(const Id& wall, WallSide side) const;
    int thresholdEntry(Vec3 mid) const;
    int roofEntry(Vec3 mid, Vec3 normal) const;
    WallSide sideOf(const EdgeLine& line) const;

    std::vector<EdgeLine> lines_;
    std::vector<Hole> holes_;
    std::vector<Threshold> thresholds_;
    std::vector<Plane> planes_;
    int top_ = -1;
    int all_ = -1;
    std::map<std::pair<Id, WallSide>, int> byWall_;
    std::map<Id, int> byOpening_;
    std::map<int, int> byRoofFace_;
    std::map<std::string, int> bySlot_;
};

// The index a roof object's name ends with ("f1_Roof_02" gives 2), or -1.
int roofIndexOf(const std::string& object);

}
