#include "PartShapes.h"
#include "StepSupport.h"

#include <algorithm>
#include <limits>
#include <map>
#include <oneapi/tbb/parallel_for.h>
#include <optional>
#include <set>

namespace plynth {

namespace {

using namespace nativegeo;
using namespace nativesteps;

constexpr int kTrimOrder = 350;

// The sliver rules of trim_slivers.py and fair_triangles.py.
constexpr double kSliverRatio = 50.0;
constexpr double kSliverArea = 1e-4;
constexpr double kWeldDistance = 1e-4;
constexpr double kEdgeMargin = 0.02;
constexpr int kMaxPasses = 4;
constexpr std::size_t kMaxCorners = 48;
constexpr double kOnLine = 1e-9;
constexpr double kInfinity = std::numeric_limits<double>::infinity();

using Triple = std::array<std::size_t, 3>;

// Says whether the triangle of three points is a sliver.
bool isSliver(Vec3 a, Vec3 b, Vec3 c)
{
    const double longest = std::max({length(sub(b, a)), length(sub(c, b)), length(sub(a, c))});
    const double twice = length(cross(sub(b, a), sub(c, a)));
    if (longest <= 0.0) return false;
    return twice * 0.5 < kSliverArea && longest * longest > kSliverRatio * twice;
}

// The face's points laid flat in its own plane, turning the same way as the face. Empty when the face has no area.
std::vector<Vec2> flatten(const std::vector<Vec3>& points)
{
    double nx = 0.0, ny = 0.0, nz = 0.0;
    const std::size_t count = points.size();
    for (std::size_t i = 0; i < count; ++i) {
        const Vec3 p = points[i];
        const Vec3 q = points[(i + 1) % count];
        nx += (p.y - q.y) * (p.z + q.z);
        ny += (p.z - q.z) * (p.x + q.x);
        nz += (p.x - q.x) * (p.y + q.y);
    }
    const double size = std::sqrt(nx * nx + ny * ny + nz * nz);
    if (size == 0.0) return {};
    const Vec3 n{nx / size, ny / size, nz / size};
    const Vec3 helper = std::fabs(n.x) < 0.9 ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
    Vec3 a = cross(n, helper);
    const double aSize = length(a);
    a = {a.x / aSize, a.y / aSize, a.z / aSize};
    const Vec3 b = cross(n, a);
    std::vector<Vec2> out;
    for (const Vec3& p : points) out.push_back({dot(p, a), dot(p, b)});
    return out;
}

// Twice the signed area of a flat triangle, positive when it turns left.
double turn(Vec2 a, Vec2 b, Vec2 c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); }

// How many times the longest edge of a flat triangle is longer than its height: infinite with no area.
double thinness(Vec2 a, Vec2 b, Vec2 c)
{
    const double longest = std::max({(b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y),
                                     (c.x - b.x) * (c.x - b.x) + (c.y - b.y) * (c.y - b.y),
                                     (a.x - c.x) * (a.x - c.x) + (a.y - c.y) * (a.y - c.y)});
    const double twice = turn(a, b, c);
    if (twice <= 0.0) return kInfinity;
    return longest / twice;
}

bool sameVec(Vec2 a, Vec2 b) { return a.x == b.x && a.y == b.y; }

// Says whether segments p-q and r-s cross or touch, other than at a shared end.
bool meet(Vec2 p, Vec2 q, Vec2 r, Vec2 s, double eps)
{
    const double d1 = turn(r, s, p), d2 = turn(r, s, q);
    const double d3 = turn(p, q, r), d4 = turn(p, q, s);
    if (((d1 > eps && d2 < -eps) || (d1 < -eps && d2 > eps)) && ((d3 > eps && d4 < -eps) || (d3 < -eps && d4 > eps))) return true;
    struct Case {
        Vec2 a, b, c;
        double d;
    };
    for (const Case& k : {Case{r, s, p, d1}, Case{r, s, q, d2}, Case{p, q, r, d3}, Case{p, q, s, d4}}) {
        if (std::fabs(k.d) <= eps && !sameVec(k.c, k.a) && !sameVec(k.c, k.b) &&
            std::min(k.a.x, k.b.x) - 1e-15 <= k.c.x && k.c.x <= std::max(k.a.x, k.b.x) + 1e-15 &&
            std::min(k.a.y, k.b.y) - 1e-15 <= k.c.y && k.c.y <= std::max(k.a.y, k.b.y) + 1e-15) {
            return true;
        }
    }
    return false;
}

// Says whether the line from corner i to corner j runs inside the face.
bool inside(const std::vector<Vec2>& flat, std::size_t i, std::size_t j, double eps)
{
    const std::size_t count = flat.size();
    for (const auto& [a, b] : {std::pair{i, j}, std::pair{j, i}}) {
        const Vec2 prev = flat[(a + count - 1) % count], here = flat[a], next = flat[(a + 1) % count], there = flat[b];
        if (turn(here, next, prev) >= 0.0) {
            if (!(turn(here, there, prev) > eps && turn(there, here, next) > eps)) return false;
        } else if (turn(here, there, next) >= -eps && turn(there, here, prev) >= -eps) {
            return false;
        }
    }
    const Vec2 p = flat[i], q = flat[j];
    for (std::size_t k = 0; k < count; ++k) {
        const std::size_t k1 = (k + 1) % count;
        if (k == i || k == j || k1 == i || k1 == j) continue;
        if (meet(p, q, flat[k], flat[k1], eps)) return false;
    }
    return true;
}

// The triangles that split a flat face of points so its thinnest triangle is as fat as it can be, ties going to the
// smaller sum of thinness (fair_triangles.triangles). Nullopt when the face has too many corners, no area or no split
// without crossing edges.
std::optional<std::vector<Triple>> fairTriangles(const std::vector<Vec3>& points)
{
    const std::size_t count = points.size();
    if (count < 3 || count > kMaxCorners) return std::nullopt;
    if (count == 3) return std::vector<Triple>{{0, 1, 2}};
    const std::vector<Vec2> flat = flatten(points);
    if (flat.empty()) return std::nullopt;
    double minX = flat[0].x, maxX = flat[0].x, minY = flat[0].y, maxY = flat[0].y;
    for (const Vec2& p : flat) {
        minX = std::min(minX, p.x);
        maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y);
        maxY = std::max(maxY, p.y);
    }
    const double size = std::max(maxX - minX, maxY - minY);
    const double eps = kOnLine * size * size;
    std::set<std::pair<double, double>> distinct;
    for (const Vec2& p : flat) distinct.insert({p.x, p.y});
    if (distinct.size() != count) return std::nullopt;

