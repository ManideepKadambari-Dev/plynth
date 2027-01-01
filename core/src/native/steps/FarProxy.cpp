#include "plynth/core/native/NativeFarBake.h"
#include "plynth/core/native/NativeLods.h"

#include "ExportState.h"
#include "FarBake.h"
#include "FarFile.h"
#include "FillKit.h"
#include "../KeptWork.h"
#include "Sha1.h"
#include "StepKit.h"

#include "plynth/core/BlenderDownload.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/native/SceneMaterials.h"

#include <meshoptimizer.h>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <oneapi/tbb/blocked_range.h>
#include <oneapi/tbb/parallel_for.h>
#include <oneapi/tbb/parallel_invoke.h>
#include <oneapi/tbb/parallel_sort.h>

#include <map>
#include <tuple>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <numeric>
#include <optional>
#include <set>

namespace plynth {

namespace {

constexpr int kFarOrder = 200;
constexpr double kUndersideHeight = 0.05;
constexpr double kUndersideNormal = -0.9;
constexpr int kMaxTries = 4;
constexpr double kBackPlaneMax = 60.0;
constexpr int kLookPixels = 192;       // the side of the picture two versions are compared in
constexpr double kLookBehind = 0.03;   // of the building's size: farther behind than this is a hole
constexpr double kSheetDepth = 0.005;   // of the building's size: surfaces this near one plane become one sheet
constexpr int kSheetCells = 400;       // cells of a sheet along the building's size
constexpr int kSheetGap = 2;           // cells on each side a gap in a sheet is closed by, such as a bar between panes
constexpr double kMostOpen = 0.04;     // of the building seen from a side, which a far version may leave open
constexpr std::string_view kBackSlot = "Window_Back";

// Everything that makes the building seen from outside: the shell and what is fitted to it, with its doors and windows.
// Items, the site and the far version itself are not.
bool isSourceKind(const std::string& kind) {
    return kind != "item" && kind != "site" && kind != "far" && !kind.empty();
}

// One world space piece of the far mesh: corners of every triangle, with UV and normal, per slot.
struct FarRun {
    std::string slot;
    std::vector<Float3> positions;
    std::vector<Float3> normals;
    std::vector<Float2> uvs;
    std::vector<std::uint32_t> indices; // index into the run's own vertices
    std::vector<std::int32_t> materials; // per triangle: the bake's material, -1 when none is wanted
};

struct FarMesh {
    std::vector<FarRun> runs;
    bool hasUv = false;

    FarRun& run(const std::string& slot) {
        for (FarRun& r : runs) {
            if (r.slot == slot) {
                return r;
            }
        }
        runs.push_back(FarRun{slot, {}, {}, {}, {}, {}});
        return runs.back();
    }
};

Vec3 apply(const NativeMatrix& m, Vec3 p) {
    return {m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12], m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
            m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]};
}

Vec3 rotate(const NativeMatrix& m, Vec3 p) {
    return {m[0] * p.x + m[4] * p.y + m[8] * p.z, m[1] * p.x + m[5] * p.y + m[9] * p.z, m[2] * p.x + m[6] * p.y + m[10] * p.z};
}

double determinant(const NativeMatrix& m) {
    return m[0] * (m[5] * m[10] - m[9] * m[6]) - m[4] * (m[1] * m[10] - m[9] * m[2]) + m[8] * (m[1] * m[6] - m[5] * m[2]);
}

void addCorner(FarRun& run, Vec3 p, Vec3 n, Float2 uv, bool hasUv) {
    run.indices.push_back(static_cast<std::uint32_t>(run.positions.size()));
    run.positions.push_back(nativekit::toFloat(p));
    run.normals.push_back(nativekit::toFloat(n));
    if (hasUv) {
        run.uvs.push_back(uv);
    }
}

// A flat plane for every opening, so a window shows a flat back where the room was. Double sided, in the opening's
// own box at the middle of the wall.
void addBackPlanes(FarMesh& far, const BuildPlan& plan, std::int32_t backMaterial) {
    for (const FloorBuild& floor : plan.floors) {
        for (const OpeningBuild& o : floor.openings) {
            if (o.uncut || o.ruined || o.outline.size() < 3) {
                continue;
            }
            nativefill::Place place;
            place.cx = o.centre.x;
            place.cy = o.centre.y;
            place.tx = o.tangent.x;
            place.ty = o.tangent.y;
            place.rx = o.right.x;
            place.ry = o.right.y;
            place.z0 = floor.elevation + o.sill;
            place.sill = o.sill;
            place.shear = o.shear;
            nativefill::Bounds b = nativefill::boundsOf(o.outline);
            if ((b.u1 - b.u0) * (b.v1 - b.v0) > kBackPlaneMax) {
                continue;
            }
            FarRun& run = far.run(std::string(kBackSlot));
            for (const nativekit::Tri& t : nativekit::triangulate({o.outline})) {
                const Vec3 a = place(o.outline[t[0]].x, o.outline[t[0]].y, 0.0);
                const Vec3 c = place(o.outline[t[1]].x, o.outline[t[1]].y, 0.0);
                const Vec3 d = place(o.outline[t[2]].x, o.outline[t[2]].y, 0.0);
                const Vec3 n = nativekit::triangleNormal(a, c, d);
                for (int side = 0; side < 2; ++side) {
                    const Vec3 nn = side == 0 ? n : n * -1.0;
                    const Vec3 p[3] = {a, side == 0 ? c : d, side == 0 ? d : c};
                    for (const Vec3& q : p) {
                        addCorner(run, q, nn, Float2{}, far.hasUv);
                    }
                    run.materials.push_back(backMaterial);
                }
            }
        }
    }
}

}

namespace {

bool hasGlassWord(const std::string& text) {
    std::string lower = text;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lower.find("glass") != std::string::npos;
}

// The colour see-through glass shows from far away: the rooms behind it when their colour is known, else as dark as a
// window looks by day. The dark one is that of the opaque glass Unreal shows before the far version takes over
// (opaque_glass_plan in instance_plan.py), so the front does not change colour between the two.
std::array<float, 3> seenFromFar(const std::array<float, 3>& colour) {
    if (nativeexport::g_state != nullptr && nativeexport::g_state->roomColour) {
        const std::array<float, 3>& rooms = *nativeexport::g_state->roomColour;
        // Pictures in the windows are not tinted by the glass, the rooms behind clear glass are.
        if (nativeexport::g_state->fakeInteriors) return rooms;
        return {colour[0] * rooms[0], colour[1] * rooms[1], colour[2] * rooms[2]};
    }
    return {0.05f * colour[0] + 0.01f, 0.05f * colour[1] + 0.012f, 0.05f * colour[2] + 0.016f};
}

// The materials the bake reads: the scene's own, then the dark back of an opening and a neutral grey.
struct BakeMaterials {
    std::vector<nativefar::BakeMaterial> list;
    std::vector<char> glass;
    std::map<std::string, std::int32_t> byKey;
    std::map<std::string, std::int32_t> bySlot;
    std::int32_t back = 0;
    std::int32_t neutral = 0;

    explicit BakeMaterials(const NativeScene& scene) {
        for (const NativeMaterial& m : scene.materials) {
            nativefar::BakeMaterial b;
            b.name = m.key;
            b.colour = {m.baseColour[0], m.baseColour[1], m.baseColour[2]};
            for (const LibraryTexture& t : m.textures) {
                if (t.role == "base_color" && !t.file.empty()) b.texture = t.file;
            }
            if (m.alpha == NativeAlpha::Blend) {
                b.colour = seenFromFar(b.colour);
                b.texture.clear();
            }
            const auto index = static_cast<std::int32_t>(list.size());
            list.push_back(std::move(b));
            glass.push_back(hasGlassWord(m.slot) || hasGlassWord(m.key) || hasGlassWord(m.library) ? 1 : 0);
            byKey.emplace(m.key, index);
        }
        // The list starts with the scene's materials in their order, so a place in one is the same place in the other.
        const SceneMaterials shown(scene);
        for (const NativeMaterial& m : scene.materials) {
            if (const std::size_t found = shown.ofSlot(m.slot); found != SceneMaterials::kNone) bySlot.emplace(m.slot, static_cast<std::int32_t>(found));
        }
        const auto found = byKey.find(std::string(kBackSlot));
        if (found != byKey.end()) {
            back = found->second;
        } else {
            nativefar::BakeMaterial b;
            b.colour = {0.03f, 0.03f, 0.035f};
            back = static_cast<std::int32_t>(list.size());
            list.push_back(std::move(b));
            glass.push_back(0);
        }
        neutral = static_cast<std::int32_t>(list.size());
        list.push_back(nativefar::BakeMaterial{});
        glass.push_back(0);
    }

