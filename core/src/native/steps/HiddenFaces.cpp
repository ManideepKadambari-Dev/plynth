#include "HiddenFaces.h"

#include "ExportState.h"
#include "MeshCut.h"
#include "StepKit.h"
#include "Topology.h"

#include "plynth/core/Kit.h"
#include "plynth/core/native/NativeBuild.h"
#include "plynth/core/native/SceneMaterials.h"

#include <oneapi/tbb/parallel_for.h>
#include <oneapi/tbb/parallel_invoke.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>
#include <utility>

namespace plynth {

namespace nativehidden {

namespace {

using nativekit::cross;
using nativekit::dot;
using nativekit::length;

constexpr double kBehind = 0.001;     // a ray starts this far behind the face
constexpr double kInset = 0.01;       // how far a sample at a corner moves into the face
constexpr double kGrid = 0.25;        // metres between the samples of a large face
constexpr double kMaxSamples = 2000.0;
constexpr double kFineGrid = 0.05;    // the same for the part of a face no other face lies against
constexpr double kMaxFineSamples = 4000.0;
constexpr int kMaxHops = 16;
constexpr double kMaxDistance = 1000.0;
constexpr double kOpposing = -0.5;
constexpr double kStep = 1e-6;
constexpr double kSink = 1e-5;
constexpr double kShellWeld = 1e-5;
constexpr double kItemWeld = 1e-4;
constexpr double kItemOpposed = -0.999;
constexpr double kAreaLeft = 1e-8;
constexpr double kThin = 2e-4;        // what is left of a covered face and narrower than this is no gap
constexpr std::size_t kMaxPieces = 2000;
constexpr std::size_t kLeaf = 4;
constexpr std::uint32_t kNone = 0xFFFFFFFFu;

enum class Kind : unsigned char { Walls, Slab, Floor, Ceiling, Roof, Stair, None };

// The part of the building a kind of object is.
Kind kindOf(const std::string& kind)
{
    if (kind == "walls") return Kind::Walls;
    if (kind == "slab") return Kind::Slab;
    if (kind == "floor") return Kind::Floor;
    if (kind == "ceiling") return Kind::Ceiling;
    if (kind == "roof") return Kind::Roof;
    if (kind == "stair") return Kind::Stair;
    return Kind::None;
}

// Kinds whose closed shapes can hold a buried face.
bool isSolidKind(Kind kind) { return kind == Kind::Walls || kind == Kind::Slab || kind == Kind::Stair; }

// A wall top under a slab and the slab's cover on it both stay, so each is closed along the floor line and no gap opens
// between them in an engine.
bool staysAgainst(Kind a, Kind b) { return (a == Kind::Walls && b == Kind::Slab) || (a == Kind::Slab && b == Kind::Walls); }

// What one mesh is like, whatever its placements.
struct MeshFacts {
    std::vector<std::uint32_t> region; // the flat face each triangle is part of
    std::vector<std::uint32_t> island; // triangles that share a point are one island
    std::vector<char> closed;          // of each triangle: its island is a closed surface
    std::vector<char> outward;         // of each triangle: its island is closed and turned with its faces out
    std::uint32_t islands = 0;
};

std::uint64_t pairKey(std::uint32_t a, std::uint32_t b) { return (static_cast<std::uint64_t>(a) << 32) | b; }

// Works out the faces and islands of a mesh. tolerance is how near two corners are one point.
MeshFacts factsOf(const NativeMesh& mesh, double tolerance)
{
    const nativekit::Topology topo = nativekit::makeTopology(mesh, tolerance);
    const std::size_t count = topo.tris.size();
    MeshFacts facts;
    facts.region = nativekit::planarRegions(topo);
    std::vector<std::uint32_t> parent(topo.points.size());
    for (std::size_t i = 0; i < parent.size(); ++i) parent[i] = static_cast<std::uint32_t>(i);
    const auto find = [&](std::uint32_t i) {
        while (parent[i] != i) {
            parent[i] = parent[parent[i]];
            i = parent[i];
        }
        return i;
    };
    for (const nativekit::Tri& t : topo.tris) {
        for (std::size_t c = 1; c < 3; ++c) {
            const std::uint32_t a = find(t[0]);
            const std::uint32_t b = find(t[c]);
            if (a != b) parent[std::max(a, b)] = std::min(a, b);
        }
    }
    std::vector<std::uint32_t> number(topo.points.size(), kNone);
    facts.island.resize(count);
    for (std::size_t t = 0; t < count; ++t) {
        std::uint32_t& n = number[find(topo.tris[t][0])];
        if (n == kNone) n = facts.islands++;
        facts.island[t] = n;
    }
    const auto collapsed = [&](std::size_t t) {
        const nativekit::Tri& c = topo.tris[t];
        return c[0] == c[1] || c[1] == c[2] || c[2] == c[0];
    };
    std::unordered_map<std::uint64_t, int> edges;
    std::unordered_map<std::uint64_t, int> directed;
    edges.reserve(count * 2);
    directed.reserve(count * 3);
    std::vector<double> volume(facts.islands, 0.0);
    for (std::size_t t = 0; t < count; ++t) {
        if (collapsed(t)) continue;
        const nativekit::Tri& c = topo.tris[t];
        for (std::size_t k = 0; k < 3; ++k) {
            const std::uint32_t a = c[k];
            const std::uint32_t b = c[(k + 1) % 3];
            ++edges[pairKey(std::min(a, b), std::max(a, b))];
            ++directed[pairKey(a, b)];
        }
        volume[facts.island[t]] += dot(topo.points[c[0]], cross(topo.points[c[1]], topo.points[c[2]])) / 6.0;
    }
    bool once = true;
    for (const auto& entry : directed) once = once && entry.second == 1;
    std::vector<char> closed(facts.islands, 1);
    std::vector<char> turned(facts.islands, 1);
    for (std::size_t t = 0; t < count; ++t) {
        if (collapsed(t)) continue;
        const nativekit::Tri& c = topo.tris[t];
        for (std::size_t k = 0; k < 3; ++k) {
            const std::uint32_t a = c[k];
            const std::uint32_t b = c[(k + 1) % 3];
            if (edges[pairKey(std::min(a, b), std::max(a, b))] != 2) closed[facts.island[t]] = 0;
            if (directed.find(pairKey(b, a)) == directed.end()) turned[facts.island[t]] = 0;
        }
    }
    facts.closed.resize(count);
    facts.outward.resize(count);
    for (std::size_t t = 0; t < count; ++t) {
        const std::uint32_t i = facts.island[t];
        facts.closed[t] = closed[i];
        facts.outward[t] = once && closed[i] && turned[i] && volume[i] > 1e-12 ? 1 : 0;
    }
    return facts;
}

struct Triangle {
    Vec3 p[3];
    Vec3 normal;
};

// One opaque face of the building in the world.
struct ShellFace {
    Triangle shape;
    std::uint32_t instance = 0;
    std::uint32_t triangle = 0;
    std::uint32_t island = 0;
    Kind kind = Kind::None;
    bool solid = false; // part of a closed shape a face can be buried in
};

struct Box {
    double low[3] = {1e300, 1e300, 1e300};
    double high[3] = {-1e300, -1e300, -1e300};