    std::vector<std::vector<char>> usable(count, std::vector<char>(count, 0));
    for (std::size_t i = 0; i < count; ++i) {
        usable[i][(i + 1) % count] = usable[(i + 1) % count][i] = 1;
        for (std::size_t j = i + 2; j < count; ++j) {
            if (i == 0 && j == count - 1) continue;
            usable[i][j] = usable[j][i] = inside(flat, i, j, eps) ? 1 : 0;
        }
    }
    using Cost = std::pair<double, double>;
    std::vector<std::vector<std::optional<Cost>>> best(count, std::vector<std::optional<Cost>>(count));
    std::vector<std::vector<std::size_t>> choice(count, std::vector<std::size_t>(count, 0));
    for (std::size_t gap = 2; gap < count; ++gap) {
        for (std::size_t i = 0; i + gap < count; ++i) {
            const std::size_t j = i + gap;
            if (!usable[i][j]) continue;
            std::optional<Cost> found;
            for (std::size_t k = i + 1; k < j; ++k) {
                if (!usable[i][k] || !usable[k][j]) continue;
                if ((k - i > 1 && !best[i][k]) || (j - k > 1 && !best[k][j])) continue;
                const Cost left = k - i > 1 ? *best[i][k] : Cost{0.0, 0.0};
                const Cost right = j - k > 1 ? *best[k][j] : Cost{0.0, 0.0};
                const double own = thinness(flat[i], flat[k], flat[j]);
                const Cost cost{std::max({left.first, right.first, own}), left.second + right.second + std::min(own, 1e12)};
                if (!found || cost < *found) {
                    found = cost;
                    choice[i][j] = k;
                }
            }
            if (found) best[i][j] = found;
        }
    }
    if (!best[0][count - 1] || best[0][count - 1]->first == kInfinity) return std::nullopt;
    std::vector<Triple> out;
    std::vector<std::pair<std::size_t, std::size_t>> stack{{0, count - 1}};
    while (!stack.empty()) {
        const auto [i, j] = stack.back();
        stack.pop_back();
        if (j - i < 2) continue;
        const std::size_t k = choice[i][j];
        out.push_back({i, k, j});
        stack.push_back({i, k});
        stack.push_back({k, j});
    }
    return out;
}

