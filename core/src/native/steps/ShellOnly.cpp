#include "ShellOnly.h"

#include "ExportState.h"
#include "FarBake.h"
#include "MeshCut.h"
#include "Zones.h"

#include "../ConvertSupport.h"
#include "../NativeGeometry.h"

#include "plynth/core/BuildJob.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/native/NativeBuild.h"
#include "plynth/core/native/SceneMaterials.h"

#include "Sha1.h"

#include <oneapi/tbb/blocked_range.h>
#include <oneapi/tbb/parallel_for.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <set>
#include <tuple>

namespace plynth {

namespace fs = std::filesystem;

namespace nativeshell {

namespace {

using Point = std::array<double, 3>;

constexpr int kShellOrder = 45;            // after the room pictures, the hidden faces and the collision shapes of leaves
constexpr std::size_t kLibrarySamples = 256; // the triangles of a library asset that are looked at
constexpr double kUndersideHeight = 0.05;  // metres above the lowest point where a face looking down stands on the ground
constexpr double kUndersideNormal = -0.9;
constexpr double kBehind = 0.02;           // metres between a door or window and its back plane
constexpr double kPastEdge = 0.1;          // metres a closed opening reaches past its leaves, over the gaps round and under them
constexpr double kUnderFloor = 0.02;       // metres under a floor's surface where the ground or the slab is closed
constexpr double kSameWay = 0.85;          // the cosine between normals that look the same way
constexpr double kSmallPart = 0.25;        // a way with less than this share of the largest one's area gets no plane
constexpr double kCellEdge = 0.004;        // the share of a picture left out at its edges, so no neighbour shows
constexpr double kPaneEdge = 0.04;         // metres: a narrower glass triangle is the edge of a pane
constexpr double kClearBehind = 0.4;       // metres without anything solid behind a pane that has a room behind it
constexpr double kPastPane = 0.2;          // metres behind the front of a pane where the air behind it starts
constexpr double kDeepest = 12.0;          // metres looked into the space behind a pane
constexpr double kMostOpen = 0.06;         // the share of ways out of a space that still counts as an inside
constexpr double kMullionGap = 0.3;        // metres between panes that share a back plane
constexpr double kPictureWidth = 4.0;      // metres of glass behind one plane when no room pictures say how wide a room is

Point minus(const Point& a, const Point& b)
{
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

Point crossOf(const Point& a, const Point& b)
{
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

double dotOf(const Point& a, const Point& b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

double lengthOf(const Point& a)
{
    return std::sqrt(dotOf(a, a));
}

Point scaled(const Point& a, double by)
{
    return {a[0] * by, a[1] * by, a[2] * by};
}

// The plane behind some faces for a viewer the normal points at, and how deep the faces are.
Backing backingFor(const std::vector<const OutsideFace*>& faces, const Point& normal, double& thickness)
{
    Backing out;
    out.normal = normal;
    const Point flat = crossOf({0.0, 0.0, 1.0}, normal);
    const double length = lengthOf(flat);
    out.across = length > 1e-6 ? scaled(flat, 1.0 / length) : Point{1.0, 0.0, 0.0};
    out.up = crossOf(normal, out.across);
    double nearest = -1e300;
    out.depth = out.left = out.bottom = 1e300;
    out.right = out.top = -1e300;
    for (const OutsideFace* face : faces) {
        for (const Point& p : *face) {
            out.depth = std::min(out.depth, dotOf(p, normal));
            nearest = std::max(nearest, dotOf(p, normal));
            out.left = std::min(out.left, dotOf(p, out.across));
            out.right = std::max(out.right, dotOf(p, out.across));
            out.bottom = std::min(out.bottom, dotOf(p, out.up));
            out.top = std::max(out.top, dotOf(p, out.up));
        }
    }
    thickness = nearest - out.depth;
    out.depth -= kBehind;
    return out;
}

// True for a light, marker or line that belongs to a room.
bool insideRoom(const AssemblyComponent& component)
{
    bool outside = false;
    bool inside = false;
    for (const std::string& tag : component.tags) {
        if (tag == "Room:Outside") outside = true;
        else if (tag.rfind("Room:", 0) == 0) inside = true;
    }
    return inside || (component.kind == AssemblyComponentKind::Light && !outside);
}

// Drops the meshes nothing shows and joins those that became the same.
void tidyMeshes(NativeScene& scene)
{
    constexpr std::size_t none = static_cast<std::size_t>(-1);
    std::vector<std::size_t> place(scene.meshes.size(), none);
    std::map<std::string, std::size_t> byHash;
    std::vector<NativeMesh> kept;
    for (NativeInstance& inst : scene.instances) {
        std::size_t& at = place[inst.mesh];
        if (at == none) {
            NativeMesh& mesh = scene.meshes[inst.mesh];
            const auto known = mesh.hash.empty() ? byHash.end() : byHash.find(mesh.hash);
            if (known != byHash.end()) {
                at = known->second;
            } else {
                at = kept.size();
                if (!mesh.hash.empty()) byHash.emplace(mesh.hash, at);
                kept.push_back(std::move(mesh));
            }
        }
        inst.mesh = at;
    }
    scene.meshes = std::move(kept);
}

// Drops the materials no face shows, so none of their pictures is copied.
void tidyMaterials(NativeScene& scene)
{
    std::vector<char> used(scene.materials.size(), 0);
    {
        const SceneMaterials shown(scene);
        for (const NativeInstance& inst : scene.instances) {
            const NativeMesh& mesh = scene.meshes[inst.mesh];
            for (std::size_t s = 0; s < mesh.submeshes.size(); ++s) {
                const std::size_t at = shown.ofInstance(inst, mesh, s);
                if (at != SceneMaterials::kNone) used[at] = 1;
            }
        }
    }
    std::vector<NativeMaterial> kept;
    std::set<std::string> keys;
    for (std::size_t m = 0; m < used.size(); ++m) {
        if (!used[m]) continue;
        keys.insert(scene.materials[m].key);
        kept.push_back(std::move(scene.materials[m]));
    }
    scene.materials = std::move(kept);
    std::erase_if(scene.glow, [&](const AssemblyGlow& glow) { return keys.count(glow.material) == 0; });
}

// What one placement shows to a viewer outside.
struct Seen {
    bool any = false;
    std::vector<char> triangles; // one entry for each triangle; empty for a library asset, which is never cut
    std::vector<OutsideFace> faces; // of a door or window only
};

// Adds the faces that lie in one plane with a seen face and share an edge with it. Only a strip of the side of a window hole
// shows before the glass, which the points looked from can miss on one half of a flat face.
void addOtherHalves(const NativeMesh& mesh, std::vector<char>& seen)
{
    using Corner = std::tuple<long long, long long, long long>;
    const std::size_t count = mesh.indices.size() / 3;
    std::vector<std::array<Corner, 3>> corners(count);
    std::vector<Point> normals(count);
    std::map<std::pair<Corner, Corner>, std::vector<std::size_t>> edges;
    const auto edgeOf = [&](std::size_t t, std::size_t k) { return std::minmax(corners[t][k], corners[t][(k + 1) % 3]); };
    for (std::size_t t = 0; t < count; ++t) {
        std::array<Point, 3> p;
        for (std::size_t k = 0; k < 3; ++k) {
            const Float3& v = mesh.positions[mesh.indices[t * 3 + k]];
            p[k] = Point{v.x, v.y, v.z};
            corners[t][k] = {std::llround(p[k][0] * 1e4), std::llround(p[k][1] * 1e4), std::llround(p[k][2] * 1e4)};
        }
        const Point n = crossOf(minus(p[1], p[0]), minus(p[2], p[0]));
        normals[t] = scaled(n, 1.0 / std::max(lengthOf(n), 1e-14));
        if (!seen[t]) continue;
        for (std::size_t k = 0; k < 3; ++k) edges[edgeOf(t, k)].push_back(t);
    }
    std::vector<char> more = seen;
    for (std::size_t t = 0; t < count; ++t) {
        for (std::size_t k = 0; k < 3 && !more[t]; ++k) {
            const auto found = edges.find(edgeOf(t, k));
            if (found == edges.end()) continue;
            more[t] = std::any_of(found->second.begin(), found->second.end(), [&](std::size_t u) { return dotOf(normals[t], normals[u]) > 0.9999; }) ? 1 : 0;
        }
    }
    seen = std::move(more);
}

// Looks at every triangle of a placement, or at some of them for a library asset. closed marks the panes already known to
// face outside and may be empty. alsoBlocked may stop more rays.
Seen lookAt(const nativefar::OpenView& view, const NativeMesh& mesh, const NativeInstance& inst, double lowest, const std::vector<char>& closed,
            const nativefar::OpenView::Stops& alsoBlocked = {})
{
    Seen out;
    const std::size_t count = mesh.indices.size() / 3;
    const bool bothSides = inst.kind == "floor" || inst.kind == "ceiling";
    const bool opening = inst.kind == "door" || inst.kind == "window";
    const std::size_t step = inst.library ? std::max<std::size_t>(1, count / kLibrarySamples) : 1;
    std::vector<char> seen(count, 0);
    tbb::parallel_for(tbb::blocked_range<std::size_t>(0, (count + step - 1) / step, 64), [&](const tbb::blocked_range<std::size_t>& range) {
        for (std::size_t k = range.begin(); k < range.end(); ++k) {
            const std::size_t t = k * step;
            const std::array<Float3, 3> p = nativefar::OpenView::placed(mesh, inst.transform, t);
            const double top = std::max({p[0].z, p[1].z, p[2].z});
            const Point normal = crossOf(minus({p[1].x, p[1].y, p[1].z}, {p[0].x, p[0].y, p[0].z}), minus({p[2].x, p[2].y, p[2].z}, {p[0].x, p[0].y, p[0].z}));
            const double length = lengthOf(normal);
            if (length < 1e-14) continue;
            // What the building stands on is never seen.
            const bool grounded = top < lowest + kUndersideHeight;
            if (!(grounded && normal[2] / length < kUndersideNormal) && view.seesFromAnywhere(p, alsoBlocked)) seen[t] = 1;
            else if (bothSides && !(grounded && normal[2] / length > -kUndersideNormal) && view.seesFromAnywhere({p[0], p[2], p[1]}, alsoBlocked)) seen[t] = 1;
        }
    });
    for (std::size_t t = 0; t < closed.size(); ++t) {
        if (closed[t]) seen[t] = 1;
    }
    out.any = std::any_of(seen.begin(), seen.end(), [](char c) { return c != 0; });
    if (!out.any) return out;
    if (!inst.library) addOtherHalves(mesh, seen);
    if (opening) {
        std::vector<Point> ways;
        const auto faceAt = [&](std::size_t t) {
            const std::array<Float3, 3> p = nativefar::OpenView::placed(mesh, inst.transform, t);
            return OutsideFace{Point{p[0].x, p[0].y, p[0].z}, Point{p[1].x, p[1].y, p[1].z}, Point{p[2].x, p[2].y, p[2].z}};
        };
        for (std::size_t t = 0; t < count; ++t) {
            if (!seen[t]) continue;
            out.faces.push_back(faceAt(t));
            if (!inst.library) continue;
            const Point n = crossOf(minus(out.faces.back()[1], out.faces.back()[0]), minus(out.faces.back()[2], out.faces.back()[0]));
            const Point unit = scaled(n, 1.0 / std::max(lengthOf(n), 1e-14));
            if (std::none_of(ways.begin(), ways.end(), [&](const Point& w) { return dotOf(w, unit) > kSameWay; })) ways.push_back(unit);
        }
        // The looked at triangles of an asset tell which way it faces, and every triangle that faces so tells its size.
        for (std::size_t t = 0; t < count && inst.library; ++t) {
            if (seen[t]) continue;
            const OutsideFace face = faceAt(t);
            const Point n = crossOf(minus(face[1], face[0]), minus(face[2], face[0]));
            const double length = lengthOf(n);
            if (length > 1e-14 && std::any_of(ways.begin(), ways.end(), [&](const Point& w) { return dotOf(w, n) > kSameWay * length; })) out.faces.push_back(face);
        }
    }
    if (!inst.library) out.triangles = std::move(seen);
    return out;
}

// Where a back plane lies in the picture of the rooms: a part of one room as large as the window.
std::array<Float2, 4> pictureCorners(const Backing& plane, const ExportInteriors& rooms, std::size_t cell, double floorLevel)
{
    const double width = std::clamp((plane.right - plane.left) / std::max(rooms.roomSize[0], 0.5), 0.15, 1.0);
    const double height = std::max(rooms.roomSize[1], 0.5);
    double low = 0.0;
    double high = 1.0;
    if (std::fabs(plane.normal[2]) < 0.5) {
        low = std::clamp((plane.bottom - floorLevel) / height, 0.0, 1.0);
        high = std::clamp((plane.top - floorLevel) / height, 0.0, 1.0);
    }
    if (high - low < 0.1) {
        low = 0.0;
        high = 1.0;
    }
    const double column = static_cast<double>(cell % static_cast<std::size_t>(rooms.columns));
    const double row = static_cast<double>(cell / static_cast<std::size_t>(rooms.columns));
    const auto at = [&](double u, double v) {
        return Float2{static_cast<float>((column + std::clamp(u, kCellEdge, 1.0 - kCellEdge)) / rooms.columns),
                      static_cast<float>((row + std::clamp(1.0 - v, kCellEdge, 1.0 - kCellEdge)) / rooms.rows)};
    };
    const double from = 0.5 - width / 2.0;
    const double to = 0.5 + width / 2.0;
    return {at(from, low), at(to, low), at(to, high), at(from, high)};
}

// The letters and digits of a floor id, for an object name.
std::string wordOf(const Id& id)
{
    std::string out;
    for (const char c : id) out.push_back(std::isalnum(static_cast<unsigned char>(c)) ? c : '_');
    return out;
}

using FacesByPart = std::map<std::pair<Id, std::string>, std::vector<OutsideFace>>;

// The normal of a face with a length of 1.
Point normalOf(const OutsideFace& face)
{
    const Point n = crossOf(minus(face[1], face[0]), minus(face[2], face[0]));
    return scaled(n, 1.0 / std::max(lengthOf(n), 1e-14));
}

// A back plane of fixed glass: the whole rectangle, or only the faces given when the pane has another shape.
struct PanePlane {
    Backing plane;
    std::vector<OutsideFace> faces;
};

// Puts the faces that share a corner together.
std::vector<std::vector<const OutsideFace*>> panesOf(const std::vector<const OutsideFace*>& faces)
{
    std::map<std::tuple<long long, long long, long long>, std::size_t> byCorner;
    std::vector<std::size_t> parent(faces.size());
    for (std::size_t i = 0; i < parent.size(); ++i) parent[i] = i;
    const auto rootOf = [&](std::size_t i) {
        while (parent[i] != i) i = parent[i] = parent[parent[i]];
        return i;
    };
    for (std::size_t i = 0; i < faces.size(); ++i) {
        for (const Point& p : *faces[i]) {
            const auto key = std::make_tuple(std::llround(p[0] * 1e3), std::llround(p[1] * 1e3), std::llround(p[2] * 1e3));
            const auto [found, fresh] = byCorner.emplace(key, i);
            if (!fresh) parent[rootOf(i)] = rootOf(found->second);
        }
    }
    std::map<std::size_t, std::vector<const OutsideFace*>> groups;
    for (std::size_t i = 0; i < faces.size(); ++i) groups[rootOf(i)].push_back(faces[i]);
    std::vector<std::vector<const OutsideFace*>> out;
    for (auto& [root, group] : groups) out.push_back(std::move(group));
    return out;
}

// Joins rectangles that lie beside each other, first up and then across, until they are as wide as a room. A wider one is
// cut into pieces, so the picture on it is not stretched.
void joinPanes(std::vector<Backing>& panes, double widest)
{
    constexpr double same = 0.01;
    const auto match = [](double a, double b) { return std::fabs(a - b) < same; };
    std::vector<Backing> columns;
    std::sort(panes.begin(), panes.end(), [](const Backing& a, const Backing& b) { return std::tie(a.bottom, a.left) < std::tie(b.bottom, b.left); });
    for (const Backing& pane : panes) {
        const auto under = std::find_if(columns.begin(), columns.end(), [&](const Backing& c) {
            return match(c.left, pane.left) && match(c.right, pane.right) && pane.bottom > c.top - same && pane.bottom - c.top < kMullionGap &&
                   pane.top - c.bottom < widest;
        });
        if (under == columns.end()) columns.push_back(pane);
        else under->top = std::max(under->top, pane.top);
    }
    std::vector<Backing> rows;
    std::sort(columns.begin(), columns.end(), [](const Backing& a, const Backing& b) { return std::tie(a.left, a.bottom) < std::tie(b.left, b.bottom); });
    for (const Backing& column : columns) {
        const auto beside = std::find_if(rows.begin(), rows.end(), [&](const Backing& r) {
            return match(r.bottom, column.bottom) && match(r.top, column.top) && column.left > r.right - same && column.left - r.right < kMullionGap &&
                   column.right - r.left <= widest + same;
        });
        if (beside == rows.end()) rows.push_back(column);
        else beside->right = std::max(beside->right, column.right);
    }
    panes.clear();
    for (const Backing& row : rows) {
        const int pieces = std::max(1, static_cast<int>(std::ceil((row.right - row.left) / widest - same)));
        const double step = (row.right - row.left) / pieces;
        for (int i = 0; i < pieces; ++i) {
            Backing piece = row;
            piece.left = row.left + step * i;
            piece.right = row.left + step * (i + 1);
            panes.push_back(piece);
        }
    }
}

// The planes behind the outside faces of the fixed glass of one part. Nothing but glass is covered, as a door beside it may
// stand farther back.
std::vector<PanePlane> planesBehind(const std::vector<OutsideFace>& faces, double widest)
{
    struct Sheet {
        Point normal{};
        double depth = 0.0;
        std::vector<const OutsideFace*> faces;
    };
    std::vector<Sheet> sheets;
    for (const OutsideFace& face : faces) {
        const Point normal = normalOf(face);
        const double depth = dotOf(face[0], normal);
        auto sheet = std::find_if(sheets.begin(), sheets.end(), [&](const Sheet& s) { return dotOf(s.normal, normal) > 0.9999 && std::fabs(s.depth - depth) < 0.01; });
        if (sheet == sheets.end()) sheet = sheets.insert(sheets.end(), Sheet{normal, depth, {}});
        sheet->faces.push_back(&face);
    }
    std::vector<PanePlane> out;
    for (const Sheet& sheet : sheets) {
        std::vector<Backing> whole;
        for (const std::vector<const OutsideFace*>& pane : panesOf(sheet.faces)) {
            double thickness = 0.0;
            const Backing plane = backingFor(pane, sheet.normal, thickness);
            double area = 0.0;
            for (const OutsideFace* face : pane) area += lengthOf(crossOf(minus((*face)[1], (*face)[0]), minus((*face)[2], (*face)[0]))) / 2.0;
            if (area > 0.98 * (plane.right - plane.left) * (plane.top - plane.bottom)) {
                whole.push_back(plane);
                continue;
            }
            PanePlane shaped{plane, {}};
            for (const OutsideFace* face : pane) shaped.faces.push_back(*face);
            out.push_back(std::move(shaped));
        }
        joinPanes(whole, widest);
        for (const Backing& plane : whole) out.push_back({plane, {}});
    }
    return out;
}

// Fixed glass of the building: which triangles of each placement close an inside, and what else of it blocks the view.
struct FixedGlass {
    std::vector<std::vector<char>> closed;         // by placement; empty for one without such a pane
    std::vector<char> apart;                       // by placement: 1 when only some of its faces block the view
    std::vector<std::array<Float3, 3>> blocking;   // the faces of those that do
    std::vector<nativefar::OpenView::Place> parts; // what belongs to such glass and blocks whole, such as the mullions
    FacesByPart behind;                            // the panes that need a back plane, looking out
};

// True for something that may hold fixed glass. Doors and windows have a rule of their own.
bool mayBeGlazed(const NativeInstance& inst)
{
    for (const char* other : {"door", "window", "item", "dressing", "far", "decal", "light", "light_fixture", "ceiling_fixture"}) {
        if (inst.kind == other) return false;
    }
    return inst.group != "far";
}

// Directions spread evenly over the whole sphere.
const std::vector<Point>& allWays()
{
    static const std::vector<Point> ways = [] {
        constexpr int count = 48;
        const double golden = 3.14159265358979323846 * (3.0 - std::sqrt(5.0));
        std::vector<Point> out;
        for (int i = 0; i < count; ++i) {
            const double z = 1.0 - (2.0 * i + 1.0) / count;
            const double r = std::sqrt(1.0 - z * z);
            out.push_back({r * std::cos(golden * i), r * std::sin(golden * i), z});
        }
        return out;
    }();
    return ways;
}

// Whether the space behind a pane is an inside: nothing solid stands right behind the glass, and from points in that space
// hardly any way leads out. Behind a railing, a canopy or a garden screen many do. The ground closes the space below.
bool closesInside(const nativefar::OpenView& solid, const nativefar::OpenView& all, const OutsideFace& face, double lowest)
{
    const Point normal = normalOf(face);
    const Point back = scaled(normal, -1.0);
    const auto along = [](const Point& p, const Point& way, double by) { return Point{p[0] + way[0] * by, p[1] + way[1] * by, p[2] + way[2] * by}; };
    int asked = 0;
    int out = 0;
    for (const std::array<double, 3>& w : {std::array<double, 3>{0.34, 0.33, 0.33}, std::array<double, 3>{0.7, 0.15, 0.15}, std::array<double, 3>{0.15, 0.15, 0.7}}) {
        Point p{};
        for (std::size_t a = 0; a < 3; ++a) p[a] = w[0] * face[0][a] + w[1] * face[1][a] + w[2] * face[2][a];
        if (!solid.open(along(p, back, 0.002), back, kClearBehind)) continue;
        const Point start = along(p, back, kPastPane);
        for (const Point& way : allWays()) {
            if (dotOf(way, back) < 0.3) continue;
            double reach = kDeepest;
            if (way[2] < -1e-3) reach = std::min(reach, std::max(0.0, (start[2] - lowest) / -way[2]));
            if (!all.open(start, way, reach)) {
                double free = 0.0;
                for (int i = 0; i < 6; ++i) {
                    const double middle = (free + reach) / 2.0;
                    (all.open(start, way, middle) ? free : reach) = middle;
                }
                reach = free;
            }
            const Point from = along(start, way, reach / 2.0);
            for (const Point& leave : allWays()) {
                if (leave[2] < -0.05) continue;
                ++asked;
                if (all.open(from, leave, 1e5)) ++out;
            }
        }
    }
    return asked > 0 && out <= kMostOpen * asked;
}

// Finds the fixed glass that stands between the outside and an inside.
FixedGlass fixedGlass(const NativeScene& scene, bool link, double lowest)
{
    FixedGlass out;
    out.closed.resize(scene.instances.size());
    out.apart.resize(scene.instances.size(), 0);
    const SceneMaterials shown(scene);
    // By placement, for one that has glass: 1 for a glass triangle, 2 for the edge of a pane.
    std::vector<std::vector<char>> clear(scene.instances.size());
    std::set<std::pair<Id, std::string>> glazed;
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        const NativeInstance& inst = scene.instances[i];
        if (inst.mesh >= scene.meshes.size() || !mayBeGlazed(inst)) continue;
        const NativeMesh& mesh = scene.meshes[inst.mesh];
        for (std::size_t s = 0; s < mesh.submeshes.size(); ++s) {
            if (!shown.seesThrough(shown.ofInstance(inst, mesh, s))) continue;
            clear[i].resize(mesh.indices.size() / 3, 0);
            const NativeSubmesh& sub = mesh.submeshes[s];
            for (std::uint32_t at = sub.firstIndex; at + 2 < sub.firstIndex + sub.indexCount; at += 3) clear[i][at / 3] = 1;
        }
        if (clear[i].empty()) continue;
        if (!inst.library) out.apart[i] = 1;
        if (!inst.id.empty()) glazed.insert({inst.floor, inst.id});
    }
    if (std::all_of(clear.begin(), clear.end(), [](const std::vector<char>& c) { return c.empty(); })) return out;

    // What is solid, and the same with every pane closed.
    std::vector<nativefar::OpenView::Place> solidPlaces;
    std::vector<nativefar::OpenView::Place> allPlaces;
    std::vector<std::array<Float3, 3>> opaque;
    std::vector<std::array<Float3, 3>> every;
    const auto belongs = [&](const NativeInstance& inst) { return mayBeGlazed(inst) && !inst.id.empty() && glazed.count({inst.floor, inst.id}) != 0; };
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        const NativeInstance& inst = scene.instances[i];
        if (inst.mesh >= scene.meshes.size() || inst.group == "far") continue;
        const NativeMesh& mesh = scene.meshes[inst.mesh];
        if (out.apart[i]) {
            for (std::size_t t = 0; t < clear[i].size(); ++t) {
                every.push_back(nativefar::OpenView::placed(mesh, inst.transform, t));
                if (!clear[i][t]) opaque.push_back(every.back());
            }
            continue;
        }
        const bool always = nativezone::blocksView(inst.kind);
        if (!always && clear[i].empty() && !belongs(inst)) continue;
        allPlaces.push_back({&mesh, inst.transform});
        if (always || clear[i].empty()) solidPlaces.push_back(allPlaces.back());
    }
    const nativefar::OpenView solid(solidPlaces, opaque, {});
    const nativefar::OpenView all(allPlaces, every, {});
    std::vector<std::vector<OutsideFace>> faces(scene.instances.size());
    tbb::parallel_for(std::size_t(0), scene.instances.size(), [&](std::size_t i) {
        if (clear[i].empty()) return;
        const NativeInstance& inst = scene.instances[i];
        const NativeMesh& mesh = scene.meshes[inst.mesh];
        std::vector<char> closes(clear[i].size(), 0);
        std::vector<OutsideFace> looking(clear[i].size());
        tbb::parallel_for(std::size_t(0), clear[i].size(), [&](std::size_t t) {
            if (!clear[i][t]) return;
            const std::array<Float3, 3> p = nativefar::OpenView::placed(mesh, inst.transform, t);
            // A pane without thickness may look either way.
            for (const std::array<Float3, 3>& q : {p, std::array<Float3, 3>{p[0], p[2], p[1]}}) {
                const OutsideFace face{Point{q[0].x, q[0].y, q[0].z}, Point{q[1].x, q[1].y, q[1].z}, Point{q[2].x, q[2].y, q[2].z}};
                const double longest = std::max({lengthOf(minus(face[1], face[0])), lengthOf(minus(face[2], face[1])), lengthOf(minus(face[0], face[2]))});
                const double twice = lengthOf(crossOf(minus(face[1], face[0]), minus(face[2], face[0])));
                if (longest < 1e-9 || twice / longest < kPaneEdge) {
                    clear[i][t] = 2;
                    return;
                }
                if (!all.seesFromAnywhere(q) || !closesInside(solid, all, face, lowest)) continue;
                closes[t] = 1;
                looking[t] = face;
                return;
            }
        });
        if (std::none_of(closes.begin(), closes.end(), [](char c) { return c != 0; })) return;
        // The other half of a pane goes with the half that was found.
        std::vector<char> both = closes;
        addOtherHalves(mesh, both);
        const std::size_t found = static_cast<std::size_t>(std::find(closes.begin(), closes.end(), 1) - closes.begin());
        const std::array<Float3, 3> first = nativefar::OpenView::placed(mesh, inst.transform, found);
        const OutsideFace asDrawn{Point{first[0].x, first[0].y, first[0].z}, Point{first[1].x, first[1].y, first[1].z}, Point{first[2].x, first[2].y, first[2].z}};
        const bool turned = dotOf(normalOf(asDrawn), normalOf(looking[found])) < 0.0;
        for (std::size_t t = 0; t < closes.size(); ++t) {
            if (!closes[t] && both[t] && clear[i][t] == 1) {
                const std::array<Float3, 3> p = nativefar::OpenView::placed(mesh, inst.transform, t);
                const Float3& b = p[turned ? 2 : 1];
                const Float3& c = p[turned ? 1 : 2];
                looking[t] = OutsideFace{Point{p[0].x, p[0].y, p[0].z}, Point{b.x, b.y, b.z}, Point{c.x, c.y, c.z}};
                closes[t] = 1;
            }
            if (closes[t]) faces[i].push_back(looking[t]);
        }
        out.closed[i] = std::move(closes);
    });

    std::set<std::pair<Id, std::string>> closing;
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        const NativeInstance& inst = scene.instances[i];
        if (!out.closed[i].empty() && !inst.id.empty()) closing.insert({inst.floor, inst.id});
    }
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        const NativeInstance& inst = scene.instances[i];
        if (inst.mesh >= scene.meshes.size() || inst.group == "far") continue;
        const NativeMesh& mesh = scene.meshes[inst.mesh];
        const bool closes = !out.closed[i].empty();
        const bool always = nativezone::blocksView(inst.kind);
        if (out.apart[i]) {
            if (!closes && !always) continue;
            for (std::size_t t = 0; t < clear[i].size(); ++t) {
                if (clear[i][t] != 1 || (closes && out.closed[i][t])) out.blocking.push_back(nativefar::OpenView::placed(mesh, inst.transform, t));
            }
        } else if (!always && (closes || (clear[i].empty() && mayBeGlazed(inst) && !inst.id.empty() && closing.count({inst.floor, inst.id}) != 0))) {
            out.parts.push_back({&mesh, inst.transform});
        }
        if (!closes) continue;
        // An engine link shows rooms in the glass of the building itself and in glass cut from an asset. An asset that is
        // nothing but glass keeps its own material there.
        const bool onlyGlass = std::all_of(clear[i].begin(), clear[i].end(), [](char c) { return c != 0; });
        if (link && !(inst.library && onlyGlass)) continue;
        std::vector<OutsideFace>& list = out.behind[{inst.floor, inst.id.empty() ? inst.object : inst.id}];
        list.insert(list.end(), faces[i].begin(), faces[i].end());
    }
    return out;
}

// The opening a part of a door or window belongs to.
std::pair<Id, std::string> openingOf(const NativeInstance& inst)
{
    return {inst.floor, inst.id.empty() ? inst.object : inst.id};
}

// The faces seen of the doors and windows, by opening.
FacesByPart openingFaces(const NativeScene& scene, const std::vector<Seen>& seen)
{
    FacesByPart out;
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        if (!seen[i].any || seen[i].faces.empty()) continue;
        std::vector<OutsideFace>& faces = out[openingOf(scene.instances[i])];
        faces.insert(faces.end(), seen[i].faces.begin(), seen[i].faces.end());
    }
    return out;
}

// A back plane that closes an opening in the view test.
struct Closure {
    std::pair<Id, std::string> opening;
    Backing plane;
};

// The closures of the openings, a little larger than their back planes, so no ray slips through a gap round a leaf or under it.
std::vector<Closure> closuresOf(const FacesByPart& openings)
{
    std::vector<Closure> out;
    for (const auto& [key, faces] : openings) {
        for (Backing plane : backingsOf(faces)) {
            plane.left -= kPastEdge;
            plane.right += kPastEdge;
            plane.bottom -= kPastEdge;
            plane.top += kPastEdge;
            out.push_back({key, plane});
        }
    }
    return out;
}

// The two triangles of a closure.
std::array<std::array<Float3, 3>, 2> trianglesOf(const Backing& plane)
{
    const auto corner = [&](double u, double v) {
        Point p{};
        for (std::size_t a = 0; a < 3; ++a) p[a] = plane.normal[a] * plane.depth + plane.across[a] * u + plane.up[a] * v;
        return Float3{static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])};
    };
    const Float3 a = corner(plane.left, plane.bottom);
    const Float3 b = corner(plane.right, plane.bottom);
    const Float3 c = corner(plane.right, plane.top);
    const Float3 d = corner(plane.left, plane.top);
    return {std::array<Float3, 3>{a, b, c}, std::array<Float3, 3>{a, c, d}};
}

