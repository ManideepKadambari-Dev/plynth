#pragma once

#include "plynth/core/native/NativeScene.h"

#include <array>
#include <string>
#include <vector>

// Telling the inside of a building from its outside, for the rooms apart switch and the outside only version (issue 123
// and 256). A face is outside when a ray straight out of it along its normal gets away without meeting another face of the
// building (a window and a door count as walls), as the far version tells what can be seen. It follows the rules of the
// old exporter: furniture and set dressing are inside, a door or window is inside when no face of it can be seen from
// outside, every other part is outside, and the faces of floors and ceilings are told from both sides.
namespace plynth::nativezone {

inline constexpr std::string_view kBackSlot = "Window_Back";
inline constexpr double kMaxPlaneArea = 60.0;

// The faces of one instance: one entry for each triangle of its mesh, 1 for inside.
struct InstanceZone {
    bool sorted = false;          // false for a kit piece, the far version or an instance without a mesh
    std::vector<char> inside;
    long long insideTriangles = 0;
    long long outsideTriangles = 0;

    bool mixed() const { return insideTriangles > 0 && outsideTriangles > 0; }
    bool allInside() const { return sorted && outsideTriangles == 0 && insideTriangles > 0; }
};

struct Zones {
    std::vector<InstanceZone> instances; // same order as NativeScene::instances
    std::vector<std::string> insideOpenings; // plan ids of the doors and windows that stand in inside walls, sorted
};

Zones classifyZones(const NativeScene& scene);

// The material of the back planes: dark and rough, left free for a fake interior to take over.
NativeMaterial backMaterial();

// True for the kinds that hide what is behind them: walls, floors, ceilings, slabs, roofs, stairs, doors and windows.
bool blocksView(const std::string& kind);

// A flat plane that closes an opening, four corners in the order that makes its normal point out of the building.
struct BackPlane {
    std::array<Float3, 4> corner;
    Float3 normal;
};

// The back planes of every door and window opening in an outside wall: where the faces of the outside walls of the scene
// leave an open edge around the opening, a plane at the mean depth of that edge. gone are triangles that were taken out of the
// walls before, in the world: the edges they leave are not open.
std::vector<BackPlane> closeOpenings(const NativeScene& scene, const Zones& zones, const std::vector<std::array<Float3, 3>>& gone = {});

// The back plane of the open edge points of one opening and the horizontal direction that points out of the building.
// Pure rules, tested on their own.
BackPlane backPlaneOf(const std::vector<std::array<double, 3>>& points, std::array<double, 2> outward);

// The horizontal direction (unit) a tunnel runs along, from the horizontal parts of the normals of its faces; false when
// the normals do not fix one.
bool tunnelAxis(const std::vector<std::array<double, 3>>& normals, std::array<double, 2>& axis);

}
