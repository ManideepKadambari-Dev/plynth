#pragma once

#include "plynth/core/BuildParts.h"
#include "plynth/core/native/NativeMesh.h"

#include <string>
#include <utility>
#include <vector>

namespace plynth::nativesteps {

// What the native build makes of a shell building (a part with a PartShell): the closed solid of its type with every opening
// cut through it and framed, windows glazed, UVs in metres and smooth shading on the curved types, in world coordinates.
struct ShellMesh {
    NativeMesh mesh;
    std::vector<std::vector<Vec3>> hulls;                      // convex hull point sets for collision, world coordinates
    std::vector<std::pair<std::string, std::string>> warnings; // problem code and message
};

// Builds the shell of a part. False with a plain reason in why when it cannot be built (an unknown shell type).
bool buildShellMesh(const BuildPart& part, ShellMesh& out, std::string& why);

}