// Whether a ray meets a closure.
bool meets(const Backing& plane, const Point& from, const Point& way)
{
    const double slope = dotOf(way, plane.normal);
    if (std::fabs(slope) < 1e-9) return false;
    const double t = (plane.depth - dotOf(from, plane.normal)) / slope;
    if (t <= 0.0) return false;
    const Point p{from[0] + way[0] * t, from[1] + way[1] * t, from[2] + way[2] * t};
    const double u = dotOf(p, plane.across);
    const double v = dotOf(p, plane.up);
    return u >= plane.left && u <= plane.right && v >= plane.bottom && v <= plane.top;
}

// Adds a flat polygon at a height to the faces that block the view.
void closeFlat(std::vector<std::array<Float3, 3>>& out, const std::vector<Vec2>& ring, const std::vector<std::vector<Vec2>>& openings, double z)
{
    const std::vector<Vec2> outline = nativegeo::cleanRing(ring);
    if (outline.size() < 3) return;
    std::vector<std::vector<Vec2>> holes;
    std::vector<Vec2> points = outline;
    for (const std::vector<Vec2>& opening : openings) {
        std::vector<Vec2> hole = nativegeo::cleanRing(opening);
        if (hole.size() < 3) continue;
        points.insert(points.end(), hole.begin(), hole.end());
        holes.push_back(std::move(hole));
    }
    for (const std::array<int, 3>& t : nativegeo::triangulate(outline, holes)) {
        std::array<Float3, 3> face;
        for (std::size_t k = 0; k < 3; ++k) {
            const Vec2 p = points[static_cast<std::size_t>(t[k])];
            face[k] = Float3{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(z)};
        }
        out.push_back(face);
    }
}

