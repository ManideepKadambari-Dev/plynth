#pragma once

#include "StepKit.h"
#include "UvProject.h"

#include <functional>
#include <string>
#include <vector>

namespace plynth::nativekit {

struct BevelParams {
    double width = 0.01;
    int segments = 2;
    // True for a face the bevel must leave alone, from its normal and slot (the wall tops and bottoms).
    std::function<bool(Vec3 normal, const std::string& slot)> skipRegion;
    // When set, only an edge whose unit direction it accepts is rounded (the upright corners of a roof).
    std::function<bool(Vec3 direction)> keepEdge;
    // True for an edge, given by its two ends, that must stay sharp (where a wall meets a slab in one plane).
    std::function<bool(Vec3 a, Vec3 b)> sharpEdge;
    // Above 0, an edge the width does not fit is rounded narrower, down to this, before it is left sharp.
    double narrowest = 0.0;
    // Edges that end where the mesh is open (the side faces of a slab with no face under them) are rounded too.
    bool openEnds = false;
};

// An upright edge that was rounded: the point the sharp corner had at each end and the outline of the rounding there, from
// one face to the other. Only corners that stick out are listed.
struct RoundedCorner {
    Vec3 low;
    Vec3 high;
    std::vector<Vec3> outline; // at the lower end
};

// Rounds the sharp edges of a mesh (planar faces that meet at 30 degrees or more) with a bevel of the given width
// and segment count. UVs of the faces carry on; new faces take theirs from the world plane they face. False, with
// the mesh untouched, when it could not be done. corners, when given, gets the upright corners that were rounded.
bool bevelMesh(NativeMesh& mesh, const BevelParams& params, SlotLooks& looks, std::vector<RoundedCorner>* corners = nullptr);

// True when a level edge of a floor's slab has a wall of the floor under it or a wall of the next floor on it.
bool wallAtEdge(const BuildPlan& plan, const Id& floor, Vec3 a, Vec3 b);

}