    void add(Vec3 p)
    {
        const double v[3] = {p.x, p.y, p.z};
        for (std::size_t a = 0; a < 3; ++a) {
            low[a] = std::min(low[a], v[a]);
            high[a] = std::max(high[a], v[a]);
        }
    }

    void add(const Box& other)
    {
        for (std::size_t a = 0; a < 3; ++a) {
            low[a] = std::min(low[a], other.low[a]);
            high[a] = std::max(high[a], other.high[a]);
        }
    }

    void grow(double by)
    {
        for (std::size_t a = 0; a < 3; ++a) {
            low[a] -= by;
            high[a] += by;
        }
    }

    bool meets(const Box& other) const
    {
        for (std::size_t a = 0; a < 3; ++a) {
            if (low[a] > other.high[a] || high[a] < other.low[a]) return false;
        }
        return true;
    }
};

Box boxOf(const Triangle& t)
{
    Box box;
    for (const Vec3& p : t.p) box.add(p);
    return box;
}

// The faces of the building in a tree of boxes: answers the nearest face a ray meets and the faces beside a place. For the
// rays each face is moved a hair into its own shape, so two faces that lie on each other never tie.
class FaceTree {
public:
    explicit FaceTree(const std::vector<ShellFace>& faces) : faces_(faces), order_(faces.size()), boxes_(faces.size())
    {
        tbb::parallel_for(std::size_t(0), faces.size(), [&](std::size_t i) {
            order_[i] = static_cast<std::uint32_t>(i);
            boxes_[i] = boxOf(faces_[i].shape);
            boxes_[i].grow(2.0 * kSink);
        });
        while ((faces.size() >> depth_) > kLeaf) ++depth_;
        nodes_.resize(std::size_t(2) << depth_);
        if (!faces.empty()) build(1, 0, order_.size(), 0);
    }

    // The nearest face a ray meets within a limit, or -1. distance gets how far away it is.
    long long cast(Vec3 origin, Vec3 direction, double limit, double& distance) const
    {
        long long found = -1;
        distance = limit;
        const double from[3] = {origin.x, origin.y, origin.z};
        const double along[3] = {direction.x, direction.y, direction.z};
        const auto reaches = [&](const Box& box) {
            double enter = 0.0;
            double leave = distance;
            for (std::size_t a = 0; a < 3; ++a) {
                if (std::fabs(along[a]) < 1e-15) {
                    if (from[a] < box.low[a] || from[a] > box.high[a]) return false;
                    continue;
                }
                double t0 = (box.low[a] - from[a]) / along[a];
                double t1 = (box.high[a] - from[a]) / along[a];
                if (t0 > t1) std::swap(t0, t1);
                enter = std::max(enter, t0);
                leave = std::min(leave, t1);
                if (enter > leave) return false;
            }
            return true;
        };
        visit(reaches, [&](std::uint32_t i) {
            const double t = hit(faces_[i].shape, origin, direction);
            if (t < 0.0 || t > distance || (t == distance && found >= 0 && found < static_cast<long long>(i))) return;
            distance = t;
            found = static_cast<long long>(i);
        });
        return found;
    }