// The floors and slabs of a plan as faces that block the view. The lowest floor has no slab under it, so there the rooms, the
// doorways and the walls close the ground. Stair wells and other holes stay open, and every face lies inside the solid.
std::vector<std::array<Float3, 3>> closedFloors(const BuildPlan& plan)
{
    std::vector<std::array<Float3, 3>> out;
    for (const FloorBuild& floor : plan.floors) {
        for (const WorldPolygon& polygon : floor.slab.polygons) {
            closeFlat(out, polygon.outline, polygon.holes, (floor.slab.bottom + floor.slab.top) / 2.0);
        }
        for (const RoomBuild& room : floor.rooms) {
            for (const WorldPolygon& polygon : room.polygons) closeFlat(out, polygon.outline, polygon.holes, room.floorZ - kUnderFloor);
        }
        for (const OpeningBuild& opening : floor.openings) closeFlat(out, opening.threshold, {}, floor.elevation + opening.sill - kUnderFloor);
        for (const WallSolid& solid : floor.wallSolids) {
            std::vector<std::vector<Vec2>> holes;
            for (const WallRing& hole : solid.holes) holes.push_back(hole.points);
            closeFlat(out, solid.outline.points, holes, floor.elevation + solid.bottom - kUnderFloor);
        }
    }
    return out;
}

