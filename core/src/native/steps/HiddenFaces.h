#pragma once

#include "plynth/core/native/NativeScene.h"

#include <array>
#include <stop_token>
#include <string>
#include <vector>

// Taking out the faces nobody can see, by the rules of the old exporter: a face of the walls, slabs, floors, ceilings, roofs
// and stairs Plynth built goes when an opaque face of another of them lies against all of it or it is buried in a closed
// one, and a face of an item goes when it lies completely against the building. A face is one triangle here.
namespace plynth::nativehidden {

inline constexpr double kFaceGap = 0.02;    // metres between two faces that count as lying against each other
inline constexpr double kItemTouch = 0.001; // the same for an item against the building

struct HiddenFacesOptions {
    bool keepLibrary = false;           // an engine link sends library assets as shared files, so they keep every face
    std::vector<std::string> keepKinds; // kinds that lose nothing, as a kit takes their place
    double gap = kFaceGap;
    bool everyPlace = true;             // false stops looking at an item's places once one of them shows every face
    std::stop_token stop;
};

struct HiddenFacesRemoved {
    long long faces = 0;     // flat faces that lost triangles, counted for every placement
    long long triangles = 0; // triangles, counted for every placement
    std::vector<std::array<Float3, 3>> walls; // the triangles that went from walls, in the world
};

// One list for each instance with one entry for each triangle of its mesh, 1 for a hidden one. An empty list is an instance
// that is not looked at. What a shared mesh loses is worked out after this.
std::vector<std::vector<char>> findHiddenFaces(const NativeScene& scene, const HiddenFacesOptions& options = {});

// Takes the hidden faces out of the meshes. A mesh placed more than once loses only what is hidden in every placement, so it
// stays shared, and one that would lose every face keeps them all.
HiddenFacesRemoved removeHiddenFaces(NativeScene& scene, const HiddenFacesOptions& options = {});

}
