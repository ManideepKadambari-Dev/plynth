#pragma once

#include "plynth/core/native/NativeFarBake.h"
#include "plynth/core/native/NativeMesh.h"
#include "plynth/core/native/NativeScene.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace plynth {

// 0.7.0. The pieces of the far version's baked picture and window glow, made on the CPU with no Blender (it replaces
// blender/plynth/exporting/far_proxy.py's Cycles bake and far_rules.py's glow rules, which it follows number for
// number). FarProxy.cpp gathers the sources and calls bakeFar; the tests call the pieces directly.
namespace nativefar {

// The rules of the window glow (far_rules.py). Points are in the building's own axes, in metres.
inline constexpr double kRoomWidth = 4.0;
inline constexpr double kRoomHeight = 3.0;
inline constexpr double kMinSideways = 0.3;
inline constexpr int kDirections = 64;
inline constexpr double kWindowGap = 0.25;
inline constexpr double kInsideStep = 0.35;
inline constexpr double kStoreyReach = 4.0;
inline constexpr int kMaxRooms = 96;

struct P3 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

// Which of the 64 directions a normal faces, or -1 when it faces no wall (a roof or a floor).
int sideOf(P3 normal);

// The lit value of a window from 0 up to but not including 1, or a negative number when its face is no wall.
double windowValue(P3 position, P3 normal);

// The value of a room cell on a side: the master's integer hash in 32 bits.
double cellHash(int cellX, int cellY, int side);

// A room of the building: the id of its floor object, the height of its floor and its floor's triangles in plan.
struct Room {
    std::string id;
    double z = 0.0;
    std::vector<std::array<std::array<double, 2>, 3>> triangles;
};

// The rooms and the room ids in index order (sorted, each once).
struct RoomTable {
    std::vector<Room> rooms;
    std::vector<std::string> order;
};
RoomTable makeRoomTable(std::vector<Room> rooms);

// The rooms of a building from the room floors of its scene, in world space.
RoomTable roomTableOf(const NativeScene& scene);

// The room index (1 and up, 0 for none) of a window from the middle of its bounds and its outward normal.
int roomIndex(const RoomTable& table, P3 centre, P3 normal);

// A pane group: every corner of the faces of one touching group of glass faces and the normal of its biggest face.
struct Pane {
    std::vector<P3> points;
    P3 normal;
};

// What a window gives its pixels: red the lit value, green 1, blue the room index over 255. A pane that faces no wall
// has no value.
struct WindowMark {
    bool window = false;
    double value = 0.0;
    int room = 0;
};

// The mark of each pane group. Panes that face the same side out from the middle and come within the window gap of
// each other are one window. rooms may be null.
std::vector<WindowMark> windowMarks(const std::vector<Pane>& panes, P3 middle, const RoomTable* rooms);

// The groups of faces that touch each other, from the corner numbers of each face (equal places have the same
// number).
std::vector<std::vector<std::size_t>> faceGroups(const std::vector<std::array<std::uint32_t, 3>>& faceCorners);

// The base colour of one material: a flat linear colour times a picture, when it has one.
struct BakeMaterial {
    std::array<float, 3> colour{0.8f, 0.8f, 0.8f};
    std::filesystem::path texture;
    std::string name;  // for reports
};

// One triangle of the full detail surface the picture is taken from.
struct SourceTri {
    Float3 p[3];
    Float2 uv[3];
    std::int32_t material = 0;  // index into BakeRequest::materials
    std::int32_t mark = -1;     // index into BakeRequest::marks, -1 for a face that is not window glass
};

struct BakeRequest {
    const std::vector<SourceTri>* sources = nullptr;
    std::vector<BakeMaterial> materials;
    std::vector<WindowMark> marks;
    bool wantGlow = false;
    // The far triangles: a point list and the indices of its triangles, anticlockwise seen from outside.
    std::vector<Float3> positions;
    std::vector<std::uint32_t> indices;
    int size = 1024;
    double reach = 0.1;         // metres a ray looks past the far surface
    double cage = 0.1;          // metres a ray starts outside the far surface
    int margin = 4;             // pixels the colour is spread past each shape
    std::int32_t backMaterial = -1; // the dark back of an opening: a hit on it looks again from farther out for a door or glass in front
    double farCage = 0.6;       // metres that second look starts outside the far surface
};

struct BakeResult {
    bool ok = false;
    std::string warning;
    // The unwrapped far mesh: its own corners, with a UV set that covers the picture (v down, as glTF).
    std::vector<Float3> positions;
    std::vector<Float3> normals;
    std::vector<Float2> uvs;
    std::vector<std::uint32_t> indices;
    NativeFarImage colour;
    NativeFarImage glow;
    bool hasGlow = false;
    double unwrapMs = 0.0;
    double bakeMs = 0.0;
};

// Which triangles can be seen from outside the building: from one of four points of a triangle a ray straight out along its
// normal gets away without meeting another triangle. The inside faces of walls and the tops of ceilings
// under a roof are not.
std::vector<char> visibleFromOutside(const std::vector<SourceTri>& tris);

// The same question for a building whose parts repeat, such as one detailed door used on every floor. A mesh used many
// times is held once, so a tower does not need the memory of every copy.
class OpenView {
public:
    struct Place {
        const NativeMesh* mesh = nullptr;
        NativeMatrix transform{};
    };
    // Says which triangles count as gone and block nothing.
    using Ignored = std::function<bool(const std::array<Float3, 3>&)>;

    OpenView(const std::vector<Place>& places, const std::vector<std::array<Float3, 3>>& extra, Ignored ignored);
    ~OpenView();
    OpenView(const OpenView&) = delete;
    OpenView& operator=(const OpenView&) = delete;

    // Whether a triangle, given in the world and anticlockwise seen from its front, can be seen from outside.
    bool sees(const std::array<Float3, 3>& triangle) const;

    // The same question for a viewer who may stand anywhere, not only straight in front: true when a ray in any of many
    // directions gets away from some point of the triangle. It also finds the walls of a courtyard and the underside of a
    // balcony, which sees misses.
    // alsoBlocked may stop more rays, each given by its start and its direction.
    using Stops = std::function<bool(const std::array<double, 3>& from, const std::array<double, 3>& way)>;
    bool seesFromAnywhere(const std::array<Float3, 3>& triangle, const Stops& alsoBlocked = {}) const;

    // Whether nothing is in the way from a point along a direction of length 1, for a length in metres.
    bool open(const std::array<double, 3>& from, const std::array<double, 3>& way, double length) const;

    // A triangle of a mesh where its place puts it.
    static std::array<Float3, 3> placed(const NativeMesh& mesh, const NativeMatrix& transform, std::size_t triangle);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Unwraps the far triangles into one picture and bakes the sources into it.
BakeResult bakeFar(const BakeRequest& request);

// Reads the base colour of materials: the flat colour times the picture, the picture read at the mip level that fits the
// size of a pixel on the surface. Safe to use from many threads.
class ColourSampler {
public:
    explicit ColourSampler(std::vector<BakeMaterial> materials);
    ~ColourSampler();
    ColourSampler(const ColourSampler&) = delete;
    ColourSampler& operator=(const ColourSampler&) = delete;

    // The linear colour of a material at (u, v). metresPerPixel is the size of one pixel on the surface and uvPerMetre
    // how fast the UV runs over it.
    std::array<float, 3> colour(std::int32_t material, float u, float v, float metresPerPixel, float uvPerMetre) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// A linear colour as it is saved (sRGB) and back.
std::uint8_t encodeSrgb(float linear);
float decodeSrgb(std::uint8_t value);

}

}