    // The faces whose box meets a box.
    std::vector<std::uint32_t> beside(const Box& box) const
    {
        std::vector<std::uint32_t> found;
        visit([&](const Box& other) { return box.meets(other); }, [&](std::uint32_t i) { found.push_back(i); });
        return found;
    }

private:
    // Calls use for every face whose own box and the boxes around it all pass want.
    template <typename Want, typename Use>
    void visit(const Want& want, const Use& use) const
    {
        struct Place {
            std::size_t node = 0;
            std::size_t first = 0;
            std::size_t last = 0;
            int level = 0;
        };
        Place stack[80];
        int top = 0;
        stack[top++] = Place{1, 0, order_.size(), 0};
        while (top > 0) {
            const Place at = stack[--top];
            if (at.first == at.last || !want(nodes_[at.node])) continue;
            if (at.level == depth_) {
                for (std::size_t k = at.first; k < at.last; ++k) {
                    if (want(boxes_[order_[k]])) use(order_[k]);
                }
                continue;
            }
            const std::size_t middle = at.first + (at.last - at.first) / 2;
            stack[top++] = Place{at.node * 2 + 1, middle, at.last, at.level + 1};
            stack[top++] = Place{at.node * 2, at.first, middle, at.level + 1};
        }
    }

    // How far along a ray a triangle lies, met from either side, or -1.
    static double hit(const Triangle& t, Vec3 origin, Vec3 direction)
    {
        const Vec3 a = t.p[0] - t.normal * kSink;
        const Vec3 e1 = t.p[1] - t.p[0];
        const Vec3 e2 = t.p[2] - t.p[0];
        const Vec3 p = cross(direction, e2);
        const double det = dot(e1, p);
        if (std::fabs(det) <= 1e-12) return -1.0;
        const Vec3 s = origin - a;
        const double u = dot(s, p) / det;
        const Vec3 q = cross(s, e1);
        const double v = dot(direction, q) / det;
        if (u < -1e-9 || v < -1e-9 || u + v > 1.0 + 1e-9) return -1.0;
        const double distance = dot(e2, q) / det;
        return distance > 1e-9 ? distance : -1.0;
    }

    // Halves the faces first to last at the middle of the widest side until depth_ is reached.
    void build(std::size_t node, std::size_t first, std::size_t last, int level)
    {
        Box around;
        if (level == depth_) {
            for (std::size_t k = first; k < last; ++k) around.add(boxes_[order_[k]]);
            nodes_[node] = around;
            return;
        }
        const auto middleOf = [&](std::uint32_t i, std::size_t a) { return boxes_[i].low[a] + boxes_[i].high[a]; };
        for (std::size_t k = first; k < last; ++k) {
            around.add(Vec3{middleOf(order_[k], 0), middleOf(order_[k], 1), middleOf(order_[k], 2)});
        }
        std::size_t axis = 0;
        for (std::size_t a = 1; a < 3; ++a) {
            if (around.high[a] - around.low[a] > around.high[axis] - around.low[axis]) axis = a;
        }
        const std::size_t middle = first + (last - first) / 2;
        const auto at = [&](std::size_t k) { return order_.begin() + static_cast<std::ptrdiff_t>(k); };
        if (middle < last) {
            std::nth_element(at(first), at(middle), at(last), [&](std::uint32_t a, std::uint32_t b) {
                const double ma = middleOf(a, axis);
                const double mb = middleOf(b, axis);
                return ma != mb ? ma < mb : a < b;
            });
        }
        const auto left = [&] { build(node * 2, first, middle, level + 1); };
        const auto right = [&] { build(node * 2 + 1, middle, last, level + 1); };
        if (last - first > 16384) {
            tbb::parallel_invoke(left, right);
        } else {
            left();
            right();
        }
        nodes_[node] = nodes_[node * 2];
        nodes_[node].add(nodes_[node * 2 + 1]);
    }

