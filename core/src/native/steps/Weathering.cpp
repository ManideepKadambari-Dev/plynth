#include "Weathering.h"

#include "Bevel.h"
#include "Topology.h"

#include "plynth/core/Project.h"

#include <oneapi/tbb/parallel_for.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <optional>
#include <set>
#include <unordered_map>

namespace plynth {

namespace nativeweather {

namespace {

constexpr double kOnPlane = 1e-4;                 // metres a point may lie off a cut line and count as on it
constexpr double kCornerCos = 0.8660254037844387; // faces that meet at 30 degrees or more make a corner

double unit(double v) { return std::clamp(v, 0.0, 1.0); }

// A number from 0 to 1 for a point of the whole number grid, always the same for the same seed.
double lattice(long long x, long long y, long long z, int seed)
{
    const std::uint64_t sum = static_cast<std::uint64_t>(x) * 374761393u + static_cast<std::uint64_t>(y) * 668265263u +
                              static_cast<std::uint64_t>(z) * 2147483647u + static_cast<std::uint64_t>(seed) * 2246822519u;
    std::uint32_t h = static_cast<std::uint32_t>(sum & 0xffffffffu);
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (h & 0xffffffu) / static_cast<double>(0x1000000);
}

// How long the streaks under an opening are, never reaching below the ground.
double streakLength(double bottom, double ground) { return std::max(0.0, std::min(kStreakLength, bottom - ground)); }

// The strongest streak any opening leaves at a point.
double streakAt(Vec3 p, const Paint& paint, double n)
{
    double best = 0.0;
    for (const StreakOpening& o : paint.openings) {
        const double dx = p.x - o.centre.x;
        const double dy = p.y - o.centre.y;
        if (std::fabs(dx * o.right.x + dy * o.right.y) > o.halfThickness + 0.05) continue;
        const double u = dx * o.tangent.x + dy * o.tangent.y;
        best = std::max(best, streak(u, p.z - o.bottom, o.halfWidth, streakLength(o.bottom, paint.ground), paint.look.amount, n));
    }
    return best;
}

// The paint of one corner of a face that weathers. onCorner says it lies on an outside corner of the face.
Float4 colourAt(Vec3 p, bool vertical, bool onCorner, const Paint& paint)
{
    const Weathering& look = paint.look;
    double red = 0.0;
    double green = 0.0;
    double blue = 0.0;
    if (vertical) {
        red = dirt(p.z, paint.ground, look.dirtHeight, look.amount, noise(p.x, p.y, p.z, look.seed));
        if (look.streaks) green = streakAt(p, paint, noise(p.x * 4.0, p.y * 4.0, p.z * 0.5, look.seed + 1));
    }
    if (onCorner && look.edgeWear) blue = unit(look.amount * (0.4 + 0.6 * noise(p.x, p.y, p.z, look.seed + 2, kNoiseCell * 0.5)));
    return {static_cast<float>(red), static_cast<float>(green), static_cast<float>(blue), 1.0f};
}

std::uint64_t pairKey(std::uint32_t a, std::uint32_t b)
{
    return (static_cast<std::uint64_t>(std::min(a, b)) << 32) | std::max(a, b);
}

// A mesh as triangles that know their neighbours, so a cut splits the triangles on both sides of an edge and leaves no
// crack.
class Work {
public:
    Work(const NativeMesh& mesh, const Paint& paint, const ObjectRules& rules) : mesh_(mesh), paint_(paint), rules_(rules)
    {
        const nativekit::Topology topo = nativekit::makeTopology(mesh);
        const std::vector<std::uint32_t> region = nativekit::planarRegions(topo);
        points_ = topo.points;
        regions_.resize(region.empty() ? 0 : *std::max_element(region.begin(), region.end()) + 1);
        const bool hasNormals = mesh.normals.size() == mesh.positions.size();
        for (std::size_t s = 0; s < mesh.submeshes.size(); ++s) {
            const NativeSubmesh& sub = mesh.submeshes[s];
            const auto surface = paint.surfaceOf.find(sub.slot);
            const bool known = surface != paint.surfaceOf.end();
            const bool dirty = known && nativeweather::weathers(surface->second);
            const bool top = rules.wallTops && known && surface->second == "Wall_Top";
            for (std::uint32_t at = sub.firstIndex; at + 2 < sub.firstIndex + sub.indexCount; at += 3) {
                const std::size_t t = at / 3;
                Face face;
                face.submesh = s;
                face.region = region[t];
                face.normal = topo.normals[t];
                face.dirty = dirty;
                face.wallTop = top && std::fabs(face.normal.z) > 0.999;
                for (std::uint32_t k = 0; k < 3; ++k) {
                    const std::uint32_t v = mesh.indices[at + k];
                    Corner& c = face.corners[k];
                    c.point = topo.weld[v];
                    c.place = nativekit::toVec(mesh.positions[v]);
                    c.normal = hasNormals ? nativekit::toVec(mesh.normals[v]) : face.normal;
                    for (std::size_t set = 0; set < c.uv.size() && set < mesh.uvs.size(); ++set) {
                        if (v < mesh.uvs[set].size()) c.uv[set] = mesh.uvs[set][v];
                    }
                }
                any_ = any_ || dirty;
                add(face);
            }
        }
    }