    // The material of a submesh of an instance: the instance's own pick, else the one the slot names.
    std::int32_t of(const NativeInstance& instance, std::size_t submesh, const std::string& slot) const {
        if (submesh < instance.materials.size() && !instance.materials[submesh].empty()) {
            const auto found = byKey.find(instance.materials[submesh]);
            if (found != byKey.end()) return found->second;
        }
        const auto found = bySlot.find(slot);
        if (found != bySlot.end()) return found->second;
        return slot == kBackSlot ? back : neutral;
    }
};

// The rooms of the building for the window glow: the floors of the scene, in world space.
nativefar::RoomTable roomsOf(const NativeScene& scene) {
    std::vector<nativefar::Room> rooms;
    for (const NativeInstance& instance : scene.instances) {
        if (instance.kind != "floor" || instance.id.empty() || instance.mesh >= scene.meshes.size()) continue;
        const NativeMesh& mesh = scene.meshes[instance.mesh];
        nativefar::Room room;
        room.id = instance.id;
        room.z = 1e300;
        std::vector<Vec3> world(mesh.positions.size());
        for (std::size_t i = 0; i < world.size(); ++i) {
            world[i] = apply(instance.transform, nativekit::toVec(mesh.positions[i]));
            room.z = std::min(room.z, world[i].z);
        }
        if (world.empty()) continue;
        for (std::size_t k = 0; k + 2 < mesh.indices.size(); k += 3) {
            std::array<std::array<double, 2>, 3> t{};
            for (std::size_t c = 0; c < 3; ++c) {
                const Vec3& p = world[mesh.indices[k + c]];
                t[c] = {p.x, p.y};
            }
            room.triangles.push_back(t);
        }
        rooms.push_back(std::move(room));
    }
    return nativefar::makeRoomTable(std::move(rooms));
}

// Gathers what the bake reads from the runs of the far sources (after the underside went): every triangle with its
// material and, for window glass, the mark of its window. Returns the largest side of the sources.
double gatherSources(const FarMesh& far, const NativeScene& scene, const BakeMaterials& materials, bool hasUv,
                     std::vector<nativefar::SourceTri>& sources, std::vector<nativefar::WindowMark>& marks) {
    Vec3 low{1e300, 1e300, 1e300};
    Vec3 high{-1e300, -1e300, -1e300};
    std::vector<std::size_t> glassFaces;
    for (const FarRun& run : far.runs) {
        for (std::size_t k = 0; k + 2 < run.positions.size(); k += 3) {
            nativefar::SourceTri t;
            for (std::size_t c = 0; c < 3; ++c) {
                t.p[c] = run.positions[k + c];
                t.uv[c] = hasUv && run.uvs.size() == run.positions.size() ? run.uvs[k + c] : Float2{};
                low = {std::min(low.x, static_cast<double>(t.p[c].x)), std::min(low.y, static_cast<double>(t.p[c].y)),
                       std::min(low.z, static_cast<double>(t.p[c].z))};
                high = {std::max(high.x, static_cast<double>(t.p[c].x)), std::max(high.y, static_cast<double>(t.p[c].y)),
                        std::max(high.z, static_cast<double>(t.p[c].z))};
            }
            const std::size_t triangle = k / 3;
            t.material = triangle < run.materials.size() && run.materials[triangle] >= 0 ? run.materials[triangle] : materials.neutral;
            if (materials.glass[static_cast<std::size_t>(t.material)]) glassFaces.push_back(sources.size());
            sources.push_back(t);
        }
    }
    if (sources.empty()) return 0.0;
    // The faces of window glass that touch are one pane; panes that stand together are one window.
    std::map<std::tuple<float, float, float>, std::uint32_t> places;
    std::vector<std::array<std::uint32_t, 3>> corners;
    for (const std::size_t f : glassFaces) {
        std::array<std::uint32_t, 3> c{};
        for (std::size_t j = 0; j < 3; ++j) {
            const Float3& p = sources[f].p[j];
            c[j] = places.emplace(std::make_tuple(p.x, p.y, p.z), static_cast<std::uint32_t>(places.size())).first->second;
        }
        corners.push_back(c);
    }
    const std::vector<std::vector<std::size_t>> groups = nativefar::faceGroups(corners);
    std::vector<nativefar::Pane> panes;
    for (const std::vector<std::size_t>& group : groups) {
        nativefar::Pane pane;
        double biggest = -1.0;
        for (const std::size_t g : group) {
            const nativefar::SourceTri& s = sources[glassFaces[g]];
            const Vec3 a = nativekit::toVec(s.p[0]);
            const Vec3 n = nativekit::cross(nativekit::toVec(s.p[1]) - a, nativekit::toVec(s.p[2]) - a);
            const double area = nativekit::length(n);
            if (area > biggest) {
                biggest = area;
                const Vec3 unit = nativekit::normalized(n);
                pane.normal = {unit.x, unit.y, unit.z};
            }
            for (const Float3& p : s.p) pane.points.push_back({p.x, p.y, p.z});
        }
        panes.push_back(std::move(pane));
    }
    const nativefar::RoomTable rooms = roomsOf(scene);
    const nativefar::P3 middle{(low.x + high.x) / 2.0, (low.y + high.y) / 2.0, (low.z + high.z) / 2.0};
    const std::vector<nativefar::WindowMark> paneMarks = nativefar::windowMarks(panes, middle, &rooms);
    for (std::size_t p = 0; p < groups.size(); ++p) {
        for (const std::size_t g : groups[p]) {
            sources[glassFaces[g]].mark = static_cast<std::int32_t>(marks.size());
            marks.push_back(paneMarks[p]);
        }
    }
    return std::max({high.x - low.x, high.y - low.y, high.z - low.z});
}

}

namespace {

// Everything the far version with its pictures is made from, as one text, so an earlier one is taken again only when all of
// it is the same. Empty when a mesh has no hash to tell it by.
std::string farInputs(const NativeScene& scene, const BuildPlan* plan, const NativeExportShaping& shaping) {
    keptwork::Packer key;
    key.text("far 2");
    key.text(shaping.stem);
    key.value(shaping.farBudget.triangles);
    key.value(shaping.farBudget.textureSize);
    const auto anyUv = std::any_of(scene.meshes.begin(), scene.meshes.end(),
                                   [](const NativeMesh& m) { return !m.uvs.empty() && m.uvs[0].size() == m.positions.size(); });
    key.value(static_cast<char>(anyUv ? 1 : 0));
    const BakeMaterials materials(scene);
    std::map<std::filesystem::path, std::string> contentOf;
    for (const NativeMaterial& m : scene.materials) {
        for (const LibraryTexture& t : m.textures) {
            if (!t.file.empty() && !t.hash.empty()) contentOf.emplace(t.file, t.hash);
        }
    }
    // What the bake reads of a material. Its place in the list does not matter, only whether it is the dark back.
    const auto look = [&](std::int32_t index) {
        const nativefar::BakeMaterial& m = materials.list[static_cast<std::size_t>(index)];
        for (const float c : m.colour) key.value(c);
        const auto content = contentOf.find(m.texture);
        key.text(m.texture.empty() ? std::string() : keptwork::fileText(m.texture));
        key.text(content != contentOf.end() ? content->second : std::string());
        key.value(materials.glass[static_cast<std::size_t>(index)]);
        key.value(static_cast<char>(index == materials.back ? 1 : 0));
    };
    look(materials.back);
    for (const NativeInstance& instance : scene.instances) {
        if (instance.mesh >= scene.meshes.size()) continue;
        const bool source = isSourceKind(instance.kind) && !instance.interior;
        const bool room = instance.kind == "floor" && !instance.id.empty();
        if (!source && !room) continue;
        const NativeMesh& mesh = scene.meshes[instance.mesh];
        if (mesh.hash.empty()) return {};
        key.value(static_cast<char>(source ? 1 : 0));
        key.text(room ? instance.id : Id());
        key.text(mesh.hash);
        key.value(instance.transform);
        for (std::size_t s = 0; source && s < mesh.submeshes.size(); ++s) {
            key.text(mesh.submeshes[s].slot);
            look(materials.of(instance, s, mesh.submeshes[s].slot));
        }
    }
    key.value(static_cast<char>(plan != nullptr ? 1 : 0));
    if (plan != nullptr) {
        for (const FloorBuild& floor : plan->floors) {
            key.value(floor.elevation);
            for (const OpeningBuild& o : floor.openings) {
                if (o.uncut || o.ruined) continue;
                key.value(static_cast<std::uint64_t>(o.outline.size()));
                for (const Vec2& p : o.outline) {
                    key.value(p.x);
                    key.value(p.y);
                }
                for (const double v : {o.centre.x, o.centre.y, o.tangent.x, o.tangent.y, o.right.x, o.right.y, o.sill, o.shear}) key.value(v);
            }
        }
    }
    return std::move(key.bytes);
}

// A number for a triangle by where it stands, so the same triangle is known again whatever list it is in.
std::uint64_t placeHash(const std::array<Float3, 3>& p, bool repeated) {
    std::array<std::uint32_t, 9> words;
    static_assert(sizeof(words) == sizeof(p));
    std::memcpy(words.data(), p.data(), sizeof(words));
    std::uint64_t h = repeated ? 0x9e3779b97f4a7c15ull : 0xc2b2ae3d27d4eb4full;
    for (const std::uint32_t word : words) {
        h = (h ^ word) * 0xff51afd7ed558ccdull;
        h ^= h >> 32;
    }
    return h;
}

// Which triangles of a building can be seen from outside, kept between exports. Paint changes no shape, so after new paint
// the slow look at every triangle is not done again. The key is made of all triangles together, in any order.
class SeenBefore {
public:
    struct Sum {
        std::uint64_t count = 0;
        std::uint64_t added = 0;
        std::uint64_t mixed = 0;

        // Adds one triangle.
        void add(std::uint64_t hash) {
            ++count;
            added += hash;
            mixed += (hash ^ (hash >> 29)) * 0xbf58476d1ce4e5b9ull;
        }

        // Adds the triangles of another sum.
        void add(const Sum& other) {
            count += other.count;
            added += other.added;
            mixed += other.mixed;
        }
    };