    const std::vector<ShellFace>& faces_;
    std::vector<std::uint32_t> order_;
    std::vector<Box> boxes_;
    std::vector<Box> nodes_; // node n has the children 2n and 2n + 1
    int depth_ = 0;
};

// Says whether the space just beyond a point of a face is taken: a ray from behind the point, going past the face's own
// island, first meets either the inside of a closed shape (the face is buried in it) or, within gap, an opaque face turned
// towards it (the two touch).
bool pointCovered(const std::vector<ShellFace>& faces, const FaceTree& tree, const ShellFace& face, Vec3 point, double gap)
{
    const Vec3 normal = face.shape.normal;
    Vec3 origin = point - normal * kBehind;
    double travelled = 0.0;
    for (int hop = 0; hop < kMaxHops && travelled < kMaxDistance; ++hop) {
        double distance = 0.0;
        const long long found = tree.cast(origin, normal, kMaxDistance - travelled, distance);
        if (found < 0) return false;
        const ShellFace& other = faces[static_cast<std::size_t>(found)];
        if (other.island == face.island) {
            const double step = distance + kStep;
            origin = origin + normal * step;
            travelled += step;
            continue;
        }
        const double facing = dot(other.shape.normal, normal);
        if (facing > 0.0) return other.solid;
        if (staysAgainst(face.kind, other.kind)) return false;
        return travelled + distance <= kBehind + gap && facing < kOpposing;
    }
    return false;
}

// Two directions square to each other in the plane of a normal.
void planeAxes(Vec3 normal, Vec3& across, Vec3& up)
{
    across = cross(normal, Vec3{0.0, 0.0, 1.0});
    across = length(across) < 1e-6 ? Vec3{1.0, 0.0, 0.0} : nativekit::normalized(across);
    up = cross(normal, across);
}

using Outline = std::vector<Vec2>;

// The area of an outline, positive when it runs anticlockwise.
double areaOf(const Outline& outline)
{
    double sum = 0.0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const Vec2 a = outline[i];
        const Vec2 b = outline[(i + 1) % outline.size()];
        sum += a.x * b.y - a.y * b.x;
    }
    return sum / 2.0;
}

// The longest line between two corners of an outline.
double longestLine(const Outline& outline)
{
    double best = 0.0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        for (std::size_t j = i + 1; j < outline.size(); ++j) {
            best = std::max(best, std::hypot(outline[i].x - outline[j].x, outline[i].y - outline[j].y));
        }
    }
    return best;
}

// Which side of the line from a to b a point lies on: above 0 for the left.
double sideOf(Vec2 a, Vec2 b, Vec2 p) { return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x); }

// Splits a convex outline by the line through a and b into the part on its right and the part on its left.
void splitOutline(const Outline& outline, Vec2 a, Vec2 b, Outline& right, Outline& left)
{
    right.clear();
    left.clear();
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const Vec2 point = outline[i];
        const Vec2 other = outline[(i + 1) % outline.size()];
        const double here = sideOf(a, b, point);
        const double there = sideOf(a, b, other);
        // A corner on the line belongs to both parts, or the right one would lose what lies behind it.
        if (here >= 0.0) left.push_back(point);
        if (here <= 0.0) right.push_back(point);
        if ((here > 0.0 && there < 0.0) || (here < 0.0 && there > 0.0)) {
            const double t = here / (here - there);
            const Vec2 cut{point.x + (other.x - point.x) * t, point.y + (other.y - point.y) * t};
            right.push_back(cut);
            left.push_back(cut);
        }
    }
}

// Cuts a convex cover out of convex pieces. False when there are too many pieces to go on.
bool cutOut(std::vector<Outline>& pieces, Outline cover)
{
    const double area = areaOf(cover);
    if (std::fabs(area) < 1e-14) return true;
    if (area < 0.0) std::reverse(cover.begin(), cover.end());
    std::vector<Outline> remaining;
    Outline right;
    Outline left;
    for (const Outline& piece : pieces) {
        Outline rest = piece;
        for (std::size_t e = 0; e < cover.size() && rest.size() >= 3; ++e) {
            const Vec2 a = cover[e];
            const Vec2 b = cover[(e + 1) % cover.size()];
            if (std::hypot(b.x - a.x, b.y - a.y) < 1e-12) continue;
            splitOutline(rest, a, b, right, left);
            if (right.size() >= 3 && std::fabs(areaOf(right)) > 1e-14) remaining.push_back(right);
            std::swap(rest, left);
        }
    }
    pieces = std::move(remaining);
    return pieces.size() <= kMaxPieces;
}

// The part of a triangle that lies from low to high metres in front of a plane.
std::vector<Vec3> partInFront(const Triangle& t, Vec3 onPlane, Vec3 normal, double low, double high)
{
    std::vector<Vec3> part{t.p[0], t.p[1], t.p[2]};
    for (const double sign : {1.0, -1.0}) {
        const double limit = sign > 0.0 ? high : -low;
        std::vector<Vec3> kept;
        for (std::size_t i = 0; i < part.size(); ++i) {
            const Vec3 a = part[i];
            const Vec3 b = part[(i + 1) % part.size()];
            const double da = sign * dot(a - onPlane, normal) - limit;
            const double db = sign * dot(b - onPlane, normal) - limit;
            if (da <= 0.0) kept.push_back(a);
            if ((da < 0.0 && db > 0.0) || (da > 0.0 && db < 0.0)) kept.push_back(a + (b - a) * (da / (da - db)));
        }
        part = std::move(kept);
        if (part.size() < 3) return {};
    }
    return part;
}

// True when every point of a grid over a convex outline is covered. An outline no larger than one step has no points.
template <typename Covered>
bool gridCovered(const Outline& outline, double grid, double most, const Covered& covered)
{
    Vec2 low{1e300, 1e300};
    Vec2 high{-1e300, -1e300};
    for (const Vec2& p : outline) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y)};
    }
    const double wide = high.x - low.x;
    const double tall = high.y - low.y;
    if (std::max(wide, tall) <= grid) return true;
    const double step = std::max(grid, std::sqrt(wide * tall / most));
    const int columns = std::max(1, static_cast<int>(std::ceil(wide / step)));
    const int rows = std::max(1, static_cast<int>(std::ceil(tall / step)));
    const double turn = areaOf(outline) >= 0.0 ? 1.0 : -1.0;
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < columns; ++c) {
            const Vec2 p{low.x + (c + 0.5) * wide / columns, low.y + (r + 0.5) * tall / rows};
            bool inside = true;
            for (std::size_t i = 0; i < outline.size() && inside; ++i) {
                inside = turn * sideOf(outline[i], outline[(i + 1) % outline.size()], p) >= 0.0;
            }
            if (inside && !covered(p)) return false;
        }
    }
    return true;
}