    // True when a face weathers.
    bool any() const { return any_; }

    // Cuts the walls where dirt fades: at the dirt height and at a third of it, so the fade follows a curve.
    void cutDirt()
    {
        const double height = paint_.look.dirtHeight;
        if (height <= 0.0) return;
        for (const double z : {paint_.ground + height / 3.0, paint_.ground + height}) {
            std::vector<std::uint32_t> faces = upright();
            cut(faces, Vec3{0.0, 0.0, 1.0}, z);
        }
    }

    // Cuts the wall faces under one opening: upright lines across its width and a line where the streaks end.
    void cutStreak(const StreakOpening& o)
    {
        const double length = streakLength(o.bottom, paint_.ground);
        if (length <= 0.0 || o.halfWidth <= 0.0) return;
        const double reach = o.halfWidth + 0.02;
        const double depth = o.halfThickness + 0.05;
        Vec3 low{1e300, 1e300, o.bottom - length - 0.01};
        Vec3 high{-1e300, -1e300, o.bottom + 0.01};
        for (const double a : {-reach, reach}) {
            for (const double b : {-depth, depth}) {
                const double x = o.centre.x + o.tangent.x * a + o.right.x * b;
                const double y = o.centre.y + o.tangent.y * a + o.right.y * b;
                low.x = std::min(low.x, x);
                low.y = std::min(low.y, y);
                high.x = std::max(high.x, x);
                high.y = std::max(high.y, y);
            }
        }
        std::vector<std::uint32_t> faces = upright();
        std::erase_if(faces, [&](std::uint32_t f) { return !inBox(faces_[f], low, high); });
        if (faces.empty()) return;
        const Vec3 along{o.tangent.x, o.tangent.y, 0.0};
        const double middle = o.centre.x * o.tangent.x + o.centre.y * o.tangent.y;
        const int pieces = std::max(1, static_cast<int>(std::ceil(2.0 * o.halfWidth / kStreakSpacing - 1e-9)));
        for (int i = 0; i <= pieces; ++i) cut(faces, along, middle - o.halfWidth + 2.0 * o.halfWidth * i / pieces);
        cut(faces, Vec3{0.0, 0.0, 1.0}, o.bottom - length);
    }