// Adds the back planes of the doors, windows and fixed glass, one mesh for each floor.
long long addBackings(NativeScene& scene, const FacesByPart& openings, const FacesByPart& panes, bool link,
                      const std::optional<ExportInteriors>& rooms)
{
    const bool pictures = rooms && rooms->rooms > 0 && rooms->columns > 0 && rooms->rows > 0;
    std::map<Id, nativecut::MeshJoin> joins;
    long long count = 0;
    const auto add = [&](const std::pair<Id, std::string>& key, const std::vector<PanePlane>& planes, bool roomEach) {
        double level = 0.0;
        for (const NativeFloor& floor : scene.floors) {
            if (floor.id == key.first) level = floor.elevation;
        }
        std::size_t number = 0;
        for (const char c : key.second) number = number * 31 + static_cast<unsigned char>(c);
        for (const PanePlane& pane : planes) {
            const Backing& plane = pane.plane;
            const auto corner = [&](double u, double v) {
                Float3 p;
                p.x = static_cast<float>(plane.normal[0] * plane.depth + plane.across[0] * u + plane.up[0] * v);
                p.y = static_cast<float>(plane.normal[1] * plane.depth + plane.across[1] * u + plane.up[1] * v);
                p.z = static_cast<float>(plane.normal[2] * plane.depth + plane.across[2] * u + plane.up[2] * v);
                return p;
            };
            const std::array<Float3, 4> q{corner(plane.left, plane.bottom), corner(plane.right, plane.bottom), corner(plane.right, plane.top),
                                          corner(plane.left, plane.top)};
            std::array<Float2, 4> uv;
            if (pictures && !link) {
                uv = pictureCorners(plane, *rooms, number % static_cast<std::size_t>(rooms->rooms), level);
            } else {
                const auto metres = [](double u, double v) { return Float2{static_cast<float>(u), static_cast<float>(v)}; };
                uv = {metres(plane.left, plane.bottom), metres(plane.right, plane.bottom), metres(plane.right, plane.top), metres(plane.left, plane.top)};
            }
            if (roomEach) ++number; // the rooms along a glass wall differ
            const Float3 normal{static_cast<float>(plane.normal[0]), static_cast<float>(plane.normal[1]), static_cast<float>(plane.normal[2])};
            for (const OutsideFace& face : pane.faces) {
                Float3 points[3];
                Float2 uvs[3];
                for (std::size_t k = 0; k < 3; ++k) {
                    const double u = dotOf(face[k], plane.across);
                    const double v = dotOf(face[k], plane.up);
                    points[k] = corner(u, v);
                    const float s = static_cast<float>((u - plane.left) / std::max(plane.right - plane.left, 1e-6));
                    const float r = static_cast<float>((v - plane.bottom) / std::max(plane.top - plane.bottom, 1e-6));
                    uvs[k] = Float2{uv[0].x + (uv[2].x - uv[0].x) * s, uv[0].y + (uv[2].y - uv[0].y) * r};
                }
                joins[key.first].addTriangle(std::string(nativezone::kBackSlot), points, normal, uvs);
            }
            ++count;
            if (!pane.faces.empty()) continue;
            for (const std::array<std::size_t, 3>& t : {std::array<std::size_t, 3>{0, 1, 2}, std::array<std::size_t, 3>{0, 2, 3}}) {
                const Float3 points[3] = {q[t[0]], q[t[1]], q[t[2]]};
                const Float2 uvs[3] = {uv[t[0]], uv[t[1]], uv[t[2]]};
                joins[key.first].addTriangle(std::string(nativezone::kBackSlot), points, normal, uvs);
            }
        }
    };
    for (const auto& [key, faces] : openings) {
        std::vector<PanePlane> planes;
        for (const Backing& plane : backingsOf(faces)) planes.push_back({plane, {}});
        add(key, planes, false);
    }
    const double widest = pictures ? std::max(rooms->roomSize[0], 1.0) : kPictureWidth;
    for (const auto& [key, faces] : panes) add(key, planesBehind(faces, widest), true);
    for (const auto& [floor, join] : joins) {
        NativeInstance inst;
        inst.object = scene.building + (floor.empty() ? std::string() : "_" + wordOf(floor)) + "_Window_Backs";
        inst.mesh = addSceneMesh(scene, join.finish((link ? "SM_" : "") + inst.object));
        inst.kind = "window";
        inst.floor = floor;
        inst.group = "shell";
        scene.instances.push_back(std::move(inst));
    }
    if (count > 0 && std::none_of(scene.materials.begin(), scene.materials.end(), [](const NativeMaterial& m) { return m.slot == nativezone::kBackSlot; })) {
        scene.materials.push_back(nativezone::backMaterial());
    }
    return count;
}

}