// True when the middle of a convex outline and its corners, each moved a little into it, are covered.
template <typename Covered>
bool cornersCovered(const Outline& outline, const Covered& covered)
{
    Vec2 middle{};
    for (const Vec2& p : outline) {
        middle.x += p.x / static_cast<double>(outline.size());
        middle.y += p.y / static_cast<double>(outline.size());
    }
    if (!covered(middle)) return false;
    for (const Vec2& p : outline) {
        const double away = std::hypot(middle.x - p.x, middle.y - p.y);
        const double move = away > 1e-12 ? std::min(kInset, away) / away : 0.0;
        if (!covered(Vec2{p.x + (middle.x - p.x) * move, p.y + (middle.y - p.y) * move})) return false;
    }
    return true;
}

// Says whether nobody can see a face of the building. Sample points sort out most faces with one ray. A face they all call
// covered is then checked in full: the faces that lie against it are cut out of it, and what is left over must be buried.
bool isHidden(const std::vector<ShellFace>& faces, const FaceTree& tree, std::size_t index, double gap)
{
    const ShellFace& face = faces[index];
    const Vec3 origin = face.shape.p[0];
    const Vec3 normal = face.shape.normal;
    Vec3 across;
    Vec3 up;
    planeAxes(normal, across, up);
    const auto flat = [&](Vec3 p) { return Vec2{dot(p - origin, across), dot(p - origin, up)}; };
    const auto covered = [&](Vec2 p) { return pointCovered(faces, tree, face, origin + across * p.x + up * p.y, gap); };
    const Outline whole{flat(face.shape.p[0]), flat(face.shape.p[1]), flat(face.shape.p[2])};
    if (!cornersCovered(whole, covered) || !gridCovered(whole, kGrid, kMaxSamples, covered)) return false;

    Box box = boxOf(face.shape);
    box.grow(gap + kBehind);
    std::vector<Outline> pieces;
    pieces.push_back(whole);
    for (const std::uint32_t i : tree.beside(box)) {
        const ShellFace& other = faces[i];
        if (other.island == face.island || dot(other.shape.normal, normal) >= kOpposing || staysAgainst(face.kind, other.kind)) continue;
        Outline cover;
        for (const Vec3& p : partInFront(other.shape, origin, normal, -kBehind, gap)) cover.push_back(flat(p));
        if (cover.size() < 3) continue;
        if (!cutOut(pieces, std::move(cover))) return false;
        if (pieces.empty()) return true;
    }
    for (const Outline& piece : pieces) {
        const double longest = longestLine(piece);
        if (longest <= 0.0 || 2.0 * std::fabs(areaOf(piece)) / longest < kThin) continue;
        if (!cornersCovered(piece, covered) || !gridCovered(piece, kFineGrid, kMaxFineSamples, covered)) return false;
    }
    return true;
}

// Says whether a face of an item lies completely against opaque faces of the building that are still there.
bool isAgainstShell(const std::vector<ShellFace>& faces, const FaceTree& tree, const Triangle& face, const std::vector<char>& gone)
{
    Box box = boxOf(face);
    box.grow(kItemTouch);
    Vec3 across;
    Vec3 up;
    planeAxes(face.normal, across, up);
    const Vec3 origin = face.p[0];
    const auto outlineOf = [&](const Triangle& t) {
        Outline outline;
        for (const Vec3& p : t.p) outline.push_back(Vec2{dot(p - origin, across), dot(p - origin, up)});
        return outline;
    };
    std::vector<Outline> pieces;
    pieces.push_back(outlineOf(face));
    bool any = false;
    for (const std::uint32_t i : tree.beside(box)) {
        const Triangle& other = faces[i].shape;
        if (gone[i] || dot(other.normal, face.normal) > kItemOpposed) continue;
        bool touches = true;
        for (const Vec3& p : other.p) touches = touches && std::fabs(dot(p - origin, face.normal)) <= kItemTouch;
        if (!touches) continue;
        any = true;
        if (!cutOut(pieces, outlineOf(other))) return false;
        if (pieces.empty()) return true;
    }
    double left = 0.0;
    for (const Outline& piece : pieces) left += std::fabs(areaOf(piece));
    return any && left < kAreaLeft;
}

double determinantOf(const NativeMatrix& m)
{
    return m[0] * (m[5] * m[10] - m[9] * m[6]) - m[4] * (m[1] * m[10] - m[9] * m[2]) + m[8] * (m[1] * m[6] - m[5] * m[2]);
}