    // Cuts a band along each outside corner into the weathered faces beside it, so the wear fades out close to the corner.
    // A face narrower than two bands, such as a bevel strip, is left whole: its far side is a corner too.
    void cutCorners()
    {
        struct Job {
            std::uint32_t a = 0;
            std::uint32_t b = 0;
            std::uint32_t region = 0;
            Vec3 along;
            double length = 0.0;
            Vec3 inward;
            double line = 0.0;
        };
        std::vector<Job> jobs;
        for (const OutsideCorner& corner : corners()) {
            const Vec3 edge = points_[corner.b] - points_[corner.a];
            const double length = nativekit::length(edge);
            if (length < kOnPlane) continue;
            const Vec3 direction = edge * (1.0 / length);
            for (const std::uint32_t f : {corner.first, corner.second}) {
                const Face& face = faces_[f];
                if (!face.dirty) continue;
                Vec3 inward = nativekit::normalized(nativekit::cross(face.normal, direction));
                if (nativekit::length(inward) < 0.5) continue;
                if (nativekit::dot(centre(face) - points_[corner.a], inward) < 0.0) inward = inward * -1.0;
                double low = 1e300;
                double high = -1e300;
                for (const std::uint32_t other : regions_[face.region]) {
                    for (const Corner& c : faces_[other].corners) {
                        const double d = nativekit::dot(points_[c.point], inward);
                        low = std::min(low, d);
                        high = std::max(high, d);
                    }
                }
                if (high - low <= 2.0 * kEdgeBand) continue;
                Job job;
                job.a = corner.a;
                job.b = corner.b;
                job.region = face.region;
                job.along = direction;
                job.length = length;
                job.inward = inward;
                job.line = nativekit::dot(points_[corner.a], inward) + kEdgeBand;
                jobs.push_back(job);
            }
        }
        for (const Job& job : jobs) {
            std::vector<std::uint32_t> faces;
            for (const std::uint32_t f : regions_[job.region]) {
                if (reaches(faces_[f], job.a, job.b, job.along, job.length, job.inward, job.line)) faces.push_back(f);
            }
            cut(faces, job.inward, job.line);
        }
    }

    // The mesh with its cuts and the painted layer.
    NativeMesh painted() const
    {
        const auto cornerKey = [](std::uint32_t region, std::uint32_t point) { return (static_cast<std::uint64_t>(region) << 32) | point; };
        std::set<std::uint64_t> worn;
        if (paint_.look.edgeWear) {
            for (const OutsideCorner& corner : corners()) {
                for (const std::uint32_t f : {corner.first, corner.second}) {
                    worn.insert(cornerKey(faces_[f].region, corner.a));
                    worn.insert(cornerKey(faces_[f].region, corner.b));
                }
            }
        }
        NativeMesh out;
        out.name = mesh_.name;
        out.collision = mesh_.collision;
        out.hulls = mesh_.hulls;
        out.translucent = mesh_.translucent;
        const std::size_t sets = std::min<std::size_t>(mesh_.uvs.size(), 2);
        out.uvs.resize(sets);
        for (std::size_t s = 0; s < mesh_.submeshes.size(); ++s) {
            NativeSubmesh sub;
            sub.slot = mesh_.submeshes[s].slot;
            sub.firstIndex = static_cast<std::uint32_t>(out.indices.size());
            for (const Face& face : faces_) {
                if (face.gone || face.submesh != s) continue;
                const bool vertical = std::fabs(face.normal.z) < kVertical;
                for (const Corner& c : face.corners) {
                    out.indices.push_back(static_cast<std::uint32_t>(out.positions.size()));
                    out.positions.push_back(nativekit::toFloat(c.place));
                    out.normals.push_back(nativekit::toFloat(c.normal));
                    for (std::size_t set = 0; set < sets; ++set) out.uvs[set].push_back(c.uv[set]);
                    const bool onCorner = worn.count(cornerKey(face.region, c.point)) != 0;
                    out.weathering.push_back(face.dirty ? colourAt(c.place, vertical, onCorner, paint_) : Float4{0.0f, 0.0f, 0.0f, 1.0f});
                }
            }
            sub.indexCount = static_cast<std::uint32_t>(out.indices.size()) - sub.firstIndex;
            if (sub.indexCount > 0) out.submeshes.push_back(std::move(sub));
        }
        nativekit::computeBounds(out);
        return out;
    }

private:
    struct Corner {
        std::uint32_t point = 0; // the welded point
        Vec3 place;              // where this corner is, as the mesh had it
        Vec3 normal;
        std::array<Float2, 2> uv{};
    };