// The triangles a face of points splits into: the fair split for more than four corners, the first diagonal for four
// and the face itself for three (trim_slivers.face_triangles).
std::vector<Triple> faceTriangles(const std::vector<Vec3>& points)
{
    const std::size_t count = points.size();
    if (count > 4) {
        if (auto tris = fairTriangles(points)) return std::move(*tris);
        std::vector<Triple> fan;
        for (std::size_t i = 1; i + 1 < count; ++i) fan.push_back({0, i, i + 1});
        return fan;
    }
    if (count == 4) return {{0, 1, 2}, {0, 2, 3}};
    if (count == 3) return {{0, 1, 2}};
    return {};
}

int faceSlivers(const std::vector<Vec3>& points)
{
    int n = 0;
    for (const Triple& t : faceTriangles(points)) n += isSliver(points[t[0]], points[t[1]], points[t[2]]) ? 1 : 0;
    return n;
}

int meshSlivers(const SweepMeshData& mesh)
{
    int n = 0;
    for (const auto& face : mesh.faces) {
        std::vector<Vec3> points;
        for (const std::size_t i : face) points.push_back(mesh.vertices[i]);
        n += faceSlivers(points);
    }
    return n;
}

// Makes the points that lie closer than kWeldDistance one point, keeping the first, and drops the corners a face then
// repeats and the faces left with fewer than three corners or made twice (trim_slivers.weld_close).
SweepMeshData weldClose(const SweepMeshData& mesh)
{
    const std::vector<Vec3>& vertices = mesh.vertices;
    std::map<std::array<long long, 3>, std::vector<std::size_t>> grid;
    std::vector<std::size_t> target(vertices.size());
    bool welded = false;
    for (std::size_t index = 0; index < vertices.size(); ++index) {
        target[index] = index;
        const Vec3 point = vertices[index];
        const std::array<long long, 3> key{static_cast<long long>(std::floor(point.x / kWeldDistance)),
                                           static_cast<long long>(std::floor(point.y / kWeldDistance)),
                                           static_cast<long long>(std::floor(point.z / kWeldDistance))};
        std::optional<std::size_t> found;
        for (int dx = -1; dx <= 1; ++dx) {
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dz = -1; dz <= 1; ++dz) {
                    const auto at = grid.find({key[0] + dx, key[1] + dy, key[2] + dz});
                    if (at == grid.end()) continue;
                    for (const std::size_t other : at->second) {
                        if (length(sub(vertices[other], point)) < kWeldDistance && (!found || other < *found)) found = other;
                    }
                }
            }
        }
        if (found) {
            target[index] = *found;
            welded = true;
        } else {
            grid[key].push_back(index);
        }
    }
    if (!welded) return mesh;
    const std::set<std::size_t> used(target.begin(), target.end());
    std::map<std::size_t, std::size_t> renumber;
    SweepMeshData out;
    for (const std::size_t old : used) {
        renumber[old] = out.vertices.size();
        out.vertices.push_back(vertices[old]);
    }
    std::set<std::vector<std::size_t>> seen;
    for (std::size_t f = 0; f < mesh.faces.size(); ++f) {
        std::vector<std::size_t> kept;
        std::vector<Vec2> keptUvs;
        for (std::size_t c = 0; c < mesh.faces[f].size(); ++c) {
            const std::size_t point = renumber[target[mesh.faces[f][c]]];
            if (!kept.empty() && kept.back() == point) continue;
            kept.push_back(point);
            keptUvs.push_back(mesh.uvs[f][c]);
        }
        while (kept.size() > 1 && kept.front() == kept.back()) {
            kept.pop_back();
            keptUvs.pop_back();
        }
        if (kept.size() < 3) continue;
        std::vector<std::size_t> sorted = kept;
        std::sort(sorted.begin(), sorted.end());
        if (std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end() || !seen.insert(sorted).second) continue;
        out.faces.push_back(std::move(kept));
        out.uvs.push_back(std::move(keptUvs));
    }
    return out;
}