// A triangle of a placed mesh in the world, turned so it looks the way its mesh says.
Triangle placedTriangle(const NativeMesh& mesh, const NativeMatrix& m, std::size_t triangle, bool mirrored)
{
    Triangle out;
    for (std::size_t c = 0; c < 3; ++c) {
        const Float3 p = mesh.positions[mesh.indices[triangle * 3 + c]];
        out.p[c] = Vec3{m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12], m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
                        m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]};
    }
    if (mirrored) std::swap(out.p[1], out.p[2]);
    out.normal = nativekit::normalized(cross(out.p[1] - out.p[0], out.p[2] - out.p[0]));
    return out;
}

// The triangles of a submesh, first and one past the last.
std::pair<std::size_t, std::size_t> trianglesOf(const NativeSubmesh& sub, std::size_t count)
{
    const std::size_t first = sub.firstIndex / 3;
    return {std::min(first, count), std::min(first + sub.indexCount / 3, count)};
}

// For each triangle of an instance, 1 when its material is opaque. Glass and cut-outs neither hide nor are hidden.
std::vector<char> opaqueTriangles(const NativeScene& scene, const SceneMaterials& materials, const NativeInstance& instance)
{
    const NativeMesh& mesh = scene.meshes[instance.mesh];
    std::vector<char> out(mesh.indices.size() / 3, 0);
    for (std::size_t s = 0; s < mesh.submeshes.size(); ++s) {
        const NativeSubmesh& sub = mesh.submeshes[s];
        const std::size_t shown = materials.ofInstance(instance, mesh, s);
        const bool opaque = shown == SceneMaterials::kNone ? !mesh.translucent : scene.materials[shown].alpha == NativeAlpha::Opaque;
        const auto [first, last] = trianglesOf(sub, out.size());
        for (std::size_t t = first; t < last; ++t) out[t] = opaque ? 1 : 0;
    }
    return out;
}

// What is worked out about a scene on the way.
struct Findings {
    std::vector<MeshFacts> facts;          // of each mesh, empty for one that is not looked at
    std::vector<std::vector<char>> hidden; // of each instance
    std::vector<std::vector<char>> lost;   // of each mesh: what it loses, empty for nothing
};

// Works out what the marked meshes lose: a triangle that is hidden in every placement. A mesh that would lose every face
// keeps them.
void shareOut(const NativeScene& scene, Findings& found, const std::vector<char>& marked)
{
    std::vector<char> spoiled(scene.meshes.size(), 0);
    std::vector<char> started(scene.meshes.size(), 0);
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        const std::size_t m = scene.instances[i].mesh;
        if (m >= scene.meshes.size() || !marked[m]) continue;
        const std::vector<char>& mine = found.hidden[i];
        if (mine.empty()) {
            spoiled[m] = 1;
        } else if (!started[m]) {
            started[m] = 1;
            found.lost[m] = mine;
        } else {
            for (std::size_t t = 0; t < mine.size(); ++t) {
                if (!mine[t]) found.lost[m][t] = 0;
            }
        }
    }
    for (std::size_t m = 0; m < scene.meshes.size(); ++m) {
        if (!marked[m]) continue;
        std::vector<char>& lost = found.lost[m];
        const auto count = static_cast<std::size_t>(std::count(lost.begin(), lost.end(), static_cast<char>(1)));
        if (spoiled[m] || count == 0 || count == lost.size()) lost.clear();
    }
}

