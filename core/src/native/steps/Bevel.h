#pragma once

#include "StepKit.h"
#include "UvProject.h"

#include <functional>
#include <string>

namespace plynth::nativekit {

struct BevelParams {
    double width = 0.01;
    int segments = 2;
    // True for a face the bevel must leave alone, from its normal and slot (the wall tops and bottoms).
    std::function<bool(Vec3 normal, const std::string& slot)> skipRegion;
    // When set, only an edge whose unit direction it accepts is rounded (the upright corners of a roof).
    std::function<bool(Vec3 direction)> keepEdge;
};

// Rounds the sharp edges of a mesh (planar faces that meet at 30 degrees or more) with a bevel of the given width
// and segment count. UVs of the faces carry on; new faces take theirs from the world plane they face. False, with
// the mesh untouched, when it could not be done.
bool bevelMesh(NativeMesh& mesh, const BevelParams& params, SlotLooks& looks);

}