    struct Face {
        std::array<Corner, 3> corners;
        std::size_t submesh = 0;
        std::uint32_t region = 0; // the flat face it is part of
        Vec3 normal;
        bool dirty = false; // its surface weathers
        bool wallTop = false;
        bool gone = false; // cut into others
    };

    struct OutsideCorner {
        std::uint32_t first = 0; // the faces beside it
        std::uint32_t second = 0;
        std::uint32_t a = 0; // its ends
        std::uint32_t b = 0;
    };

    void add(const Face& face)
    {
        const std::uint32_t index = static_cast<std::uint32_t>(faces_.size());
        for (std::size_t k = 0; k < 3; ++k) {
            const std::uint32_t a = face.corners[k].point;
            const std::uint32_t b = face.corners[(k + 1) % 3].point;
            if (a != b) edges_[pairKey(a, b)].push_back(index);
        }
        regions_[face.region].push_back(index);
        faces_.push_back(face);
    }

    // Marks a face as cut and takes it from its edges and its flat face.
    void take(std::uint32_t index)
    {
        Face& face = faces_[index];
        face.gone = true;
        for (std::size_t k = 0; k < 3; ++k) {
            const std::uint32_t a = face.corners[k].point;
            const std::uint32_t b = face.corners[(k + 1) % 3].point;
            if (a != b) std::erase(edges_[pairKey(a, b)], index);
        }
        std::erase(regions_[face.region], index);
    }

    Vec3 centre(const Face& face) const
    {
        return (points_[face.corners[0].point] + points_[face.corners[1].point] + points_[face.corners[2].point]) * (1.0 / 3.0);
    }

    // The upright faces that weather.
    std::vector<std::uint32_t> upright() const
    {
        std::vector<std::uint32_t> out;
        for (std::uint32_t f = 0; f < faces_.size(); ++f) {
            const Face& face = faces_[f];
            if (!face.gone && face.dirty && std::fabs(face.normal.z) < kVertical) out.push_back(f);
        }
        return out;
    }

    // True when a face's bounds overlap a box.
    bool inBox(const Face& face, Vec3 low, Vec3 high) const
    {
        Vec3 least{1e300, 1e300, 1e300};
        Vec3 most{-1e300, -1e300, -1e300};
        for (const Corner& c : face.corners) {
            const Vec3 p = points_[c.point];
            least = {std::min(least.x, p.x), std::min(least.y, p.y), std::min(least.z, p.z)};
            most = {std::max(most.x, p.x), std::max(most.y, p.y), std::max(most.z, p.z)};
        }
        return most.x >= low.x && least.x <= high.x && most.y >= low.y && least.y <= high.y && most.z >= low.z && least.z <= high.z;
    }

    // True when a face crosses the band line of a corner beside the corner itself, or starts at one of its ends.
    bool reaches(const Face& face, std::uint32_t a, std::uint32_t b, Vec3 along, double length, Vec3 inward, double line) const
    {
        for (const Corner& c : face.corners) {
            if (c.point == a || c.point == b) return true;
        }
        const double start = nativekit::dot(points_[a], along);
        double low = 1e300;
        double high = -1e300;
        for (std::size_t k = 0; k < 3; ++k) {
            const Vec3 p = points_[face.corners[k].point];
            const Vec3 q = points_[face.corners[(k + 1) % 3].point];
            const double dp = nativekit::dot(p, inward) - line;
            const double dq = nativekit::dot(q, inward) - line;
            if ((dp < 0.0) == (dq < 0.0)) continue;
            const double at = nativekit::dot(p + (q - p) * (dp / (dp - dq)), along) - start;
            low = std::min(low, at);
            high = std::max(high, at);
        }
        return low <= high && high >= -kEdgeBand && low <= length + kEdgeBand;
    }

