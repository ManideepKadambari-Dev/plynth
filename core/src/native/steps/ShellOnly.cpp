#include "ShellOnly.h"

#include "ExportState.h"
#include "FarBake.h"
#include "MeshCut.h"
#include "Zones.h"

#include "../ConvertSupport.h"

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
constexpr double kSameWay = 0.85;          // the cosine between normals that look the same way
constexpr double kSmallPart = 0.25;        // a way with less than this share of the largest one's area gets no plane
constexpr double kCellEdge = 0.004;        // the share of a picture left out at its edges, so no neighbour shows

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

// Looks at every triangle of a placement, or at some of them for a library asset.
Seen lookAt(const nativefar::OpenView& view, const NativeMesh& mesh, const NativeInstance& inst, double lowest)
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
            if (!(grounded && normal[2] / length < kUndersideNormal) && view.seesFromAnywhere(p)) seen[t] = 1;
            else if (bothSides && !(grounded && normal[2] / length > -kUndersideNormal) && view.seesFromAnywhere({p[0], p[2], p[1]})) seen[t] = 1;
        }
    });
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

// Adds the back planes of the doors and windows, one mesh for each floor.
long long addBackings(NativeScene& scene, const std::map<std::pair<Id, std::string>, std::vector<OutsideFace>>& openings, bool link,
                      const std::optional<ExportInteriors>& rooms)
{
    const bool pictures = rooms && rooms->rooms > 0 && rooms->columns > 0 && rooms->rows > 0;
    std::map<Id, nativecut::MeshJoin> joins;
    long long count = 0;
    for (const auto& [key, faces] : openings) {
        double level = 0.0;
        for (const NativeFloor& floor : scene.floors) {
            if (floor.id == key.first) level = floor.elevation;
        }
        std::size_t number = 0;
        for (const char c : key.second) number = number * 31 + static_cast<unsigned char>(c);
        for (const Backing& plane : backingsOf(faces)) {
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
            const Float3 normal{static_cast<float>(plane.normal[0]), static_cast<float>(plane.normal[1]), static_cast<float>(plane.normal[2])};
            for (const std::array<std::size_t, 3>& t : {std::array<std::size_t, 3>{0, 1, 2}, std::array<std::size_t, 3>{0, 2, 3}}) {
                const Float3 points[3] = {q[t[0]], q[t[1]], q[t[2]]};
                const Float2 uvs[3] = {uv[t[0]], uv[t[1]], uv[t[2]]};
                joins[key.first].addTriangle(std::string(nativezone::kBackSlot), points, normal, uvs);
            }
            ++count;
        }
    }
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

ShellMade keepShell(NativeScene& scene, bool link, const std::optional<ExportInteriors>& rooms)
{
    ShellMade made;
    const long long before = sceneTriangles(scene);
    std::vector<nativefar::OpenView::Place> places;
    double lowest = 1e300;
    for (const NativeInstance& inst : scene.instances) {
        if (inst.mesh >= scene.meshes.size() || !nativezone::blocksView(inst.kind) || inst.group == "far") continue;
        const NativeMesh& mesh = scene.meshes[inst.mesh];
        places.push_back({&mesh, inst.transform});
        for (const Float3& p : mesh.positions) lowest = std::min(lowest, static_cast<double>(nativecut::moved(inst.transform, p).z));
    }
    std::vector<Seen> seen(scene.instances.size());
    {
        const nativefar::OpenView view(places, {}, {});
        tbb::parallel_for(std::size_t(0), scene.instances.size(), [&](std::size_t i) {
            const NativeInstance& inst = scene.instances[i];
            if (inst.mesh >= scene.meshes.size() || inst.kind == "item" || inst.kind == "dressing" || inst.kind == "far" || inst.group == "far") return;
            seen[i] = lookAt(view, scene.meshes[inst.mesh], inst, lowest);
        });
    }

    // A mesh placed more than once loses only what no placement shows, so it stays shared.
    std::vector<std::vector<char>> wanted(scene.meshes.size());
    std::vector<char> whole(scene.meshes.size(), 0);
    std::map<std::pair<Id, std::string>, std::vector<OutsideFace>> openings;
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
        if (!seen[i].faces.empty()) {
            std::vector<OutsideFace>& faces = openings[{inst.floor, inst.id.empty() ? inst.object : inst.id}];
            faces.insert(faces.end(), seen[i].faces.begin(), seen[i].faces.end());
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
    made.backPlanes = addBackings(scene, openings, link, rooms);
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
        const nativeshell::ShellMade made = nativeshell::keepShell(context.scene, state->link, state->interiors);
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