std::vector<Backing> backingsOf(const std::vector<OutsideFace>& faces)
{
    struct Way {
        Point normal{};
        double area = 0.0;
        std::vector<const OutsideFace*> faces;
    };
    struct Sized {
        const OutsideFace* face;
        Point normal;
        double area;
    };
    std::vector<Sized> sized;
    for (const OutsideFace& face : faces) {
        const Point n = crossOf(minus(face[1], face[0]), minus(face[2], face[0]));
        const double length = lengthOf(n);
        if (length > 1e-14) sized.push_back({&face, scaled(n, 1.0 / length), length / 2.0});
    }
    std::stable_sort(sized.begin(), sized.end(), [](const Sized& a, const Sized& b) { return a.area > b.area; });
    std::vector<Way> ways;
    for (const Sized& s : sized) {
        auto way = std::find_if(ways.begin(), ways.end(), [&](const Way& w) { return dotOf(w.normal, s.normal) > kSameWay; });
        if (way == ways.end()) way = ways.insert(ways.end(), Way{s.normal, 0.0, {}});
        way->area += s.area;
        way->faces.push_back(s.face);
    }
    double largest = 0.0;
    for (const Way& way : ways) largest = std::max(largest, way.area);
    std::vector<Backing> out;
    for (const Way& way : ways) {
        if (way.area < largest * kSmallPart) continue;
        double thickness = 0.0;
        Backing plane = backingFor(way.faces, way.normal, thickness);
        // The slats of a shutter look up while the window itself stands upright, so the upright plane wins where it fits better.
        const Point level{way.normal[0], way.normal[1], 0.0};
        const double length = lengthOf(level);
        if (length > 0.3 && std::fabs(way.normal[2]) > 1e-9) {
            double upright = 0.0;
            const Backing other = backingFor(way.faces, scaled(level, 1.0 / length), upright);
            if (upright < thickness) plane = other;
        }
        if (plane.right - plane.left > 1e-4 && plane.top - plane.bottom > 1e-4) out.push_back(plane);
    }
    return out;
}