// Finds the hidden faces of the building, then of the items that stand in it.
Findings findAll(const NativeScene& scene, const HiddenFacesOptions& options)
{
    Findings out;
    const std::size_t count = scene.instances.size();
    out.facts.resize(scene.meshes.size());
    out.hidden.resize(count);
    out.lost.resize(scene.meshes.size());
    std::vector<Kind> kinds(count, Kind::None);
    std::vector<char> items(count, 0);
    std::vector<char> shellMeshes(scene.meshes.size(), 0);
    std::vector<char> itemMeshes(scene.meshes.size(), 0);
    for (std::size_t i = 0; i < count; ++i) {
        const NativeInstance& instance = scene.instances[i];
        if (instance.mesh >= scene.meshes.size() || scene.meshes[instance.mesh].submeshes.empty()) continue;
        if (!instance.library) kinds[i] = kindOf(instance.kind);
        if (kinds[i] != Kind::None) shellMeshes[instance.mesh] = 1;
        const bool item = instance.kind == "item" || instance.kind == "dressing";
        if (item && !(instance.library && options.keepLibrary)) {
            items[i] = 1;
            itemMeshes[instance.mesh] = 1;
        }
    }
    if (std::none_of(shellMeshes.begin(), shellMeshes.end(), [](char c) { return c != 0; })) return out;
    for (std::size_t m = 0; m < itemMeshes.size(); ++m) {
        if (shellMeshes[m]) itemMeshes[m] = 0;
    }
    tbb::parallel_for(std::size_t(0), scene.meshes.size(), [&](std::size_t m) {
        if ((!shellMeshes[m] && !itemMeshes[m]) || options.stop.stop_requested()) return;
        out.facts[m] = factsOf(scene.meshes[m], shellMeshes[m] ? kShellWeld : kItemWeld);
    });
    if (options.stop.stop_requested()) return out;

    // The opaque faces of the building, in the order of the instances.
    std::vector<std::uint32_t> firstIsland(count, 0);
    std::uint32_t islands = 0;
    for (std::size_t i = 0; i < count; ++i) {
        if (kinds[i] == Kind::None) continue;
        firstIsland[i] = islands;
        islands += out.facts[scene.instances[i].mesh].islands;
    }
    const SceneMaterials materials(scene);
    std::vector<std::vector<ShellFace>> made(count);
    tbb::parallel_for(std::size_t(0), count, [&](std::size_t i) {
        if (kinds[i] == Kind::None) return;
        const NativeInstance& instance = scene.instances[i];
        const NativeMesh& mesh = scene.meshes[instance.mesh];
        const MeshFacts& facts = out.facts[instance.mesh];
        const std::vector<char> opaque = opaqueTriangles(scene, materials, instance);
        const bool mirrored = determinantOf(instance.transform) < 0.0;
        for (std::size_t t = 0; t < opaque.size(); ++t) {
            if (!opaque[t]) continue;
            ShellFace face;
            face.shape = placedTriangle(mesh, instance.transform, t, mirrored);
            if (length(face.shape.normal) < 0.5) continue;
            face.instance = static_cast<std::uint32_t>(i);
            face.triangle = static_cast<std::uint32_t>(t);
            face.island = firstIsland[i] + facts.island[t];
            face.kind = kinds[i];
            face.solid = facts.closed[t] != 0 && isSolidKind(kinds[i]);
            made[i].push_back(face);
        }
    });
    std::vector<ShellFace> faces;
    for (std::vector<ShellFace>& some : made) {
        faces.insert(faces.end(), some.begin(), some.end());
        std::vector<ShellFace>().swap(some);
    }
    if (faces.empty()) return out;
    const FaceTree tree(faces);

    for (std::size_t i = 0; i < count; ++i) {
        const NativeInstance& instance = scene.instances[i];
        const bool kept = std::find(options.keepKinds.begin(), options.keepKinds.end(), instance.kind) != options.keepKinds.end();
        if (kinds[i] == Kind::None || kept) continue;
        out.hidden[i].assign(scene.meshes[instance.mesh].indices.size() / 3, 0);
    }
    tbb::parallel_for(std::size_t(0), faces.size(), [&](std::size_t k) {
        const ShellFace& face = faces[k];
        if (out.hidden[face.instance].empty() || options.stop.stop_requested()) return;
        if (isHidden(faces, tree, k, options.gap)) out.hidden[face.instance][face.triangle] = 1;
    });
    if (options.stop.stop_requested()) return out;
    shareOut(scene, out, shellMeshes);

    // The items, against the building as it is after that.
    std::vector<char> gone(faces.size(), 0);
    for (std::size_t k = 0; k < gone.size(); ++k) {
        const std::vector<char>& lost = out.lost[scene.instances[faces[k].instance].mesh];
        if (!lost.empty()) gone[k] = lost[faces[k].triangle];
    }
    // A face goes only when every place of the mesh hides it, so without the need for every place the later ones look only
    // at the faces the earlier ones hid. An item used a thousand times is then looked at about once.
    std::vector<std::vector<std::size_t>> placesOf(scene.meshes.size());
    for (std::size_t i = 0; i < count; ++i) {
        if (items[i] && itemMeshes[scene.instances[i].mesh]) placesOf[scene.instances[i].mesh].push_back(i);
    }
    const auto lookAt = [&](std::size_t i, const std::vector<char>* still) {
        const NativeInstance& instance = scene.instances[i];
        const NativeMesh& mesh = scene.meshes[instance.mesh];
        const MeshFacts& facts = out.facts[instance.mesh];
        const std::vector<char> opaque = opaqueTriangles(scene, materials, instance);
        const bool mirrored = determinantOf(instance.transform) < 0.0;
        std::vector<char> hidden(opaque.size(), 0);
        tbb::parallel_for(std::size_t(0), hidden.size(), [&](std::size_t t) {
            if (!opaque[t] || !facts.outward[t] || (still != nullptr && !(*still)[t])) return;
            const Triangle face = placedTriangle(mesh, instance.transform, t, mirrored);
            if (length(face.normal) >= 0.5 && isAgainstShell(faces, tree, face, gone)) hidden[t] = 1;
        });
        out.hidden[i] = std::move(hidden);
    };
    tbb::parallel_for(std::size_t(0), placesOf.size(), [&](std::size_t m) {
        if (options.everyPlace) {
            tbb::parallel_for(std::size_t(0), placesOf[m].size(), [&](std::size_t k) {
                if (!options.stop.stop_requested()) lookAt(placesOf[m][k], nullptr);
            });
            return;
        }
        const std::vector<char>* still = nullptr;
        for (const std::size_t i : placesOf[m]) {
            if (options.stop.stop_requested()) return;
            lookAt(i, still);
            still = &out.hidden[i];
            // The places after this one stay empty, which keeps every face of the mesh.
            if (std::find(still->begin(), still->end(), static_cast<char>(1)) == still->end()) return;
        }
    });
    if (options.stop.stop_requested()) return out;
    shareOut(scene, out, itemMeshes);
    return out;
}

