#pragma once

#include "plynth/core/native/NativeMesh.h"

#include <functional>

// Mesh clean up shared by the native build steps: welding vertices that agree on everything, healing T junctions and
// smooth normals for chosen triangles.
namespace plynth::nativeweld {

// Merges vertices that agree on position, normal, tangent, colour layers and every UV set, so the mesh changes in size but never in shape:
// hard edges and UV seams stay split because their vertices differ. Triangle order, submeshes and LOD levels keep their
// meaning (LOD indices are renumbered with the rest).
void weldVertices(NativeMesh& mesh);

// Closes the cracks a join leaves: a vertex that lies on the open edge of a triangle (an edge no other triangle shares) splits
// that triangle there, with the new corner's normal and UVs worked out along the edge. Positions are compared to tolerance
// metres. Returns true when no open edge is left.
bool healTJunctions(NativeMesh& mesh, double tolerance = 1e-5);

// Sets the normals of the chosen triangles to the average of the chosen triangles that meet at the same place and whose
// normals are within angleRadians of their own, weighted by area, so a curved surface shades smooth and a sharp edge stays
// sharp.
void smoothNormals(NativeMesh& mesh, const std::function<bool(std::size_t triangle)>& chosen, double angleRadians);

// True when every edge of the triangles is shared by exactly two of them (positions compared to tolerance).
bool isClosed(const NativeMesh& mesh, double tolerance = 1e-5);

}
