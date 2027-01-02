#pragma once

#include "NativeLods.h"

#include <filesystem>
#include <cstdint>
#include <string>
#include <vector>

namespace plynth {

// 0.7.0. The baked picture and the window glow of the far version, made on the CPU with no Blender. The far version
// of makeNativeFarMesh (NativeLods.h) unwraps the simplified mesh into one picture and fills these.

// A picture of size by size pixels, three bytes a pixel (red, green, blue), rows from the top.
struct NativeFarImage {
    int size = 0;
    std::vector<std::uint8_t> rgb;
};

struct NativeFarBake {
    bool done = false;                  // the far mesh carries the unwrap and the pictures are filled
    std::string warning;                // why the bake was left out, when it was
    std::string material;               // the far mesh's one material and slot, "<stem>_Far"
    NativeFarImage colour;              // the base colour, sRGB
    NativeFarImage glow;                // red the lit value, green 1 on window glass, blue the room index over 255; linear
    bool hasGlow = false;               // the building has window glass
    long long sourceTriangles = 0;      // the triangles of everything the far mesh was made from
    double unwrapMs = 0.0;
    double bakeMs = 0.0;
    std::filesystem::path seenFile;     // where to keep which triangles can be seen from outside, empty to keep nothing
};

// The names of the files of a far version: "<stem>_Far_BaseColor.png" and "<stem>_Far_Glow.png", the names the
// Blender export gave them.
std::string farColourFileName(const std::string& stem);
std::string farGlowFileName(const std::string& stem);

// The key and slot of the one material a far version with a picture has: "<stem>_Far". The engine side makes that
// material from the pictures itself, so a link lists it neither in the materials file nor in the bundle.
std::string farMaterialKey(const std::string& stem);

// As makeNativeFarMesh, and when bake is given the far mesh is unwrapped into one picture with one material slot
// (bake->material) and the pictures are baked from the full detail surface it was made from. A bake that cannot be
// made leaves the mesh as makeNativeFarMesh gives it and says why in bake->warning.
long long makeNativeFarMesh(NativeScene& scene, const BuildPlan* plan, const NativeExportShaping& shaping, NativeFarBake* bake);

}