    // Cuts the listed faces by the plane where dot(normal, point) is value. The neighbours across a cut edge are split at the
    // same point. The list then holds the pieces of its faces.
    void cut(std::vector<std::uint32_t>& list, Vec3 normal, double value)
    {
        std::unordered_map<std::uint64_t, std::uint32_t> made;
        std::vector<std::uint64_t> order;
        for (const std::uint32_t f : list) {
            for (std::size_t k = 0; k < 3; ++k) {
                const std::uint32_t p = faces_[f].corners[k].point;
                const std::uint32_t q = faces_[f].corners[(k + 1) % 3].point;
                if (p == q || made.count(pairKey(p, q)) != 0) continue;
                const std::uint32_t a = std::min(p, q);
                const std::uint32_t b = std::max(p, q);
                const double da = nativekit::dot(points_[a], normal) - value;
                const double db = nativekit::dot(points_[b], normal) - value;
                if (!((da < -kOnPlane && db > kOnPlane) || (da > kOnPlane && db < -kOnPlane))) continue;
                const double share = da / (da - db);
                const Vec3 at = points_[a] + (points_[b] - points_[a]) * share;
                const std::uint32_t point = static_cast<std::uint32_t>(points_.size());
                points_.push_back(at);
                shares_[point] = share;
                made.emplace(pairKey(a, b), point);
                order.push_back(pairKey(a, b));
            }
        }
        if (order.empty()) return;
        std::set<std::uint32_t> touched;
        for (const std::uint64_t key : order) {
            for (const std::uint32_t f : edges_[key]) touched.insert(f);
        }
        const std::set<std::uint32_t> chosen(list.begin(), list.end());
        for (const std::uint32_t f : touched) {
            const std::size_t before = faces_.size();
            split(f, made);
            if (chosen.count(f) == 0) continue;
            for (std::size_t child = before; child < faces_.size(); ++child) list.push_back(static_cast<std::uint32_t>(child));
        }
        std::erase_if(list, [&](std::uint32_t f) { return faces_[f].gone; });
    }

    // The corner a cut makes on the edge between two corners of a face, the same from either side.
    Corner between(const Corner& p, const Corner& q, std::uint32_t point) const
    {
        const Corner& a = p.point < q.point ? p : q;
        const Corner& b = p.point < q.point ? q : p;
        const double share = shares_.at(point);
        Corner out;
        out.point = point;
        out.place = points_[point];
        out.normal = nativekit::normalized(a.normal + (b.normal - a.normal) * share);
        for (std::size_t set = 0; set < out.uv.size(); ++set) {
            out.uv[set] = {static_cast<float>(a.uv[set].x + (static_cast<double>(b.uv[set].x) - a.uv[set].x) * share),
                           static_cast<float>(a.uv[set].y + (static_cast<double>(b.uv[set].y) - a.uv[set].y) * share)};
        }
        return out;
    }

    // Splits a face at the points made on its edges.
    void split(std::uint32_t index, const std::unordered_map<std::uint64_t, std::uint32_t>& made)
    {
        const Face whole = faces_[index];
        std::array<std::optional<Corner>, 3> middle; // on the edge from corner k to the next
        int count = 0;
        for (std::size_t k = 0; k < 3; ++k) {
            const Corner& p = whole.corners[k];
            const Corner& q = whole.corners[(k + 1) % 3];
            if (p.point == q.point) continue;
            const auto found = made.find(pairKey(p.point, q.point));
            if (found == made.end()) continue;
            middle[k] = between(p, q, found->second);
            ++count;
        }
        if (count == 0) return;
        take(index);
        const auto piece = [&](const Corner& a, const Corner& b, const Corner& c) {
            Face face = whole;
            face.corners = {a, b, c};
            add(face);
        };
        if (count == 3) {
            piece(whole.corners[0], *middle[0], *middle[2]);
            piece(*middle[0], whole.corners[1], *middle[1]);
            piece(*middle[2], *middle[1], whole.corners[2]);
            piece(*middle[0], *middle[1], *middle[2]);
            return;
        }
        // Turned so the first edge is cut, and of two cut edges they are the first and the second.
        std::size_t first = 0;
        while (!middle[first] || (count == 2 && !middle[(first + 1) % 3])) ++first;
        const Corner& a = whole.corners[first];
        const Corner& b = whole.corners[(first + 1) % 3];
        const Corner& c = whole.corners[(first + 2) % 3];
        const Corner& m = *middle[first];
        if (count == 1) {
            piece(a, m, c);
            piece(m, b, c);
            return;
        }
        const Corner& n = *middle[(first + 1) % 3];
        piece(m, b, n);
        // The four sided rest is split along its shorter diagonal.
        if (nativekit::length(n.place - a.place) <= nativekit::length(c.place - m.place)) {
            piece(a, m, n);
            piece(a, n, c);
        } else {
            piece(a, m, c);
            piece(m, n, c);
        }
    }