ShellMade keepShell(NativeScene& scene, bool link, const std::optional<ExportInteriors>& rooms, const BuildPlan* plan)
{
    ShellMade made;
    const long long before = sceneTriangles(scene);
    std::vector<nativefar::OpenView::Place> places;
    double lowest = 1e300;
    for (const NativeInstance& inst : scene.instances) {
        if (inst.mesh >= scene.meshes.size() || !nativezone::blocksView(inst.kind) || inst.group == "far") continue;
        const NativeMesh& mesh = scene.meshes[inst.mesh];
        for (const Float3& p : mesh.positions) lowest = std::min(lowest, static_cast<double>(nativecut::moved(inst.transform, p).z));
    }
    const FixedGlass glass = fixedGlass(scene, link, lowest);
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        const NativeInstance& inst = scene.instances[i];
        if (inst.mesh >= scene.meshes.size() || !nativezone::blocksView(inst.kind) || inst.group == "far" || glass.apart[i]) continue;
        places.push_back({&scene.meshes[inst.mesh], inst.transform});
    }
    places.insert(places.end(), glass.parts.begin(), glass.parts.end());
    std::vector<std::array<Float3, 3>> blocking = plan ? closedFloors(*plan) : std::vector<std::array<Float3, 3>>{};
    blocking.insert(blocking.end(), glass.blocking.begin(), glass.blocking.end());
    const auto isOpening = [&](std::size_t i) { return scene.instances[i].kind == "door" || scene.instances[i].kind == "window"; };
    std::vector<Seen> seen(scene.instances.size());
    std::vector<Closure> closures;
    {
        // The doors and windows are looked at as they stand first. Then each that shows is closed over its whole opening, and
        // one seen only through the gaps of another goes. Its own closure never hides an opening.
        const nativefar::OpenView view(places, blocking, {});
        tbb::parallel_for(std::size_t(0), scene.instances.size(), [&](std::size_t i) {
            const NativeInstance& inst = scene.instances[i];
            if (inst.mesh >= scene.meshes.size() || !isOpening(i) || inst.group == "far") return;
            seen[i] = lookAt(view, scene.meshes[inst.mesh], inst, lowest, glass.closed[i]);
        });
        closures = closuresOf(openingFaces(scene, seen));
        tbb::parallel_for(std::size_t(0), scene.instances.size(), [&](std::size_t i) {
            if (!seen[i].any) return;
            const NativeInstance& inst = scene.instances[i];
            const std::pair<Id, std::string> own = openingOf(inst);
            const auto closedOff = [&](const Point& from, const Point& way) {
                return std::any_of(closures.begin(), closures.end(), [&](const Closure& c) { return c.opening != own && meets(c.plane, from, way); });
            };
            if (!lookAt(view, scene.meshes[inst.mesh], inst, lowest, glass.closed[i], closedOff).any) seen[i] = Seen{};
        });
    }
    {
        for (const Closure& closure : closures) {
            for (const std::array<Float3, 3>& triangle : trianglesOf(closure.plane)) blocking.push_back(triangle);
        }
        const nativefar::OpenView view(places, blocking, {});
        tbb::parallel_for(std::size_t(0), scene.instances.size(), [&](std::size_t i) {
            const NativeInstance& inst = scene.instances[i];
            if (inst.mesh >= scene.meshes.size() || isOpening(i) || inst.kind == "item" || inst.kind == "dressing" || inst.kind == "far" || inst.group == "far") return;
            seen[i] = lookAt(view, scene.meshes[inst.mesh], inst, lowest, glass.closed[i]);
        });
    }

    // A mesh placed more than once loses only what no placement shows, so it stays shared.
    std::vector<std::vector<char>> wanted(scene.meshes.size());
    std::vector<char> whole(scene.meshes.size(), 0);
    const FacesByPart openings = openingFaces(scene, seen);
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        if (!seen[i].any) continue;
        const NativeInstance& inst = scene.instances[i];
        if (seen[i].triangles.empty()) {
            whole[inst.mesh] = 1;
        } else {
            std::vector<char>& all = wanted[inst.mesh];
            if (all.empty()) all = seen[i].triangles;
            else std::transform(all.begin(), all.end(), seen[i].triangles.begin(), all.begin(), [](char a, char b) { return static_cast<char>(a || b); });
        }
    }
    std::vector<std::optional<NativeMesh>> cut(scene.meshes.size());
    tbb::parallel_for(std::size_t(0), scene.meshes.size(), [&](std::size_t m) {
        if (whole[m] || wanted[m].empty() || std::none_of(wanted[m].begin(), wanted[m].end(), [](char c) { return c == 0; })) return;
        cut[m] = nativecut::pickTriangles(scene.meshes[m], wanted[m]);
    });
    std::vector<NativeInstance> kept;
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        if (!seen[i].any) continue;
        NativeInstance inst = std::move(scene.instances[i]);
        if (cut[inst.mesh]) inst.materials = nativecut::materialsFor(scene.meshes[inst.mesh], inst.materials, *cut[inst.mesh]);
        // Nobody opens a door of a building without an inside.
        inst.opening.reset();
        // The windows of an engine link light by the room they stand in, whose lamps are not sent, so no floor names a room.
        if (link && inst.kind == "floor") inst.id.clear();
        kept.push_back(std::move(inst));
    }
    scene.instances = std::move(kept);
    for (std::size_t m = 0; m < cut.size(); ++m) {
        if (cut[m]) scene.meshes[m] = std::move(*cut[m]);
    }
    tidyMeshes(scene);
    const long long stays = sceneTriangles(scene);
    made.leftOut = before - stays;
    made.backPlanes = addBackings(scene, openings, glass.behind, link, rooms);
    made.triangles = sceneTriangles(scene);
    std::set<std::string> lamps;
    for (const AssemblyComponent& other : scene.others) {
        if (insideRoom(other)) lamps.insert(other.name);
    }
    std::erase_if(scene.others, insideRoom);
    std::erase_if(scene.glow, [&](const AssemblyGlow& glow) { return lamps.count(glow.light) != 0; });
    tidyMaterials(scene);
    return made;
}

}