// Makes meshes that became the same one mesh again and drops the spare ones, since every mesh of a scene is unique.
void joinEqualMeshes(NativeScene& scene)
{
    std::map<std::string, std::size_t> places;
    std::vector<std::size_t> moved(scene.meshes.size(), 0);
    std::vector<std::size_t> kept;
    for (std::size_t m = 0; m < scene.meshes.size(); ++m) {
        const std::string& hash = scene.meshes[m].hash;
        if (!hash.empty()) {
            const auto [place, added] = places.emplace(hash, kept.size());
            if (!added) {
                moved[m] = place->second;
                continue;
            }
        }
        moved[m] = kept.size();
        kept.push_back(m);
    }
    if (kept.size() == scene.meshes.size()) return;
    std::vector<NativeMesh> meshes;
    meshes.reserve(kept.size());
    for (const std::size_t m : kept) meshes.push_back(std::move(scene.meshes[m]));
    scene.meshes = std::move(meshes);
    for (NativeInstance& instance : scene.instances) {
        if (instance.mesh < moved.size()) instance.mesh = moved[instance.mesh];
    }
}

}

// The hidden faces of every instance.
std::vector<std::vector<char>> findHiddenFaces(const NativeScene& scene, const HiddenFacesOptions& options)
{
    return findAll(scene, options).hidden;
}

// Takes the hidden faces out.
HiddenFacesRemoved removeHiddenFaces(NativeScene& scene, const HiddenFacesOptions& options)
{
    HiddenFacesRemoved removed;
    HiddenFacesOptions once = options;
    once.everyPlace = false;
    const Findings found = findAll(scene, once);
    if (options.stop.stop_requested()) return removed;
    std::vector<std::size_t> cut;
    std::vector<long long> faces(scene.meshes.size(), 0);
    std::vector<long long> triangles(scene.meshes.size(), 0);
    for (std::size_t m = 0; m < found.lost.size(); ++m) {
        if (found.lost[m].empty()) continue;
        cut.push_back(m);
        std::set<std::uint32_t> regions;
        for (std::size_t t = 0; t < found.lost[m].size(); ++t) {
            if (!found.lost[m][t]) continue;
            regions.insert(found.facts[m].region[t]);
            ++triangles[m];
        }
        faces[m] = static_cast<long long>(regions.size());
    }
    if (cut.empty()) return removed;
    for (NativeInstance& instance : scene.instances) {
        const std::size_t m = instance.mesh;
        if (m >= scene.meshes.size() || triangles[m] == 0) continue;
        removed.faces += faces[m];
        removed.triangles += triangles[m];
        const NativeMesh& mesh = scene.meshes[m];
        const std::vector<char>& lost = found.lost[m];
        if (instance.kind == "walls") {
            const bool mirrored = determinantOf(instance.transform) < 0.0;
            for (std::size_t t = 0; t < lost.size(); ++t) {
                if (!lost[t]) continue;
                const Triangle world = placedTriangle(mesh, instance.transform, t, mirrored);
                removed.walls.push_back({nativekit::toFloat(world.p[0]), nativekit::toFloat(world.p[1]), nativekit::toFloat(world.p[2])});
            }
        }
        if (instance.materials.empty()) continue;
        // A slot with no face left goes, and the material chosen for it with it.
        std::vector<std::string> materials;
        for (std::size_t s = 0; s < mesh.submeshes.size(); ++s) {
            const auto [first, last] = trianglesOf(mesh.submeshes[s], lost.size());
            bool stays = false;
            for (std::size_t t = first; t < last && !stays; ++t) stays = lost[t] == 0;
            if (stays) materials.push_back(s < instance.materials.size() ? instance.materials[s] : std::string());
        }
        instance.materials = std::move(materials);
    }
    tbb::parallel_for(std::size_t(0), cut.size(), [&](std::size_t k) {
        const std::size_t m = cut[k];
        std::vector<char> keep(found.lost[m].size(), 0);
        for (std::size_t t = 0; t < keep.size(); ++t) keep[t] = found.lost[m][t] ? 0 : 1;
        scene.meshes[m] = nativecut::pickTriangles(scene.meshes[m], keep);
    });
    joinEqualMeshes(scene);
    return removed;
}

}

namespace {

// Takes out the faces nobody can see before any other step looks at the meshes, unless the export keeps them.
class HiddenFacesStep : public NativeStep {
public:
    std::string_view id() const override { return "hidden_faces"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return 20; }

    Status run(NativeBuildContext& context) const override
    {
        nativeexport::State* state = nativeexport::g_state;
        if (!state || !state->removeHiddenFaces) return {};
        nativehidden::HiddenFacesOptions options;
        options.keepLibrary = state->link;
        options.stop = context.stop;
        if (state->kit) options.keepKinds = kitCovers(*state->kit);
        nativehidden::HiddenFacesRemoved removed = nativehidden::removeHiddenFaces(context.scene, options);
        if (context.stop.stop_requested()) return fail(ErrorCode::Cancelled, "The export was stopped.");
        state->hiddenFaces = removed.faces;
        state->hiddenTriangles = removed.triangles;
        state->hiddenWalls = std::move(removed.walls);
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<HiddenFacesStep>());

}

}