// The share of the way from p to q of the point on the edge nearest to tip, or nullopt when it lies too near an end.
std::optional<double> foot(Vec3 p, Vec3 q, Vec3 tip)
{
    const Vec3 edge = sub(q, p);
    const double length2 = dot(edge, edge);
    if (length2 <= 0.0) return std::nullopt;
    const double t = dot(sub(tip, p), edge) / length2;
    if (t <= kEdgeMargin || t >= 1.0 - kEdgeMargin) return std::nullopt;
    return t;
}

// Puts a new point at share t of the edge from p to q on every face that has that edge, when those faces then split
// into fewer slivers. True when it did.
bool trySplit(SweepMeshData& mesh, std::size_t p, std::size_t q, double t)
{
    struct Touch {
        std::size_t index, at;
        double share;
    };
    std::vector<Touch> touched;
    for (std::size_t index = 0; index < mesh.faces.size(); ++index) {
        const auto& face = mesh.faces[index];
        const std::size_t count = face.size();
        for (std::size_t at = 0; at < count; ++at) {
            const std::size_t next = face[(at + 1) % count];
            if ((face[at] == p && next == q) || (face[at] == q && next == p)) {
                touched.push_back({index, at, face[at] == p ? t : 1.0 - t});
                break;
            }
        }
    }
    if (touched.empty()) return false;
    const std::size_t created = mesh.vertices.size();
    const Vec3 a = mesh.vertices[p], b = mesh.vertices[q];
    const Vec3 point{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
    int before = 0, after = 0;
    struct Trial {
        std::size_t index;
        std::vector<std::size_t> face;
        std::vector<Vec2> corners;
    };
    std::vector<Trial> trial;
    for (const Touch& touch : touched) {
        std::vector<std::size_t> face = mesh.faces[touch.index];
        std::vector<Vec2> corners = mesh.uvs[touch.index];
        std::vector<Vec3> points;
        for (const std::size_t i : face) points.push_back(mesh.vertices[i]);
        before += faceSlivers(points);
        const std::size_t following = (touch.at + 1) % face.size();
        const Vec2 c0 = corners[touch.at], c1 = corners[following];
        face.insert(face.begin() + static_cast<std::ptrdiff_t>(touch.at + 1), created);
        corners.insert(corners.begin() + static_cast<std::ptrdiff_t>(touch.at + 1),
                       Vec2{c0.x + (c1.x - c0.x) * touch.share, c0.y + (c1.y - c0.y) * touch.share});
        std::vector<Vec3> grown;
        for (const std::size_t i : face) grown.push_back(i != created ? mesh.vertices[i] : point);
        after += faceSlivers(grown);
        trial.push_back({touch.index, std::move(face), std::move(corners)});
    }
    if (after >= before) return false;
    mesh.vertices.push_back(point);
    for (Trial& k : trial) {
        mesh.faces[k.index] = std::move(k.face);
        mesh.uvs[k.index] = std::move(k.corners);
    }
    return true;
}

// Adds a point on the long edge of each sliver an end face still splits into (trim_slivers.split_end_slivers).
SweepMeshData splitEndSlivers(SweepMeshData mesh)
{
    for (int pass = 0; pass < kMaxPasses; ++pass) {
        bool added = false;
        for (std::size_t index = 0; index < mesh.faces.size() && !added; ++index) {
            const std::vector<std::size_t> face = mesh.faces[index];
            if (face.size() <= 4) continue;
            std::vector<Vec3> points;
            for (const std::size_t i : face) points.push_back(mesh.vertices[i]);
            const std::size_t n = face.size();
            for (const Triple& tri : faceTriangles(points)) {
                if (!isSliver(points[tri[0]], points[tri[1]], points[tri[2]])) continue;
                const Triple pairs[3] = {{tri[0], tri[1], tri[2]}, {tri[1], tri[2], tri[0]}, {tri[2], tri[0], tri[1]}};
                Triple pick = pairs[0];
                double longest = length(sub(points[pick[1]], points[pick[0]]));
                for (int k = 1; k < 3; ++k) {
                    const double len = length(sub(points[pairs[k][1]], points[pairs[k][0]]));
                    if (len > longest) {
                        longest = len;
                        pick = pairs[k];
                    }
                }
                const std::size_t i = pick[0], j = pick[1], tip = pick[2];
                if ((i + 1) % n != j && (j + 1) % n != i) continue;
                const std::size_t at = (i + 1) % n == j ? i : j;
                const std::size_t p = face[at], q = face[(at + 1) % n];
                const std::optional<double> t = foot(mesh.vertices[p], mesh.vertices[q], points[tip]);
                if (!t) continue;
                if (trySplit(mesh, p, q, *t)) {
                    added = true;
                    break;
                }
            }
        }
        if (!added) break;
    }
    return mesh;
}

// The mesh of a sweep without the slivers it can lose: close points welded, then points added on end faces. Returned
// unchanged when it had no sliver to start with, and also when the work leaves more (trim_slivers.tidy).
SweepMeshData tidy(SweepMeshData mesh)
{
    const int before = meshSlivers(mesh);
    if (before == 0) return mesh;
    SweepMeshData out = splitEndSlivers(weldClose(mesh));
    return meshSlivers(out) < before ? out : mesh;
}

// The reason a sweep cannot be used, in the words of sweep_mesh.check_sections, or empty when it can.
std::string sweepProblem(const Sweep& sweep)
{
    if (sweep.sections.size() < 2) return "A sweep needs at least two sections.";
    const std::size_t count = sweep.sections.front().size();
    if (count < 3) return "Every section of a sweep needs at least three points.";
    for (const auto& ring : sweep.sections) {
        if (ring.size() != count) return "Every section of a sweep needs the same number of points.";
        for (const Vec3& p : ring) {
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return "A sweep point must be three finite numbers.";
        }
    }
    return {};
}

// One trim entry of a floor: what the job's trim list holds.
struct TrimEntry {
    std::size_t floor = 0;
    std::string kind;       // the trim kind or "railing" or "guard"
    std::string plynthKind; // "trim", "railing" or "guard"
    std::string object;
    Id planId;
    std::string slot;
    const std::vector<Sweep>* sweeps = nullptr;
};

struct TrimResult {
    std::optional<NativeMesh> mesh;
    std::string error;
};

// Makes the mesh of one entry: each sweep tidied, its faces cut into triangles (quads along the first diagonal, bigger
// faces by their best split), all in the entry's slot. Empty mesh when no sweep gave a face.
TrimResult makeTrim(const TrimEntry& entry)
{
    TrimResult result;
    MeshBuilder builder;
    std::size_t faces = 0;
    for (const Sweep& sweep : *entry.sweeps) {
        const std::string why = sweepProblem(sweep);
        if (!why.empty()) {
            result.error = why;
            return result;
        }
        SweepMeshData data;
        if (!sweepMesh(sweep, data)) {
            result.error = "A sweep point must be three finite numbers.";
            return result;
        }
        data = tidy(std::move(data));
        std::vector<Vec3> points;
        std::vector<Vec2> uvs;
        for (std::size_t f = 0; f < data.faces.size(); ++f) {
            std::vector<Vec3> ring;
            for (const std::size_t i : data.faces[f]) ring.push_back(data.vertices[i]);
            ++faces;
            std::vector<Triple> triangles;
            if (ring.size() > 4) {
                if (auto fair = fairTriangles(ring)) {
                    triangles = std::move(*fair);
                } else {
                    for (const auto& t : triangulate(ring, {})) triangles.push_back({static_cast<std::size_t>(t[0]), static_cast<std::size_t>(t[1]), static_cast<std::size_t>(t[2])});
                }
            } else {
                triangles = faceTriangles(ring);
            }
            for (const Triple& t : triangles) {
                for (const std::size_t k : t) {
                    points.push_back(ring[k]);
                    uvs.push_back(data.uvs[f][k]);
                }
            }
        }
        builder.addTrianglesUv(points, uvs, entry.slot);
    }
    if (faces == 0 || builder.empty()) return result;
    result.mesh = builder.take(entry.object);
    return result;
}

class TrimStep final : public NativeStep {
public:
    std::string_view id() const override { return "trim"; }
    NativePhase phase() const override { return NativePhase::Build; }
    int order() const override { return kTrimOrder; }

    // Builds every trim entry of every floor as one object: skirting, cornices, casings, sills, railings and guards.
    Status run(NativeBuildContext& context) const override
    {
        const BuildPlan& plan = *context.input->plan;
        std::vector<TrimEntry> entries;
        for (std::size_t f = 0; f < plan.floors.size() && f < plan.finish.size(); ++f) {
            const FloorFinish& finish = plan.finish[f];
            for (const TrimBuild& t : finish.trim) {
                entries.push_back({f, std::string(trimKindName(t.kind)), "trim", trimObjectName(finish.floor, t.kind), finish.floor,
                                   finish.trimSlot, &t.sweeps});
            }
            for (const StairRailing& r : finish.railings) {
                entries.push_back({f, r.kind, r.kind, railingObjectName(r), r.stair, finish.railingSlot, &r.sweeps});
            }
        }
        std::vector<TrimResult> results(entries.size());
        tbb::parallel_for(std::size_t(0), entries.size(), [&](std::size_t i) {
            if (!context.stop.stop_requested()) results[i] = makeTrim(entries[i]);
        });
        if (context.stop.stop_requested()) return fail(ErrorCode::Cancelled, "The build was cancelled.");

        // The project's own bevel width rounds sills only; every other trim keeps its edges.
        double ownWidth = 0.0;
        if (context.input->project != nullptr && context.input->project->settings.look.bevel) {
            ownWidth = *context.input->project->settings.look.bevel;
        }
        for (std::size_t i = 0; i < entries.size(); ++i) {
            const TrimEntry& entry = entries[i];
            const Id& floor = plan.floors[entry.floor].id;
            if (!results[i].error.empty()) {
                addProblem(context, "trim_failed", BuildSeverity::Warning,
                           "The " + entry.kind + " " + entry.object + " could not be built: " + results[i].error, floor, entry.planId,
                           "trim");
                continue;
            }
            if (!results[i].mesh) continue;
            NativeWorkObject object = workObject(entry.object, entry.plynthKind, entry.planId, floor, "shell", false, std::move(*results[i].mesh));
            // Railings and guards take the plan's pieces in the collision step; every other trim follows its own profile.
            if (entry.plynthKind == "trim") {
                for (const Sweep& sweep : *entry.sweeps) nativecollision::addSweepShape(sweep, object.hulls);
            }
            object.bevel = ownWidth > 0.0 && entry.kind == "sill";
            if (object.bevel) object.bevelWidth = ownWidth;
            context.objects.push_back(std::move(object));
        }
        return {};
    }
};

const NativeStepRegistrar kTrimRegistrar(std::make_unique<TrimStep>());

}

}