    // The edges that are outside corners with a weathered face on them: the faces meet at a sharp angle and the second falls
    // away behind the first. An edge along a floor line, which a slab, a floor or the wall above covers, is none.
    std::vector<OutsideCorner> corners() const
    {
        std::vector<OutsideCorner> out;
        for (std::uint32_t f = 0; f < faces_.size(); ++f) {
            if (faces_[f].gone) continue;
            for (std::size_t k = 0; k < 3; ++k) {
                const std::uint32_t a = faces_[f].corners[k].point;
                const std::uint32_t b = faces_[f].corners[(k + 1) % 3].point;
                if (a == b) continue;
                const std::vector<std::uint32_t>& beside = edges_.at(pairKey(a, b));
                if (beside.size() != 2 || beside[0] == beside[1] || std::min(beside[0], beside[1]) != f) continue;
                const Face& one = faces_[beside[0]];
                const Face& two = faces_[beside[1]];
                if (!(one.dirty || two.dirty) || one.wallTop || two.wallTop) continue;
                if (nativekit::length(one.normal) < 0.5 || nativekit::length(two.normal) < 0.5) continue;
                if (nativekit::dot(one.normal, two.normal) > kCornerCos) continue;
                const Vec3 middle = (points_[a] + points_[b]) * 0.5;
                if (nativekit::dot(centre(two) - middle, one.normal) >= -1e-6) continue;
                if (rules_.covered && rules_.covered(points_[a], points_[b])) continue;
                OutsideCorner corner;
                corner.first = beside[0];
                corner.second = beside[1];
                corner.a = a;
                corner.b = b;
                out.push_back(corner);
            }
        }
        return out;
    }