    // Reads what was kept for the same shape. An empty path keeps nothing.
    SeenBefore(std::filesystem::path file, const Sum& scene, const Sum& extra) : file_(std::move(file)) {
        if (file_.empty()) return;
        keptwork::Packer key;
        key.text("far seen 1");
        key.value(scene);
        key.value(extra);
        key_ = std::move(key.bytes);
        const std::optional<std::string> bytes = keptwork::readKept(file_, key_);
        if (!bytes) return;
        keptwork::Unpacker in(*bytes);
        seen_ = in.list<std::uint64_t>();
        known_ = in.finished();
    }

    // Whether the answers are known.
    bool known() const { return known_; }

    // Whether a triangle could be seen.
    bool sees(std::uint64_t hash) const { return std::binary_search(seen_.begin(), seen_.end(), hash); }

    // Keeps the triangles that can be seen.
    void keep(std::vector<std::uint64_t> seen) {
        if (file_.empty()) return;
        tbb::parallel_sort(seen.begin(), seen.end());
        seen.erase(std::unique(seen.begin(), seen.end()), seen.end());
        keptwork::Packer out;
        out.list(seen);
        keptwork::writeKept(file_, key_, out.bytes);
    }

private:
    std::filesystem::path file_;
    std::string key_;
    std::vector<std::uint64_t> seen_;
    bool known_ = false;
};

// How near every spot of a building is to somebody looking straight at it from one side.
std::vector<float> depthsFrom(const std::vector<Float3>& points, const std::vector<std::uint32_t>& indices, Vec3 centre, double half, const std::array<Vec3, 3>& axes) {
    std::vector<float> depths(static_cast<std::size_t>(kLookPixels) * kLookPixels, std::numeric_limits<float>::infinity());
    const double scale = kLookPixels / (2.0 * half);
    const auto along = [](Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    for (std::size_t k = 0; k + 2 < indices.size(); k += 3) {
        double x[3];
        double y[3];
        double z[3];
        for (std::size_t c = 0; c < 3; ++c) {
            const Float3& p = points[indices[k + c]];
            const Vec3 q{p.x - centre.x, p.y - centre.y, p.z - centre.z};
            x[c] = (along(q, axes[0]) + half) * scale;
            y[c] = (along(q, axes[1]) + half) * scale;
            z[c] = along(q, axes[2]);
        }
        const double area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
        if (std::abs(area) < 1e-9) continue;
        const int left = std::max(0, static_cast<int>(std::ceil(std::min({x[0], x[1], x[2]}) - 0.5)));
        const int right = std::min(kLookPixels - 1, static_cast<int>(std::floor(std::max({x[0], x[1], x[2]}) - 0.5)));
        const int low = std::max(0, static_cast<int>(std::ceil(std::min({y[0], y[1], y[2]}) - 0.5)));
        const int high = std::min(kLookPixels - 1, static_cast<int>(std::floor(std::max({y[0], y[1], y[2]}) - 0.5)));
        for (int row = low; row <= high; ++row) {
            for (int column = left; column <= right; ++column) {
                const double px = column + 0.5;
                const double py = row + 0.5;
                const double b = ((px - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (py - y[0])) / area;
                const double c = ((x[1] - x[0]) * (py - y[0]) - (px - x[0]) * (y[1] - y[0])) / area;
                if (b < 0.0 || c < 0.0 || b + c > 1.0) continue;
                float& depth = depths[static_cast<std::size_t>(row) * kLookPixels + static_cast<std::size_t>(column)];
                depth = std::min(depth, static_cast<float>(z[0] + b * (z[1] - z[0]) + c * (z[2] - z[0])));
            }
        }
    }
    return depths;
}

// Looks at a building from the sides, the corners and above, and says how much of it a simpler version leaves open: the
// largest share, over those looks, of spots that show nothing any more or only something far behind.
class OutsideLook {
public:
    OutsideLook(const std::vector<Float3>& points, const std::vector<std::uint32_t>& indices) : points_(points) {
        Vec3 lo{1e300, 1e300, 1e300};
        Vec3 hi{-1e300, -1e300, -1e300};
        for (const std::uint32_t i : indices) {
            const Float3& p = points[i];
            lo = {std::min<double>(lo.x, p.x), std::min<double>(lo.y, p.y), std::min<double>(lo.z, p.z)};
            hi = {std::max<double>(hi.x, p.x), std::max<double>(hi.y, p.y), std::max<double>(hi.z, p.z)};
        }
        centre_ = {(lo.x + hi.x) / 2, (lo.y + hi.y) / 2, (lo.z + hi.z) / 2};
        half_ = std::max(std::sqrt((hi.x - lo.x) * (hi.x - lo.x) + (hi.y - lo.y) * (hi.y - lo.y) + (hi.z - lo.z) * (hi.z - lo.z)) / 2, 1e-3);
        for (int turn = 0; turn < 8; ++turn) {
            const double angle = turn * 3.14159265358979323846 / 4.0;
            const double c = std::cos(angle);
            const double d = std::sin(angle);
            sides_.push_back({Vec3{-d, c, 0}, Vec3{0, 0, 1}, Vec3{c, d, 0}});
        }
        sides_.push_back({Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, -1}});
        whole_.resize(sides_.size());
        tbb::parallel_for(std::size_t(0), sides_.size(), [&](std::size_t i) { whole_[i] = depthsFrom(points_, indices, centre_, half_, sides_[i]); });
    }

    double open(const std::vector<std::uint32_t>& indices) const {
        std::vector<double> lost(sides_.size(), 0.0);
        tbb::parallel_for(std::size_t(0), sides_.size(), [&](std::size_t i) {
            const std::vector<float> now = depthsFrom(points_, indices, centre_, half_, sides_[i]);
            const float behind = static_cast<float>(half_ * 2.0 * kLookBehind);
            std::size_t covered = 0;
            std::size_t gone = 0;
            for (std::size_t k = 0; k < now.size(); ++k) {
                if (!std::isfinite(whole_[i][k])) continue;
                ++covered;
                if (now[k] > whole_[i][k] + behind) ++gone;
            }
            if (covered > 0) lost[i] = static_cast<double>(gone) / static_cast<double>(covered);
        });
        return *std::max_element(lost.begin(), lost.end());
    }

private:
    const std::vector<Float3>& points_;
    Vec3 centre_{};
    double half_ = 1.0;
    std::vector<std::array<Vec3, 3>> sides_;
    std::vector<std::vector<float>> whole_;
};

// One flat side of a building: the plane its triangles lie near and which triangles they are.
struct Sheet {
    Vec3 normal{};
    double offset = 0.0;
    double area = 0.0;
    double offsetSum = 0.0;
    std::vector<std::size_t> triangles;
};

// A rectangle of a sheet.
struct SheetPart {
    double area = 0.0;
    std::array<Vec3, 4> corners{};
};

double dotOf(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

Vec3 crossOf(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

// Grows the covered cells of a grid by a number of cells, or the empty ones when covered is off. Beyond the grid nothing
// grows in, so the outer edge of a sheet stays where it is.
void growCells(std::vector<char>& cells, int wide, int high, int by, bool covered) {
    const char grown = covered ? 1 : 0;
    for (const bool across : {true, false}) {
        const std::vector<char> from = cells;
        for (int row = 0; row < high; ++row) {
            for (int column = 0; column < wide; ++column) {
                for (int step = -by; step <= by; ++step) {
                    const int r = across ? row : row + step;
                    const int c = across ? column + step : column;
                    if (r < 0 || c < 0 || r >= high || c >= wide) continue;
                    if (from[static_cast<std::size_t>(r) * wide + c] == grown) {
                        cells[static_cast<std::size_t>(row) * wide + column] = grown;
                        break;
                    }
                }
            }
        }
    }
}

// The rectangles that cover one sheet, with narrow gaps closed.
std::vector<SheetPart> sheetParts(const Sheet& sheet, Vec3 across, double size, const std::vector<Float3>& points, const std::vector<std::uint32_t>& indices) {
    const Vec3 up = crossOf(sheet.normal, across);
    double lo[2] = {1e300, 1e300};
    double hi[2] = {-1e300, -1e300};
    for (const std::size_t t : sheet.triangles) {
        for (std::size_t c = 0; c < 3; ++c) {
            const Vec3 p = nativekit::toVec(points[indices[t * 3 + c]]);
            const double at[2] = {dotOf(p, across), dotOf(p, up)};
            for (int axis = 0; axis < 2; ++axis) {
                lo[axis] = std::min(lo[axis], at[axis]);
                hi[axis] = std::max(hi[axis], at[axis]);
            }
        }
    }
    const double cell = size / kSheetCells;
    const int wide = std::max(1, static_cast<int>(std::ceil((hi[0] - lo[0]) / cell)));
    const int high = std::max(1, static_cast<int>(std::ceil((hi[1] - lo[1]) / cell)));
    const double stepX = (hi[0] - lo[0]) / wide;
    const double stepY = (hi[1] - lo[1]) / high;
    if (stepX <= 0.0 || stepY <= 0.0) return {};
    std::vector<char> cells(static_cast<std::size_t>(wide) * high, 0);
    for (const std::size_t t : sheet.triangles) {
        double x[3];
        double y[3];
        for (std::size_t c = 0; c < 3; ++c) {
            const Vec3 p = nativekit::toVec(points[indices[t * 3 + c]]);
            x[c] = (dotOf(p, across) - lo[0]) / stepX;
            y[c] = (dotOf(p, up) - lo[1]) / stepY;
        }
        const double area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
        if (std::abs(area) < 1e-9) continue;
        const int left = std::max(0, static_cast<int>(std::floor(std::min({x[0], x[1], x[2]}))));
        const int right = std::min(wide - 1, static_cast<int>(std::floor(std::max({x[0], x[1], x[2]}))));
        const int low = std::max(0, static_cast<int>(std::floor(std::min({y[0], y[1], y[2]}))));
        const int top = std::min(high - 1, static_cast<int>(std::floor(std::max({y[0], y[1], y[2]}))));
        for (int row = low; row <= top; ++row) {
            for (int column = left; column <= right; ++column) {
                const double px = column + 0.5;
                const double py = row + 0.5;
                const double b = ((px - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (py - y[0])) / area;
                const double c = ((x[1] - x[0]) * (py - y[0]) - (px - x[0]) * (y[1] - y[0])) / area;
                if (b >= 0.0 && c >= 0.0 && b + c <= 1.0) cells[static_cast<std::size_t>(row) * wide + column] = 1;
            }
        }
    }
    growCells(cells, wide, high, kSheetGap, true);
    growCells(cells, wide, high, kSheetGap, false);
    std::vector<SheetPart> parts;
    const double plane = sheet.offsetSum / sheet.area;
    for (int row = 0; row < high; ++row) {
        for (int column = 0; column < wide; ++column) {
            if (!cells[static_cast<std::size_t>(row) * wide + column]) continue;
            int end = column;
            while (end < wide && cells[static_cast<std::size_t>(row) * wide + end]) ++end;
            int last = row + 1;
            for (; last < high; ++last) {
                bool full = true;
                for (int c = column; c < end && full; ++c) full = cells[static_cast<std::size_t>(last) * wide + c] != 0;
                if (!full) break;
            }
            for (int r = row; r < last; ++r) {
                for (int c = column; c < end; ++c) cells[static_cast<std::size_t>(r) * wide + c] = 0;
            }
            const auto corner = [&](int c, int r) {
                const double u = lo[0] + c * stepX;
                const double v = lo[1] + r * stepY;
                return Vec3{across.x * u + up.x * v + sheet.normal.x * plane, across.y * u + up.y * v + sheet.normal.y * plane,
                            across.z * u + up.z * v + sheet.normal.z * plane};
            };
            parts.push_back({(end - column) * stepX * (last - row) * stepY, {corner(column, row), corner(end, row), corner(end, last), corner(column, last)}});
        }
    }
    return parts;
}

// A building as flat sheets, the largest first, in at most the wanted number of triangles. Its points are added to the list.
std::vector<std::uint32_t> flatSheets(std::vector<Float3>& points, const std::vector<std::uint32_t>& indices, std::size_t wanted) {
    struct Face {
        Vec3 normal{};
        double area = 0.0;
    };
    std::vector<Face> faces(indices.size() / 3);
    Vec3 lo{1e300, 1e300, 1e300};
    Vec3 hi{-1e300, -1e300, -1e300};
    for (std::size_t t = 0; t < faces.size(); ++t) {
        const Vec3 a = nativekit::toVec(points[indices[t * 3]]);
        const Vec3 b = nativekit::toVec(points[indices[t * 3 + 1]]);
        const Vec3 c = nativekit::toVec(points[indices[t * 3 + 2]]);
        const Vec3 n = crossOf({b.x - a.x, b.y - a.y, b.z - a.z}, {c.x - a.x, c.y - a.y, c.z - a.z});
        const double length = std::sqrt(dotOf(n, n));
        if (length > 1e-12) faces[t] = {{n.x / length, n.y / length, n.z / length}, length / 2.0};
        for (const Vec3& p : {a, b, c}) {
            lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
            hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        }
    }
    const double size = std::max(std::sqrt((hi.x - lo.x) * (hi.x - lo.x) + (hi.y - lo.y) * (hi.y - lo.y) + (hi.z - lo.z) * (hi.z - lo.z)), 1e-3);
    std::vector<std::size_t> order(faces.size());
    std::iota(order.begin(), order.end(), std::size_t(0));
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return faces[a].area > faces[b].area; });
    std::vector<Sheet> sheets;
    for (const std::size_t t : order) {
        const Face& face = faces[t];
        if (face.area <= 0.0) break;
        const Vec3 p = nativekit::toVec(points[indices[t * 3]]);
        Sheet* home = nullptr;
        for (Sheet& sheet : sheets) {
            if (dotOf(sheet.normal, face.normal) > 0.998 && std::abs(dotOf(sheet.normal, p) - sheet.offset) < size * kSheetDepth) {
                home = &sheet;
                break;
            }
        }
        if (home == nullptr) {
            // The small faces left when there are more sides than triangles would only fall away again.
            if (sheets.size() >= wanted) continue;
            sheets.push_back(Sheet{face.normal, dotOf(face.normal, p), 0.0, 0.0, {}});
            home = &sheets.back();
        }
        home->area += face.area;
        home->offsetSum += face.area * dotOf(home->normal, p);
        home->triangles.push_back(t);
    }
    // A flat roof lies along the largest wall, every other side along the ground.
    Vec3 along{1, 0, 0};
    double largest = 0.0;
    const auto levelOf = [](Vec3 n) {
        const double length = std::sqrt(n.x * n.x + n.y * n.y);
        return Vec3{-n.y / length, n.x / length, 0.0};
    };
    for (const Sheet& sheet : sheets) {
        if (std::abs(sheet.normal.z) < 0.5 && sheet.area > largest) {
            largest = sheet.area;
            along = levelOf(sheet.normal);
        }
    }
    std::vector<std::vector<SheetPart>> made(sheets.size());
    tbb::parallel_for(std::size_t(0), sheets.size(), [&](std::size_t i) {
        const bool flat = std::abs(sheets[i].normal.z) > 0.999;
        Vec3 across = flat ? along : levelOf(sheets[i].normal);
        if (flat) {
            const double off = dotOf(across, sheets[i].normal);
            across = {across.x - sheets[i].normal.x * off, across.y - sheets[i].normal.y * off, across.z - sheets[i].normal.z * off};
            const double length = std::sqrt(dotOf(across, across));
            across = {across.x / length, across.y / length, across.z / length};
        }
        made[i] = sheetParts(sheets[i], across, size, points, indices);
    });
    std::vector<SheetPart> parts;
    for (const std::vector<SheetPart>& list : made) parts.insert(parts.end(), list.begin(), list.end());
    std::stable_sort(parts.begin(), parts.end(), [](const SheetPart& a, const SheetPart& b) { return a.area > b.area; });
    if (parts.size() > wanted / 2) parts.resize(wanted / 2);
    std::vector<std::uint32_t> out;
    for (const SheetPart& part : parts) {
        const auto base = static_cast<std::uint32_t>(points.size());
        for (const Vec3& corner : part.corners) points.push_back(nativekit::toFloat(corner));
        for (const std::uint32_t c : {0u, 1u, 2u, 0u, 2u, 3u}) out.push_back(base + c);
    }
    return out;
}

// Gathers only the triangles that can be seen from outside, without ever holding the others: a tower with one detailed
// door on every floor would otherwise need tens of gigabytes for doors nobody sees from the street.
long long gatherSeen(FarMesh& far, const NativeScene& scene, const BuildPlan* plan, const BakeMaterials& materials, const std::filesystem::path& seenFile,
                     std::size_t& total) {
    std::vector<const NativeInstance*> used;
    std::vector<nativefar::OpenView::Place> places;
    long long sourceTriangles = 0;
    for (const NativeInstance& instance : scene.instances) {
        if (!isSourceKind(instance.kind) || instance.interior || instance.mesh >= scene.meshes.size()) continue;
        used.push_back(&instance);
        places.push_back({&scene.meshes[instance.mesh], instance.transform});
        sourceTriangles += meshTriangles(scene.meshes[instance.mesh]);
    }
    std::vector<double> lows(places.size(), 1e300);
    tbb::parallel_for(std::size_t(0), places.size(), [&](std::size_t i) {
        const nativefar::OpenView::Place& place = places[i];
        for (const std::uint32_t index : place.mesh->indices) {
            lows[i] = std::min(lows[i], apply(place.transform, nativekit::toVec(place.mesh->positions[index])).z);
        }
    });
    double lowest = 1e300;
    for (const double low : lows) lowest = std::min(lowest, low);
    // The underside, which nobody sees from far away, goes and hides nothing.
    const auto underside = [lowest](const std::array<Float3, 3>& p) {
        const Vec3 a = nativekit::toVec(p[0]);
        const Vec3 b = nativekit::toVec(p[1]);
        const Vec3 c = nativekit::toVec(p[2]);
        if (a.z - lowest >= kUndersideHeight || b.z - lowest >= kUndersideHeight || c.z - lowest >= kUndersideHeight) return false;
        return nativekit::triangleNormal(a, b, c).z < kUndersideNormal;
    };
    FarMesh planes;
    planes.hasUv = far.hasUv;
    if (plan != nullptr) addBackPlanes(planes, *plan, materials.back);
    std::vector<std::array<Float3, 3>> extra;
    for (const FarRun& run : planes.runs) {
        for (std::size_t k = 0; k + 2 < run.positions.size(); k += 3) {
            const std::array<Float3, 3> p{run.positions[k], run.positions[k + 1], run.positions[k + 2]};
            if (!underside(p)) extra.push_back(p);
        }
    }
    std::map<const NativeMesh*, std::size_t> uses;
    for (const nativefar::OpenView::Place& place : places) ++uses[place.mesh];
    std::vector<char> repeated(places.size(), 0);
    for (std::size_t i = 0; i < places.size(); ++i) repeated[i] = uses[places[i].mesh] > 1 ? 1 : 0;
    SeenBefore::Sum sceneSum;
    SeenBefore::Sum extraSum;
    if (!seenFile.empty()) {
        std::vector<SeenBefore::Sum> sums(places.size());
        tbb::parallel_for(std::size_t(0), places.size(), [&](std::size_t i) {
            const NativeMesh& mesh = *places[i].mesh;
            for (std::size_t t = 0; t < mesh.indices.size() / 3; ++t) {
                sums[i].add(placeHash(nativefar::OpenView::placed(mesh, places[i].transform, t), repeated[i] != 0));
            }
        });
        for (const SeenBefore::Sum& sum : sums) sceneSum.add(sum);
        for (const std::array<Float3, 3>& p : extra) extraSum.add(placeHash(p, false));
    }
    SeenBefore before(seenFile, sceneSum, extraSum);
    std::optional<nativefar::OpenView> view;
    if (!before.known()) view.emplace(places, extra, underside);
    // Whether a triangle can be seen, from what is kept or by looking.
    const auto sees = [&](const std::array<Float3, 3>& p, bool repeats) {
        return view ? !underside(p) && view->sees(p) : before.sees(placeHash(p, repeats));
    };
    const auto keep = [&](FarRun& run, const std::array<Float3, 3>& p, const std::array<Float3, 3>& n, const std::array<Float2, 3>& uv, std::int32_t material) {
        for (std::size_t c = 0; c < 3; ++c) {
            run.indices.push_back(static_cast<std::uint32_t>(run.positions.size()));
            run.positions.push_back(p[c]);
            run.normals.push_back(n[c]);
            if (far.hasUv) run.uvs.push_back(uv[c]);
        }
        run.materials.push_back(material);
        ++total;
    };
    // The triangles of each place that can be seen, in the order of their submeshes.
    std::vector<std::vector<std::uint32_t>> seenOf(places.size());
    tbb::parallel_for(std::size_t(0), places.size(), [&](std::size_t i) {
        const NativeMesh& mesh = *places[i].mesh;
        std::vector<char> seen(mesh.indices.size() / 3, 0);
        tbb::parallel_for(tbb::blocked_range<std::size_t>(0, seen.size(), 256), [&](const tbb::blocked_range<std::size_t>& range) {
            for (std::size_t t = range.begin(); t < range.end(); ++t) {
                const std::array<Float3, 3> p = nativefar::OpenView::placed(mesh, places[i].transform, t);
                seen[t] = sees(p, repeated[i] != 0) ? 1 : 0;
            }
        });
        for (const NativeSubmesh& sub : mesh.submeshes) {
            for (std::uint32_t k = sub.firstIndex; k + 2 < sub.firstIndex + sub.indexCount; k += 3) {
                if (seen[k / 3]) seenOf[i].push_back(k);
            }
        }
    });
    for (std::size_t i = 0; i < places.size(); ++i) {
        const NativeMesh& mesh = *places[i].mesh;
        const NativeMatrix& transform = places[i].transform;
        const std::size_t mirrored = determinant(transform) < 0.0 ? 1 : 0;
        const bool hasUv = !mesh.uvs.empty() && mesh.uvs[0].size() == mesh.positions.size();
        std::size_t next = 0;
        for (std::size_t submesh = 0; submesh < mesh.submeshes.size(); ++submesh) {
            const NativeSubmesh& sub = mesh.submeshes[submesh];
            FarRun& run = far.run(sub.slot);
            const std::int32_t material = materials.of(*used[i], submesh, sub.slot);
            for (; next < seenOf[i].size() && seenOf[i][next] >= sub.firstIndex && seenOf[i][next] + 2 < sub.firstIndex + sub.indexCount; ++next) {
                const std::uint32_t k = seenOf[i][next];
                const std::uint32_t order[3] = {k, k + 1 + static_cast<std::uint32_t>(mirrored), k + 2 - static_cast<std::uint32_t>(mirrored)};
                Vec3 p[3];
                std::array<Float2, 3> uv{};
                for (std::size_t c = 0; c < 3; ++c) {
                    const std::uint32_t source = mesh.indices[order[c]];
                    p[c] = apply(transform, nativekit::toVec(mesh.positions[source]));
                    if (hasUv) uv[c] = mesh.uvs[0][source];
                }
                const Float3 n = nativekit::toFloat(nativekit::triangleNormal(p[0], p[1], p[2]));
                keep(run, {nativekit::toFloat(p[0]), nativekit::toFloat(p[1]), nativekit::toFloat(p[2])}, {n, n, n}, uv, material);
            }
        }
    }
    std::vector<std::uint64_t> seenPlanes;
    for (const FarRun& from : planes.runs) {
        FarRun& run = far.run(from.slot);
        for (std::size_t k = 0; k + 2 < from.positions.size(); k += 3) {
            const std::array<Float3, 3> p{from.positions[k], from.positions[k + 1], from.positions[k + 2]};
            if (!sees(p, false)) continue;
            if (view) seenPlanes.push_back(placeHash(p, false));
            keep(run, p, {from.normals[k], from.normals[k + 1], from.normals[k + 2]}, {}, from.materials[k / 3]);
        }
    }
    if (view && !seenFile.empty()) {
        std::vector<std::size_t> starts(places.size() + 1, 0);
        for (std::size_t i = 0; i < places.size(); ++i) starts[i + 1] = starts[i] + seenOf[i].size();
        std::vector<std::uint64_t> seen(starts.back());
        tbb::parallel_for(std::size_t(0), places.size(), [&](std::size_t i) {
            for (std::size_t n = 0; n < seenOf[i].size(); ++n) {
                seen[starts[i] + n] = placeHash(nativefar::OpenView::placed(*places[i].mesh, places[i].transform, seenOf[i][n] / 3), repeated[i] != 0);
            }
        });
        seen.insert(seen.end(), seenPlanes.begin(), seenPlanes.end());
        before.keep(std::move(seen));
    }
    return sourceTriangles;
}

}

namespace {

// Puts the far mesh into the scene with its one placement, and gives its triangles.
long long addFarMesh(NativeScene& scene, NativeMesh mesh, const NativeExportShaping& shaping) {
    nativekit::computeBounds(mesh);
    setMeshHash(mesh);
    const long long triangles = meshTriangles(mesh);
    NativeInstance instance;
    instance.mesh = addSceneMesh(scene, std::move(mesh));
    instance.object = shaping.stem + "_Far";
    instance.kind = "far";
    instance.group = "far";
    instance.minDistance = shaping.farBudget.distance;
    scene.instances.push_back(std::move(instance));
    return triangles;
}

}

std::string farColourFileName(const std::string& stem) { return stem + "_Far_BaseColor.png"; }

std::string farGlowFileName(const std::string& stem) { return stem + "_Far_Glow.png"; }

std::string farMaterialKey(const std::string& stem) { return stem + "_Far"; }

nativefar::RoomTable nativefar::roomTableOf(const NativeScene& scene) { return roomsOf(scene); }

long long makeNativeFarMesh(NativeScene& scene, const BuildPlan* plan, const NativeExportShaping& shaping) {
    return makeNativeFarMesh(scene, plan, shaping, nullptr);
}

long long makeNativeFarMesh(NativeScene& scene, const BuildPlan* plan, const NativeExportShaping& shaping, NativeFarBake* bake) {
    FarMesh far;
    std::optional<BakeMaterials> bakeMaterials;
    if (bake != nullptr) bakeMaterials.emplace(scene);
    for (const NativeMesh& m : scene.meshes) {
        if (!m.uvs.empty() && m.uvs[0].size() == m.positions.size()) {
            far.hasUv = true;
            break;
        }
    }
    long long sourceTriangles = 0;
    std::size_t total = 0;
    if (bake != nullptr) {
        // Only what can be seen from outside goes into the far version and the bake: the inner faces of walls and the
        // tops of ceilings under a roof would only fill the picture with rooms.
        sourceTriangles = gatherSeen(far, scene, plan, *bakeMaterials, bake->seenFile, total);
    } else {
        double lowest = 1e300;
        for (const NativeInstance& instance : scene.instances) {
            if (!isSourceKind(instance.kind) || instance.interior || instance.mesh >= scene.meshes.size()) {
                continue;
            }
            const NativeMesh& mesh = scene.meshes[instance.mesh];
            const bool flip = determinant(instance.transform) < 0.0;
            const bool hasUv = !mesh.uvs.empty() && mesh.uvs[0].size() == mesh.positions.size();
            for (std::size_t submesh = 0; submesh < mesh.submeshes.size(); ++submesh) {
                const NativeSubmesh& sub = mesh.submeshes[submesh];
                FarRun& run = far.run(sub.slot);
                for (std::uint32_t k = sub.firstIndex; k + 2 < sub.firstIndex + sub.indexCount; k += 3) {
                    std::uint32_t order[3] = {k, k + 1, k + 2};
                    if (flip) {
                        std::swap(order[1], order[2]);
                    }
                    Vec3 p[3];
                    for (int c = 0; c < 3; ++c) {
                        p[c] = apply(instance.transform, nativekit::toVec(mesh.positions[mesh.indices[order[c]]]));
                        lowest = std::min(lowest, p[c].z);
                    }
                    const Vec3 n = nativekit::triangleNormal(p[0], p[1], p[2]);
                    for (int c = 0; c < 3; ++c) {
                        const std::uint32_t source = mesh.indices[order[c]];
                        addCorner(run, p[c], n, hasUv ? mesh.uvs[0][source] : Float2{}, far.hasUv);
                    }
                    run.materials.push_back(-1);
                }
            }
        }
        if (plan != nullptr) {
            addBackPlanes(far, *plan, -1);
        }
        // The underside, which nobody sees from far away, goes.
        for (FarRun& run : far.runs) {
            FarRun kept;
            kept.slot = run.slot;
            for (std::size_t k = 0; k + 2 < run.positions.size(); k += 3) {
                const Vec3 a = nativekit::toVec(run.positions[k]);
                const Vec3 b = nativekit::toVec(run.positions[k + 1]);
                const Vec3 c = nativekit::toVec(run.positions[k + 2]);
                const Vec3 n = nativekit::triangleNormal(a, b, c);
                if (n.z < kUndersideNormal && a.z - lowest < kUndersideHeight && b.z - lowest < kUndersideHeight &&
                    c.z - lowest < kUndersideHeight) {
                    continue;
                }
                for (std::size_t c2 = 0; c2 < 3; ++c2) {
                    kept.indices.push_back(static_cast<std::uint32_t>(kept.positions.size()));
                    kept.positions.push_back(run.positions[k + c2]);
                    kept.normals.push_back(run.normals[k + c2]);
                    if (far.hasUv) {
                        kept.uvs.push_back(run.uvs[k + c2]);
                    }
                }
                kept.materials.push_back(k / 3 < run.materials.size() ? run.materials[k / 3] : -1);
            }
            run = std::move(kept);
            total += run.indices.size() / 3;
        }
    }
    if (total == 0) {
        return 0;
    }
    // One mesh from the runs, then simplified a run at a time with borders locked until it fits.
    NativeMesh mesh;
    mesh.name = "SM_" + shaping.stem + "_Far";
    if (far.hasUv) {
        mesh.uvs.emplace_back();
    }
    std::vector<std::vector<std::uint32_t>> runIndices;
    for (const FarRun& run : far.runs) {
        const auto base = static_cast<std::uint32_t>(mesh.positions.size());
        mesh.positions.insert(mesh.positions.end(), run.positions.begin(), run.positions.end());
        mesh.normals.insert(mesh.normals.end(), run.normals.begin(), run.normals.end());
        if (far.hasUv) {
            mesh.uvs[0].insert(mesh.uvs[0].end(), run.uvs.begin(), run.uvs.end());
        }
        std::vector<std::uint32_t> idx;
        for (std::uint32_t i : run.indices) {
            idx.push_back(base + i);
        }
        runIndices.push_back(std::move(idx));
    }
    // The runs hold every triangle with its own three vertices, so nothing is joined and the simplifier could collapse
    // nothing. Corners at one place with one UV become one vertex first (the first one's normal stays).
    {
        std::map<std::tuple<float, float, float, float, float>, std::uint32_t> joined;
        std::vector<std::uint32_t> remap(mesh.positions.size());
        NativeMesh welded;
        if (far.hasUv) {
            welded.uvs.emplace_back();
        }
        for (std::size_t v = 0; v < mesh.positions.size(); ++v) {
            const Float3 p = mesh.positions[v];
            const Float2 uv = far.hasUv ? mesh.uvs[0][v] : Float2{};
            const auto found = joined.emplace(std::make_tuple(p.x, p.y, p.z, uv.x, uv.y), static_cast<std::uint32_t>(welded.positions.size()));
            if (found.second) {
                welded.positions.push_back(p);
                welded.normals.push_back(mesh.normals[v]);
                if (far.hasUv) {
                    welded.uvs[0].push_back(uv);
                }
            }
            remap[v] = found.first->second;
        }
        for (auto& idx : runIndices) {
            for (std::uint32_t& i : idx) {
                i = remap[i];
            }
        }
        welded.name = mesh.name;
        mesh = std::move(welded);
    }
    const std::size_t wanted = static_cast<std::size_t>(std::max(shaping.farBudget.triangles, 1));
    std::vector<std::vector<std::uint32_t>> best = runIndices;
    // With a baked picture there is one material, so the whole far mesh is simplified at once: corners that share a place
    // are one point whatever their UV, which leaves far fewer locked borders than a run at a time.
    std::vector<Float3> joinedPoints;
    std::vector<std::uint32_t> joinedIndices;
    if (bake != nullptr) {
        std::map<std::tuple<float, float, float>, std::uint32_t> places;
        for (const auto& idx : runIndices) {
            for (const std::uint32_t i : idx) {
                const Float3 p = mesh.positions[i];
                const auto found = places.emplace(std::make_tuple(p.x, p.y, p.z), static_cast<std::uint32_t>(joinedPoints.size()));
                if (found.second) joinedPoints.push_back(p);
                joinedIndices.push_back(found.first->second);
            }
        }
        const std::size_t count = joinedIndices.size() / 3;
        if (count > wanted) {
            std::vector<std::uint32_t> kept = joinedIndices;
            // Each way is gentler on the shape than the next: locked borders, free borders, edges that may join across
            // separate pieces, then separate pieces smaller than a growing size dropped.
            struct Way {
                unsigned int options;
                float error;
            };
            const auto simplifyWith = [&](const std::vector<std::uint32_t>& input, const Way& way) {
                const std::size_t have = input.size() / 3;
                double ratio = std::max(static_cast<double>(wanted) / static_cast<double>(have), 0.001);
                std::vector<std::uint32_t> made;
                for (int attempt = 0; attempt < kMaxTries; ++attempt) {
                    std::vector<unsigned int> dst(input.size());
                    const std::size_t target = std::max<std::size_t>(3, static_cast<std::size_t>(std::llround(have * ratio)) * 3);
                    float error = 0.0f;
                    const std::size_t n = meshopt_simplify(dst.data(), input.data(), input.size(), &joinedPoints[0].x, joinedPoints.size(),
                                                           sizeof(Float3), target, way.error, way.options, &error);
                    made.assign(dst.begin(), dst.begin() + static_cast<std::ptrdiff_t>(n));
                    const std::size_t produced = n / 3;
                    if (produced <= wanted || ratio <= 0.001) break;
                    ratio = std::max(ratio * (static_cast<double>(wanted) / static_cast<double>(produced)) * 0.95, 0.001);
                }
                return made;
            };
            // The first result that fits and leaves no holes is taken, else the one with the fewest.
            const OutsideLook look(joinedPoints, joinedIndices);
            std::vector<std::uint32_t> fewest;
            double fewestOpen = 2.0;
            const auto whole = [&](const std::vector<std::uint32_t>& made) {
                if (made.empty() || made.size() / 3 > wanted) return false;
                const double open = look.open(made);
                if (open < fewestOpen) {
                    fewestOpen = open;
                    fewest = made;
                }
                return open <= kMostOpen;
            };
            bool fits = false;
            for (const Way& way : {Way{meshopt_SimplifyLockBorder, 0.2f}, Way{0, 1.0f}, Way{meshopt_SimplifyPermissive, 1.0f}}) {
                kept = simplifyWith(joinedIndices, way);
                if (whole(kept)) {
                    fits = true;
                    break;
                }
            }
            if (!fits) {
                // Still too many, because the separate pieces cannot join, or holes: piece by piece.
                std::vector<std::uint32_t> parent(joinedPoints.size());
                for (std::uint32_t i = 0; i < parent.size(); ++i) parent[i] = i;
                const auto find = [&](std::uint32_t i) {
                    while (parent[i] != i) {
                        parent[i] = parent[parent[i]];
                        i = parent[i];
                    }
                    return i;
                };
                for (std::size_t k = 0; k + 2 < joinedIndices.size(); k += 3) {
                    for (std::size_t c = 1; c < 3; ++c) {
                        const std::uint32_t a2 = find(joinedIndices[k]);
                        const std::uint32_t b2 = find(joinedIndices[k + c]);
                        if (a2 != b2) parent[a2] = b2;
                    }
                }
                struct Piece {
                    float size = 0.0f;
                    float lo[3] = {1e30f, 1e30f, 1e30f};
                    float hi[3] = {-1e30f, -1e30f, -1e30f};
                };
                std::map<std::uint32_t, Piece> pieces;
                for (std::uint32_t i = 0; i < joinedPoints.size(); ++i) {
                    Piece& piece = pieces[find(i)];
                    const float c[3] = {joinedPoints[i].x, joinedPoints[i].y, joinedPoints[i].z};
                    for (int axis = 0; axis < 3; ++axis) {
                        piece.lo[axis] = std::min(piece.lo[axis], c[axis]);
                        piece.hi[axis] = std::max(piece.hi[axis], c[axis]);
                    }
                }
                std::vector<std::pair<float, std::uint32_t>> bySize;
                for (auto& [root, piece] : pieces) {
                    const float dx = piece.hi[0] - piece.lo[0];
                    const float dy = piece.hi[1] - piece.lo[1];
                    const float dz = piece.hi[2] - piece.lo[2];
                    bySize.emplace_back(std::sqrt(dx * dx + dy * dy + dz * dz), root);
                }
                std::sort(bySize.begin(), bySize.end());
                std::map<std::uint32_t, std::size_t> rank;
                for (std::size_t r = 0; r < bySize.size(); ++r) rank[bySize[r].second] = r;
                // First every piece is brought down by its own share, with the loose simplifier for a piece the careful one
                // cannot reduce (a leaf of thousands of small faces).
                std::map<std::uint32_t, std::vector<std::uint32_t>> pieceIndices;
                for (std::size_t k = 0; k + 2 < joinedIndices.size(); k += 3) {
                    std::vector<std::uint32_t>& list = pieceIndices[find(joinedIndices[k])];
                    list.insert(list.end(), joinedIndices.begin() + static_cast<std::ptrdiff_t>(k), joinedIndices.begin() + static_cast<std::ptrdiff_t>(k) + 3);
                }
                double share = static_cast<double>(wanted) / static_cast<double>(count);
                // Each piece is simplified with only its own points, in their order, and the two corners of the whole far
                // mesh, which keep the size every error is measured against.
                struct Own {
                    std::vector<std::uint32_t> source;
                    std::vector<Float3> points;
                    std::vector<std::uint32_t> indices;
                };
                Float3 lowest = joinedPoints[0];
                Float3 highest = joinedPoints[0];
                for (const Float3& p : joinedPoints) {
                    lowest = {std::min(lowest.x, p.x), std::min(lowest.y, p.y), std::min(lowest.z, p.z)};
                    highest = {std::max(highest.x, p.x), std::max(highest.y, p.y), std::max(highest.z, p.z)};
                }
                std::vector<const std::vector<std::uint32_t>*> pieceList;
                for (const auto& entry : pieceIndices) pieceList.push_back(&entry.second);
                std::vector<Own> owns(pieceList.size());
                tbb::parallel_for(std::size_t(0), pieceList.size(), [&](std::size_t p) {
                    Own& own = owns[p];
                    own.source = *pieceList[p];
                    std::sort(own.source.begin(), own.source.end());
                    own.source.erase(std::unique(own.source.begin(), own.source.end()), own.source.end());
                    for (const std::uint32_t i : own.source) own.points.push_back(joinedPoints[i]);
                    own.points.push_back(lowest);
                    own.points.push_back(highest);
                    for (const std::uint32_t i : *pieceList[p]) {
                        own.indices.push_back(static_cast<std::uint32_t>(std::lower_bound(own.source.begin(), own.source.end(), i) - own.source.begin()));
                    }
                });
                bool pieceFit = false;
                for (int attempt = 0; attempt < 6 && !pieceFit; ++attempt) {
                    std::vector<std::vector<std::uint32_t>> made(owns.size());
                    tbb::parallel_for(std::size_t(0), owns.size(), [&](std::size_t p) {
                        const Own& own = owns[p];
                        const std::size_t have = own.indices.size() / 3;
                        const std::size_t target = std::max<std::size_t>(4, static_cast<std::size_t>(std::llround(static_cast<double>(have) * share)));
                        if (have <= target) {
                            made[p] = *pieceList[p];
                            return;
                        }
                        std::vector<unsigned int> dst(own.indices.size());
                        std::size_t n = meshopt_simplify(dst.data(), own.indices.data(), own.indices.size(), &own.points[0].x, own.points.size(), sizeof(Float3),
                                                         target * 3, 1.0f, meshopt_SimplifyPermissive, nullptr);
                        if (n / 3 > target * 3 / 2 + 4) {
                            n = meshopt_simplifySloppy(dst.data(), own.indices.data(), own.indices.size(), &own.points[0].x, own.points.size(), sizeof(Float3),
                                                       target * 3, 1.0f, nullptr);
                        }
                        for (std::size_t k = 0; k < n; ++k) made[p].push_back(own.source[dst[k]]);
                    });
                    std::vector<std::uint32_t> all;
                    for (const std::vector<std::uint32_t>& piece : made) all.insert(all.end(), piece.begin(), piece.end());
                    if (all.size() / 3 <= wanted) {
                        kept = std::move(all);
                        pieceFit = true;
                    } else {
                        share *= 0.85 * static_cast<double>(wanted) / static_cast<double>(all.size() / 3);
                    }
                }
                if (pieceFit && whole(kept)) {
                    joinedIndices = std::move(kept);
                    goto simplified;
                }
                // Fronts of more panes than the far version has triangles: flat sheets over the sides of the building.
                whole(flatSheets(joinedPoints, joinedIndices, wanted));
                if (!fewest.empty()) {
                    joinedIndices = std::move(fewest);
                    goto simplified;
                }
                // Nothing fits: the smallest pieces go, as few as it takes.
                const auto without = [&](std::size_t dropped) {
                    std::vector<std::uint32_t> input;
                    for (std::size_t k = 0; k + 2 < joinedIndices.size(); k += 3) {
                        if (rank[find(joinedIndices[k])] >= dropped) input.insert(input.end(), joinedIndices.begin() + static_cast<std::ptrdiff_t>(k), joinedIndices.begin() + static_cast<std::ptrdiff_t>(k) + 3);
                    }
                    return simplifyWith(input, Way{meshopt_SimplifyPermissive, 1.0f});
                };
                std::size_t low = 0;
                std::size_t high = bySize.size() > 1 ? bySize.size() - 1 : 0;
                std::vector<std::uint32_t> good = without(high);
                while (low < high) {
                    const std::size_t middle = (low + high) / 2;
                    std::vector<std::uint32_t> trial = without(middle);
                    if (trial.size() / 3 <= wanted) {
                        high = middle;
                        good = std::move(trial);
                    } else {
                        low = middle + 1;
                    }
                }
                kept = std::move(good);
            }
            joinedIndices = std::move(kept);
        }
    simplified:;
    }
    const auto simplifyPerRun = [&]() {
    double ratio = total <= wanted ? 1.0 : std::max(static_cast<double>(wanted) / static_cast<double>(total), 0.001);
    for (int attempt = 0; attempt < kMaxTries && ratio < 1.0; ++attempt) {
        std::vector<std::vector<std::uint32_t>> made;
        std::size_t produced = 0;
        for (const auto& idx : runIndices) {
            std::vector<unsigned int> dst(idx.size());
            const std::size_t target = std::max<std::size_t>(3, static_cast<std::size_t>(std::llround(idx.size() * ratio / 3.0)) * 3);
            std::size_t n = idx.size();
            if (idx.size() > 12 && target < idx.size()) {
                float error = 0.0f;
                n = meshopt_simplify(dst.data(), idx.data(), idx.size(), &mesh.positions[0].x, mesh.positions.size(),
                                     sizeof(Float3), target, 0.2f, meshopt_SimplifyLockBorder, &error);
                made.emplace_back(dst.begin(), dst.begin() + static_cast<std::ptrdiff_t>(n));
            } else {
                made.push_back(idx);
            }
            produced += made.back().size() / 3;
        }
        best = std::move(made);
        if (produced <= wanted || ratio <= 0.001) {
            break;
        }
        ratio = std::max(ratio * (static_cast<double>(wanted) / static_cast<double>(produced)) * 0.95, 0.001);
    }
    };
    if (bake == nullptr) simplifyPerRun();
    bool unwrapped = false;
    if (bake != nullptr) {
        *bake = NativeFarBake{};
        bake->material = farMaterialKey(shaping.stem);
        bake->sourceTriangles = sourceTriangles;
        nativefar::BakeRequest request;
        std::vector<nativefar::SourceTri> sources;
        const double largest = gatherSources(far, scene, *bakeMaterials, far.hasUv, sources, request.marks);
        request.sources = &sources;
        request.materials = bakeMaterials->list;
        request.wantGlow = !request.marks.empty();
        request.positions = std::move(joinedPoints);
        request.indices = std::move(joinedIndices);
        request.backMaterial = bakeMaterials->back;
        request.size = std::max(shaping.farBudget.textureSize, 16);
        request.reach = std::min(std::max(largest * 0.02, 0.1), 3.0);
        nativefar::BakeResult baked = nativefar::bakeFar(request);
        if (baked.ok) {
            mesh.positions = std::move(baked.positions);
            mesh.normals = std::move(baked.normals);
            mesh.uvs.assign(1, std::move(baked.uvs));
            mesh.indices = std::move(baked.indices);
            NativeSubmesh sub;
            sub.slot = bake->material;
            sub.firstIndex = 0;
            sub.indexCount = static_cast<std::uint32_t>(mesh.indices.size());
            mesh.submeshes.push_back(std::move(sub));
            bake->done = true;
            bake->colour = std::move(baked.colour);
            bake->glow = std::move(baked.glow);
            bake->hasGlow = baked.hasGlow;
            bake->unwrapMs = baked.unwrapMs;
            bake->bakeMs = baked.bakeMs;
            unwrapped = true;
        } else {
            bake->warning = baked.warning;
            simplifyPerRun();
        }
    }
    if (!unwrapped) {
        for (std::size_t r = 0; r < far.runs.size(); ++r) {
            if (best[r].empty()) {
                continue;
            }
            NativeSubmesh sub;
            sub.slot = far.runs[r].slot;
            sub.firstIndex = static_cast<std::uint32_t>(mesh.indices.size());
            mesh.indices.insert(mesh.indices.end(), best[r].begin(), best[r].end());
            sub.indexCount = static_cast<std::uint32_t>(best[r].size());
            mesh.submeshes.push_back(std::move(sub));
        }
    }
    return addFarMesh(scene, std::move(mesh), shaping);
}

namespace {

// Turns a picture into the bytes of a PNG with its three channels as they are. False when it cannot be made.
bool encodePng(const NativeFarImage& image, std::string& png) {
    cv::Mat rgb(image.size, image.size, CV_8UC3, const_cast<std::uint8_t*>(image.rgb.data()));
    cv::Mat bgr;
    cv::cvtColor(rgb, bgr, cv::COLOR_RGB2BGR);
    std::vector<std::uint8_t> bytes;
    if (!cv::imencode(".png", bgr, bytes, {cv::IMWRITE_PNG_COMPRESSION, 1})) return false;
    png.assign(bytes.begin(), bytes.end());
    return true;
}

// Saves the bytes of a picture.
Status writePng(const std::filesystem::path& file, const std::string& png) {
    if (png.empty()) return fail(ErrorCode::CannotWrite, "The far picture " + pathToUtf8(file) + " could not be made.");
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(png.data(), static_cast<std::streamsize>(png.size()));
    out.close();
    if (!out) return fail(ErrorCode::CannotWrite, "The file " + pathToUtf8(file) + " could not be written.");
    return {};
}

LibraryTexture textureOf(const std::filesystem::path& staged, const std::filesystem::path& final, const std::string& role,
                         const std::string& colourSpace, int size) {
    LibraryTexture t;
    t.file = final;
    t.role = role;
    t.colourSpace = colourSpace;
    t.bits = 8;
    t.width = size;
    t.height = size;
    const FileHash hash = sha256OfFile(staged);
    if (hash.status.ok() && hash.sha256.size() >= 16) t.hash = hash.sha256.substr(0, 16);
    return t;
}

// A far version with its pictures, as it is kept between exports.
struct KeptFar {
    NativeMesh mesh;
    long long sourceTriangles = 0;
    int colourSize = 0;
    int glowSize = 0;
    bool hasGlow = false;
    std::string colour; // the bytes of the PNG files
    std::string glow;
};

// The bytes of a far version for its file.
std::string packFar(const KeptFar& far) {
    keptwork::Packer out;
    out.list(far.mesh.positions);
    out.list(far.mesh.normals);
    out.list(far.mesh.uvs.front());
    out.list(far.mesh.indices);
    out.value(far.sourceTriangles);
    out.value(far.colourSize);
    out.value(far.glowSize);
    out.value(static_cast<char>(far.hasGlow ? 1 : 0));
    out.text(far.colour);
    out.text(far.glow);
    return std::move(out.bytes);
}

// The far version of an earlier export, when it was made from the same building.
std::optional<KeptFar> keptFar(const std::filesystem::path& file, const std::string& inputs, const NativeExportShaping& shaping) {
    if (inputs.empty()) return std::nullopt;
    const std::optional<std::string> bytes = keptwork::readKept(file, inputs);
    if (!bytes) return std::nullopt;
    keptwork::Unpacker in(*bytes);
    KeptFar far;
    far.mesh.name = "SM_" + shaping.stem + "_Far";
    far.mesh.positions = in.list<Float3>();
    far.mesh.normals = in.list<Float3>();
    far.mesh.uvs.push_back(in.list<Float2>());
    far.mesh.indices = in.list<std::uint32_t>();
    far.sourceTriangles = in.value<long long>();
    far.colourSize = in.value<int>();
    far.glowSize = in.value<int>();
    far.hasGlow = in.value<char>() != 0;
    far.colour = in.text();
    far.glow = in.text();
    if (!in.finished() || far.colour.empty() || (far.hasGlow && far.glow.empty()) || far.mesh.indices.empty()) return std::nullopt;
    NativeSubmesh sub;
    sub.slot = farMaterialKey(shaping.stem);
    sub.indexCount = static_cast<std::uint32_t>(far.mesh.indices.size());
    far.mesh.submeshes.push_back(std::move(sub));
    return far;
}

class FarProxyStep final : public NativeStep {
public:
    std::string_view id() const override { return "far_proxy"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return kFarOrder; }

    Status run(NativeBuildContext& context) const override {
        const NativeExportShaping& shaping = context.shaping;
        if (!shaping.farMesh || !shaping.farBudget.enabled) {
            return {};
        }
        const BuildPlan* plan = context.input != nullptr ? context.input->plan : nullptr;
        nativeexport::State* state = nativeexport::g_state;
        if (state != nullptr && !state->link && !state->staging.empty()) return nativeexport::writeFarFile(context, *state);
        if (state == nullptr || state->staging.empty()) {
            makeNativeFarMesh(context.scene, plan, shaping);
            return {};
        }
        // A send to an engine gets the baked picture and the window glow with the far mesh, written into the bundle's
        // Textures folder and listed as the far material's textures.
        NativeFarBake bake;
        const std::size_t before = context.scene.instances.size();
        const std::size_t meshesBefore = context.scene.meshes.size();
        const std::filesystem::path keptFile = state->work.empty() ? std::filesystem::path() : state->work / "kept" / "far_version.bin";
        const std::string inputs = keptFile.empty() ? std::string() : farInputs(context.scene, plan, shaping);
        std::optional<KeptFar> kept = keptFar(keptFile, inputs, shaping);
        const bool again = kept.has_value();
        long long triangles = 0;
        if (kept) {
            bake.done = true;
            bake.material = farMaterialKey(shaping.stem);
            bake.sourceTriangles = kept->sourceTriangles;
            bake.colour.size = kept->colourSize;
            bake.glow.size = kept->glowSize;
            bake.hasGlow = kept->hasGlow;
            triangles = addFarMesh(context.scene, std::move(kept->mesh), shaping);
        } else {
            if (!keptFile.empty()) bake.seenFile = keptFile.parent_path() / "far_seen.bin";
            triangles = makeNativeFarMesh(context.scene, plan, shaping, &bake);
        }
        if (!bake.done) {
            // Without its picture the engine cannot show the far version, so the send has none.
            context.scene.instances.resize(before);
            context.scene.meshes.resize(meshesBefore);
            if (!bake.warning.empty()) {
                nativekit::report(context, "far_proxy", "far_bake_failed", BuildSeverity::Warning,
                                  "The far version has no baked picture: " + bake.warning + ".", {}, {});
            }
            return {};
        }
        namespace fs = std::filesystem;
        const std::string colourName = farColourFileName(shaping.stem);
        const std::string glowName = farGlowFileName(shaping.stem);
        const fs::path folder = state->staging / "Textures";
        std::error_code ec;
        fs::create_directories(folder, ec);
        if (!again) {
            kept.emplace();
            kept->sourceTriangles = bake.sourceTriangles;
            kept->colourSize = bake.colour.size;
            kept->glowSize = bake.glow.size;
            kept->hasGlow = bake.hasGlow;
        }
        Status colourStatus;
        Status glowStatus;
        tbb::parallel_invoke(
            [&] {
                if (!again && !encodePng(bake.colour, kept->colour)) kept->colour.clear();
                colourStatus = writePng(folder / pathFromUtf8(colourName), kept->colour);
            },
            [&] {
                if (!bake.hasGlow) return;
                if (!again && !encodePng(bake.glow, kept->glow)) kept->glow.clear();
                glowStatus = writePng(folder / pathFromUtf8(glowName), kept->glow);
            });
        if (!colourStatus.ok()) return colourStatus;
        if (!glowStatus.ok()) return glowStatus;
        if (!again && !inputs.empty()) {
            kept->mesh = context.scene.meshes[context.scene.instances.back().mesh];
            if (kept->mesh.uvs.size() == 1) keptwork::writeKept(keptFile, inputs, packFar(*kept));
        }
        const fs::path finalFolder = state->outputRoot / "Textures";
        NativeMaterial material;
        material.key = bake.material;
        material.slot = bake.material;
        material.roughness = 0.9f;
        material.metallic = 0.0f;
        material.textures.push_back(textureOf(folder / pathFromUtf8(colourName), finalFolder / pathFromUtf8(colourName), "base_color", "srgb",
                                              bake.colour.size));
        state->textureFile[material.textures.back().hash] = "Textures/" + colourName;
        if (bake.hasGlow) {
            material.textures.push_back(textureOf(folder / pathFromUtf8(glowName), finalFolder / pathFromUtf8(glowName), "far_glow", "linear",
                                                  bake.glow.size));
            state->textureFile[material.textures.back().hash] = "Textures/" + glowName;
        }
        Sha1 sha;
        sha.add(material.key);
        for (const LibraryTexture& t : material.textures) {
            sha.add(t.role);
            sha.add(t.hash);
        }
        material.hash = sha.finish();
        bool replaced = false;
        for (NativeMaterial& m : context.scene.materials) {
            if (m.key == material.key) {
                m = material;
                replaced = true;
            }
        }
        if (!replaced) context.scene.materials.push_back(std::move(material));
        ExportFarOutput output;
        output.file = context.scene.building + std::string(kLinkBundleSuffix);
        output.texture = colourName;
        output.textureSize = bake.colour.size;
        output.triangles = triangles;
        output.sourceTriangles = bake.sourceTriangles;
        output.distance = shaping.farBudget.distance;
        state->farOutput = std::move(output);
        return {};
    }
};

const NativeStepRegistrar kFarRegistrar(std::make_unique<FarProxyStep>());

}

}