namespace {

// Puts the room pictures on the back planes of a plain export, lit by themselves, as no engine shader shows them there.
Status showRooms(NativeScene& scene, const nativeexport::State& state)
{
    if (state.link || !state.interiors || state.interiors->atlas.empty()) return {};
    const auto back = std::find_if(scene.materials.begin(), scene.materials.end(), [](const NativeMaterial& m) { return m.slot == nativezone::kBackSlot; });
    if (back == scene.materials.end()) return {};
    // The textures step copies the picture into the export, so it needs a file outside the folder it writes to.
    const fs::path from = state.staging / pathFromUtf8(state.interiors->atlas);
    const fs::path folder = state.work / "rooms";
    const fs::path file = folder / from.filename();
    std::error_code ec;
    fs::create_directories(folder, ec);
    fs::copy_file(from, file, fs::copy_options::overwrite_existing, ec);
    if (ec) return fail(ErrorCode::CannotWrite, "The file " + pathToUtf8(file) + " could not be written.");
    LibraryTexture picture;
    picture.file = file;
    picture.hash = convert::fileHash16(file);
    picture.colourSpace = "srgb";
    picture.width = state.interiors->columns * std::max(16, state.interiorsCell);
    picture.height = state.interiors->rows * std::max(16, state.interiorsCell);
    back->textures.clear();
    for (const char* role : {"base_color", "emission"}) {
        picture.role = role;
        back->textures.push_back(picture);
    }
    back->baseColour = {0.3f, 0.3f, 0.3f, 1.0f};
    back->emission = {1.0f, 1.0f, 1.0f};
    back->emissionStrength = 1.0f;
    Sha1 sha;
    sha.add(back->hash);
    sha.add(picture.hash);
    back->hash = sha.finish();
    return {};
}

// Leaves nothing but the outside of the building when the export asks for a shell only.
class ShellOnlyStep final : public NativeStep {
public:
    std::string_view id() const override { return "shell_only"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return nativeshell::kShellOrder; }

    Status run(NativeBuildContext& context) const override
    {
        nativeexport::State* state = nativeexport::g_state;
        if (!state || !state->shellOnly) return {};
        const nativeshell::ShellMade made = nativeshell::keepShell(context.scene, state->link, state->interiors, state->builtPlan);
        if (context.scene.instances.empty()) return fail(ErrorCode::InvalidValue, "The building has nothing that can be seen from outside.");
        ExportShellOnly shell;
        shell.backPlanes = made.backPlanes;
        shell.leftOutTriangles = made.leftOut;
        state->shell = shell;
        return showRooms(context.scene, *state);
    }
};

const NativeStepRegistrar registrar(std::make_unique<ShellOnlyStep>());

}

}