    const NativeMesh& mesh_;
    const Paint& paint_;
    const ObjectRules& rules_;
    std::vector<Vec3> points_;
    std::unordered_map<std::uint32_t, double> shares_; // a point a cut made: how far along its edge from the lower numbered end
    std::vector<Face> faces_;
    std::vector<std::vector<std::uint32_t>> regions_; // the faces of each flat face
    std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> edges_;
    bool any_ = false;
};

}

bool weathers(std::string_view surface)
{
    static constexpr std::string_view kOutdoor[] = {"Wall_Outside", "Wall_Top", "Roof", "Flat_Roof", "Soffit", "Fascia", "Deck", "Foundation",
                                                    "Paving", "Fence", "Boundary_Wall", "Awning"};
    return std::find(std::begin(kOutdoor), std::end(kOutdoor), surface) != std::end(kOutdoor);
}

double noise(double x, double y, double z, int seed, double cell)
{
    const double at[3] = {x / cell, y / cell, z / cell};
    long long low[3];
    double t[3];
    for (int k = 0; k < 3; ++k) {
        low[k] = static_cast<long long>(std::floor(at[k]));
        t[k] = at[k] - static_cast<double>(low[k]);
        t[k] = t[k] * t[k] * (3.0 - 2.0 * t[k]);
    }
    double total = 0.0;
    for (int dx = 0; dx < 2; ++dx) {
        for (int dy = 0; dy < 2; ++dy) {
            for (int dz = 0; dz < 2; ++dz) {
                const double weight = (dx ? t[0] : 1.0 - t[0]) * (dy ? t[1] : 1.0 - t[1]) * (dz ? t[2] : 1.0 - t[2]);
                total += weight * lattice(low[0] + dx, low[1] + dy, low[2] + dz, seed);
            }
        }
    }
    return total;
}

double dirt(double z, double ground, double height, double amount, double n)
{
    if (height <= 0.0) return 0.0;
    const double t = (z - ground) / height;
    if (t >= 1.0) return 0.0;
    return unit(amount * std::pow(1.0 - std::max(t, 0.0), 1.5) * (0.75 + 0.5 * n));
}

double streak(double u, double v, double halfWidth, double length, double amount, double n)
{
    if (length <= 0.0 || std::fabs(u) > halfWidth + 1e-6 || v > 1e-6 || v < -length - 1e-6) return 0.0;
    return unit(amount * (1.0 + std::max(v, -length) / length) * (0.35 + 0.65 * n));
}

std::vector<StreakOpening> streakOpenings(const BuildPlan& plan)
{
    std::vector<StreakOpening> out;
    for (const FloorBuild& floor : plan.floors) {
        for (const OpeningBuild& o : floor.openings) {
            if (o.type == OpeningType::Door || o.ruined || o.sill <= 0.0) continue;
            StreakOpening found;
            found.centre = o.centre;
            found.tangent = o.tangent;
            found.right = o.right;
            found.halfWidth = o.width / 2.0;
            found.halfThickness = o.thickness / 2.0;
            found.bottom = floor.elevation + o.sill;
            out.push_back(found);
        }
    }
    return out;
}

bool paintMesh(NativeMesh& mesh, const Paint& paint, const ObjectRules& rules)
{
    if (mesh.indices.size() < 3) return false;
    NativeMesh done;
    {
        Work work(mesh, paint, rules);
        if (!work.any()) return false;
        work.cutDirt();
        if (paint.look.streaks) {
            for (const StreakOpening& o : paint.openings) work.cutStreak(o);
        }
        if (paint.look.edgeWear) work.cutCorners();
        done = work.painted();
    }
    mesh = std::move(done);
    return true;
}

}

namespace {

constexpr int kWeatheringOrder = 880; // after every step that changes the meshes

// The level of the ground: the elevation of the plan's ground floor, or of the first floor when the plan names none.
double groundLevel(const NativeBuildInput& input)
{
    const std::vector<FloorBuild>& floors = input.plan->floors;
    if (floors.empty()) return 0.0;
    if (input.project->plan.groundFloor) {
        for (const FloorBuild& floor : floors) {
            if (floor.id == *input.project->plan.groundFloor) return floor.elevation;
        }
    }
    return floors.front().elevation;
}

// Paints the look's weathering into the outside faces of every object Plynth builds.
class WeatheringStep final : public NativeStep {
public:
    std::string_view id() const override { return "weathering"; }
    NativePhase phase() const override { return NativePhase::Build; }
    int order() const override { return kWeatheringOrder; }

    Status run(NativeBuildContext& context) const override
    {
        const Project* project = context.input->project;
        if (project == nullptr || !project->settings.look.weathering) return {};
        const BuildPlan& plan = *context.input->plan;
        nativeweather::Paint paint;
        paint.look = *project->settings.look.weathering;
        paint.ground = groundLevel(*context.input);
        paint.openings = nativeweather::streakOpenings(plan);
        for (const BuildSlot& slot : plan.materialSlots) paint.surfaceOf[slot.name] = slot.surface;
        tbb::parallel_for(std::size_t(0), context.objects.size(), [&](std::size_t i) {
            NativeWorkObject& object = context.objects[i];
            // A decal is a picture of dirt itself, and may lie inside.
            if (object.kind == "decal" || context.stop.stop_requested()) return;
            nativeweather::ObjectRules rules;
            rules.wallTops = object.kind == "walls";
            if (object.kind == "slab" || object.kind == "roof") {
                rules.covered = [&plan, &object](Vec3 a, Vec3 b) { return nativekit::wallAtEdge(plan, object.floor, a, b); };
            }
            nativeweather::paintMesh(object.mesh, paint, rules);
        });
        if (context.stop.stop_requested()) return fail(ErrorCode::Cancelled, "The build was cancelled.");
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<WeatheringStep>());

}

}
