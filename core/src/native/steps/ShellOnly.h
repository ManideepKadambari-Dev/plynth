#pragma once

#include "plynth/core/ExportJob.h"
#include "plynth/core/native/NativeScene.h"

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace plynth {
struct BuildPlan;
}

// Making a building into nothing but its outside, for games whose buildings are never entered. What a viewer outside can
// see from any place stays; furniture and everything else goes, and a back plane behind each door and window hides the
// empty inside. Fixed glass in front of an inside, such as a curtain wall or a glazed roof, counts as closed like a window.
// Glass with nothing but air behind it, such as a railing or a canopy, stays clear.
namespace plynth::nativeshell {

// A flat plane behind a door, a window or fixed glass. across runs to the right and up runs up for a viewer outside.
struct Backing {
    std::array<double, 3> normal{}; // points out of the building
    std::array<double, 3> across{};
    std::array<double, 3> up{};
    double depth = 0.0;  // the place along the normal, in metres
    double left = 0.0;   // the range along across
    double right = 0.0;
    double bottom = 0.0; // the range along up
    double top = 0.0;
};

// One triangle of a door or window that faces outside, in the world.
using OutsideFace = std::array<std::array<double, 3>, 3>;

// The planes that close a door or window made of these faces: one for each way it looks, so a window round a corner gets
// two. Each stands just behind the faces that look its way.
std::vector<Backing> backingsOf(const std::vector<OutsideFace>& faces);

struct ShellMade {
    long long triangles = 0; // what stays, with the back planes
    long long leftOut = 0;   // what went, counted for every placement
    long long backPlanes = 0;
};

// Takes everything out of the scene that cannot be seen from outside, closes every door and window that faces outside
// with a back plane, and drops the meshes, materials, lights and glow nothing shows any more. Fixed glass in front of an
// inside gets back planes too, shared by neighbouring panes; in a link only the glass of an all glass library asset needs them,
// as the link shows rooms in all other glass. A library asset is kept whole or
// dropped whole. rooms says how the room pictures lie in their picture; with it each back plane shows a part of one, without
// it the back planes keep UVs in metres. link is true for an engine link. plan is the plan the building was built from: with
// it nothing is seen through the floors and slabs where a doorway or a wall leaves a gap in their faces.
ShellMade keepShell(NativeScene& scene, bool link, const std::optional<ExportInteriors>& rooms, const BuildPlan* plan = nullptr);

}
