#pragma once

#include "plynth/core/native/SceneMaterials.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

// Which material a face of the building shows, for the export steps that need it.
namespace plynth::nativelook {

inline constexpr std::size_t kNoMaterial = SceneMaterials::kNone;
using SlotLook = SceneMaterials;

// The largest side in metres of a mesh as it is placed, along its own axes.
inline double placedSide(const NativeMesh& mesh, const NativeMatrix& placement)
{
    const double low[3] = {mesh.boundsMin.x, mesh.boundsMin.y, mesh.boundsMin.z};
    const double high[3] = {mesh.boundsMax.x, mesh.boundsMax.y, mesh.boundsMax.z};
    double side = 0.0;
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const double scale = std::hypot(placement[axis * 4], placement[axis * 4 + 1], placement[axis * 4 + 2]);
        side = std::max(side, (high[axis] - low[axis]) * scale);
    }
    return side;
}

}
