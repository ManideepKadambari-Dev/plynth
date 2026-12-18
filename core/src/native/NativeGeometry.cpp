#include "NativeGeometry.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace plynth::nativegeo {

namespace {

struct Node {
    double x = 0.0;
    double y = 0.0;
    int index = 0; // position in the caller's point list
};

// Twice the signed area of the triangle a, b, c.
double cross3(const Node& a, const Node& b, const Node& c)
{
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

bool samePlace(const Node& a, const Node& b) { return a.x == b.x && a.y == b.y; }

// True when p lies inside or on the triangle a, b, c (anticlockwise).
bool inTriangle(const Node& a, const Node& b, const Node& c, const Node& p)
{
    return cross3(a, b, p) >= 0.0 && cross3(b, c, p) >= 0.0 && cross3(c, a, p) >= 0.0;
}

// True when p lies strictly inside the triangle a, b, c (anticlockwise).
bool strictlyInTriangle(const Node& a, const Node& b, const Node& c, const Node& p)
{
    constexpr double kMargin = 1e-12;
    return cross3(a, b, p) > kMargin && cross3(b, c, p) > kMargin && cross3(c, a, p) > kMargin;
}

// The angle, anticlockwise from direction a to direction b, from 0 up to a whole turn.
double turnFrom(const Node& a, const Node& b)
{
    double t = std::atan2(a.x * b.y - a.y * b.x, a.x * b.x + a.y * b.y);
    return t >= 0.0 ? t : t + 2.0 * 3.14159265358979323846;
}

// True when the direction from q toward target lies inside the corner of a ring at q, the side of its edges on the
// left (the inside of an anticlockwise ring, the outside of a clockwise hole).
bool pointsIntoCorner(const Node& q, const Node& prev, const Node& next, const Node& target)
{
    const Node toNext{next.x - q.x, next.y - q.y, 0};
    const Node toPrev{prev.x - q.x, prev.y - q.y, 0};
    const Node toTarget{target.x - q.x, target.y - q.y, 0};
    double whole = turnFrom(toNext, toPrev);
    if (whole < 1e-12) whole = 2.0 * 3.14159265358979323846;
    return turnFrom(toNext, toTarget) < whole - 1e-12;
}

// True when the segment a-b runs through the edge c-d, or over a corner of it. Meeting at an end point is allowed.
bool segmentsConflict(const Node& a, const Node& b, const Node& c, const Node& d)
{
    constexpr double kClose = 1e-12;
    const auto lies = [&](const Node& p) {
        return std::fabs(cross3(a, b, p)) < kClose && p.x >= std::min(a.x, b.x) - kClose && p.x <= std::max(a.x, b.x) + kClose &&
               p.y >= std::min(a.y, b.y) - kClose && p.y <= std::max(a.y, b.y) + kClose;
    };
    for (const Node* p : {&c, &d}) {
        if (!samePlace(*p, a) && !samePlace(*p, b) && lies(*p)) return true;
    }
    if (samePlace(a, c) || samePlace(a, d) || samePlace(b, c) || samePlace(b, d)) return false;
    const double d1 = cross3(a, b, c);
    const double d2 = cross3(a, b, d);
    const double d3 = cross3(c, d, a);
    const double d4 = cross3(c, d, b);
    return d1 != 0.0 && d2 != 0.0 && d3 != 0.0 && d4 != 0.0 && (d1 > 0.0) != (d2 > 0.0) && (d3 > 0.0) != (d4 > 0.0);
}

// Joins every hole to the outline with a bridge, so one ring with doubled bridge points is left. The outline runs
// anticlockwise and the holes clockwise. Each bridge is the shortest line from the hole to the ring that crosses no
// edge and leaves both corners on the inside, so the result stays a ring that touches itself only along bridges.
std::vector<Node> bridgeHoles(std::vector<Node> outer, std::vector<std::vector<Node>> holes)
{
    std::sort(holes.begin(), holes.end(), [](const std::vector<Node>& a, const std::vector<Node>& b) {
        const auto maxX = [](const std::vector<Node>& h) {
            double m = -std::numeric_limits<double>::infinity();
            for (const Node& n : h) m = std::max(m, n.x);
            return m;
        };
        return maxX(a) > maxX(b);
    });
    const auto edgesOf = [](const std::vector<Node>& ring, std::vector<std::pair<Node, Node>>& into) {
        for (std::size_t i = 0; i < ring.size(); ++i) into.emplace_back(ring[i], ring[(i + 1) % ring.size()]);
    };
    for (std::size_t which = 0; which < holes.size(); ++which) {
        const std::vector<Node>& hole = holes[which];
        if (hole.size() < 3) continue;
        std::vector<std::pair<Node, Node>> edges;
        edgesOf(outer, edges);
        edgesOf(hole, edges);
        for (std::size_t later = which + 1; later < holes.size(); ++later) edgesOf(holes[later], edges);
        struct Pair {
            double distance;
            std::size_t holeAt;
            std::size_t outerAt;
        };
        std::vector<Pair> pairs;
        for (std::size_t h = 0; h < hole.size(); ++h) {
            for (std::size_t o = 0; o < outer.size(); ++o) {
                const double dx = hole[h].x - outer[o].x;
                const double dy = hole[h].y - outer[o].y;
                pairs.push_back({dx * dx + dy * dy, h, o});
            }
        }
        std::stable_sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) { return a.distance < b.distance; });
        for (const Pair& pair : pairs) {
            const Node& hp = hole[pair.holeAt];
            const Node& op = outer[pair.outerAt];
            const bool crosses = std::any_of(edges.begin(), edges.end(), [&](const std::pair<Node, Node>& e) {
                return segmentsConflict(hp, op, e.first, e.second);
            });
            if (crosses) continue;
            if (!pointsIntoCorner(hp, hole[(pair.holeAt + hole.size() - 1) % hole.size()], hole[(pair.holeAt + 1) % hole.size()], op)) continue;
            // The bridge leaves from the copy of that outline point whose corner faces the hole.
            std::size_t at = outer.size();
            for (std::size_t k = 0; k < outer.size() && at == outer.size(); ++k) {
                if (samePlace(outer[k], op) &&
                    pointsIntoCorner(outer[k], outer[(k + outer.size() - 1) % outer.size()], outer[(k + 1) % outer.size()], hp)) {
                    at = k;
                }
            }
            if (at == outer.size()) continue;
            std::vector<Node> merged;
            merged.reserve(outer.size() + hole.size() + 2);
            for (std::size_t i = 0; i <= at; ++i) merged.push_back(outer[i]);
            for (std::size_t k = 0; k <= hole.size(); ++k) merged.push_back(hole[(pair.holeAt + k) % hole.size()]);
            merged.push_back(outer[at]);
            for (std::size_t i = at + 1; i < outer.size(); ++i) merged.push_back(outer[i]);
            outer = std::move(merged);
            break;
        }
    }
    return outer;
}

// Cuts one ring (anticlockwise, bridged holes allowed) into triangles by ear clipping.
void earClip(std::vector<Node> ring, std::vector<std::array<int, 3>>& out)
{
    while (ring.size() > 3) {
        const std::size_t n = ring.size();
        bool clipped = false;
        // Pass 0 refuses an ear with any point inside or on it, pass 1 only one with a point strictly inside, pass 2 takes any.
        for (int pass = 0; pass < 3 && !clipped; ++pass) {
            for (std::size_t i = 0; i < n; ++i) {
                const Node& a = ring[(i + n - 1) % n];
                const Node& b = ring[i];
                const Node& c = ring[(i + 1) % n];
                if (cross3(a, b, c) <= 0.0) continue;
                if (pass < 2) {
                    bool blocked = false;
                    for (std::size_t k = 0; k < n && !blocked; ++k) {
                        const Node& q = ring[k];
                        if (samePlace(q, a) || samePlace(q, b) || samePlace(q, c)) continue;
                        const Node& qp = ring[(k + n - 1) % n];
                        const Node& qn = ring[(k + 1) % n];
                        if (cross3(qp, q, qn) > 0.0) continue;
                        if (pass == 0 ? inTriangle(a, b, c, q) : strictlyInTriangle(a, b, c, q)) blocked = true;
                    }
                    if (blocked) continue;
                }
                out.push_back({a.index, b.index, c.index});
                ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(i));
                clipped = true;
                break;
            }
        }
        if (clipped) continue;
        // No ear: drop a point that adds no area, or give up with a fan so the area is never lost.
        bool dropped = false;
        for (std::size_t i = 0; i < n; ++i) {
            const Node& a = ring[(i + n - 1) % n];
            const Node& b = ring[i];
            const Node& c = ring[(i + 1) % n];
            if (std::fabs(cross3(a, b, c)) <= 1e-14 || samePlace(a, b)) {
                ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(i));
                dropped = true;
                break;
            }
        }
        if (dropped) continue;
        for (std::size_t i = 1; i + 1 < ring.size(); ++i) {
            if (cross3(ring[0], ring[i], ring[i + 1]) > 0.0) out.push_back({ring[0].index, ring[i].index, ring[i + 1].index});
        }
        return;
    }
    if (ring.size() == 3 && cross3(ring[0], ring[1], ring[2]) > 0.0) out.push_back({ring[0].index, ring[1].index, ring[2].index});
}

}

// The area of a ring seen from +Z.
double ringArea(const std::vector<Vec2>& ring)
{
    double total = 0.0;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec2& p = ring[i];
        const Vec2& q = ring[(i + 1) % ring.size()];
        total += p.x * q.y - q.x * p.y;
    }
    return total / 2.0;
}

// The Newell normal of a ring of points.
Vec3 newellNormal(const std::vector<Vec3>& ring)
{
    Vec3 n;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec3& p = ring[i];
        const Vec3& q = ring[(i + 1) % ring.size()];
        n.x += (p.y - q.y) * (p.z + q.z);
        n.y += (p.z - q.z) * (p.x + q.x);
        n.z += (p.x - q.x) * (p.y + q.y);
    }
    return n;
}

// Triangles of a polygon with holes.
std::vector<std::array<int, 3>> triangulate(const std::vector<Vec2>& outline, const std::vector<std::vector<Vec2>>& holes)
{
    std::vector<std::array<int, 3>> out;
    if (outline.size() < 3) return out;
    const Vec2 origin = outline.front();
    int next = 0;
    const auto ringNodes = [&](const std::vector<Vec2>& ring, bool anticlockwise) {
        std::vector<Node> nodes;
        nodes.reserve(ring.size());
        for (const Vec2& p : ring) nodes.push_back({p.x - origin.x, p.y - origin.y, next++});
        std::vector<Vec2> shifted;
        shifted.reserve(ring.size());
        for (const Node& n : nodes) shifted.push_back({n.x, n.y});
        if ((ringArea(shifted) > 0.0) != anticlockwise) std::reverse(nodes.begin(), nodes.end());
        return nodes;
    };
    std::vector<Node> outer = ringNodes(outline, true);
    std::vector<std::vector<Node>> inner;
    for (const std::vector<Vec2>& hole : holes) inner.push_back(ringNodes(hole, false));
    if (!inner.empty()) outer = bridgeHoles(std::move(outer), std::move(inner));
    earClip(std::move(outer), out);
    return out;
}

// Triangles of a planar polygon in 3D.
std::vector<std::array<int, 3>> triangulate(const std::vector<Vec3>& outline, const std::vector<std::vector<Vec3>>& holes, Vec3 normal)
{
    if (outline.size() < 3) return {};
    Vec3 n = normalized(normal);
    if (length(n) < 0.5) n = normalized(newellNormal(outline));
    if (length(n) < 0.5) return {};
    // The in-plane axes: u from the axis the normal points along least.
    const Vec3 axis = std::fabs(n.x) <= std::fabs(n.y) && std::fabs(n.x) <= std::fabs(n.z)   ? Vec3{1, 0, 0}
                      : std::fabs(n.y) <= std::fabs(n.z)                                     ? Vec3{0, 1, 0}
                                                                                              : Vec3{0, 0, 1};
    const Vec3 u = normalized(cross(axis, n));
    const Vec3 v = cross(n, u);
    const Vec3 origin = outline.front();
    const auto flat = [&](const std::vector<Vec3>& ring) {
        std::vector<Vec2> out;
        out.reserve(ring.size());
        for (const Vec3& p : ring) {
            const Vec3 d = sub(p, origin);
            out.push_back({dot(d, u), dot(d, v)});
        }
        return out;
    };
    std::vector<std::vector<Vec2>> flatHoles;
    for (const std::vector<Vec3>& hole : holes) flatHoles.push_back(flat(hole));
    return triangulate(flat(outline), flatHoles);
}

// A ring without repeated points.
std::vector<Vec2> cleanRing(const std::vector<Vec2>& ring, double tolerance)
{
    std::vector<Vec2> out;
    for (const Vec2& p : ring) {
        if (!out.empty() && std::fabs(out.back().x - p.x) <= tolerance && std::fabs(out.back().y - p.y) <= tolerance) continue;
        out.push_back(p);
    }
    while (out.size() > 1 && std::fabs(out.front().x - out.back().x) <= tolerance && std::fabs(out.front().y - out.back().y) <= tolerance) {
        out.pop_back();
    }
    return out;
}

std::vector<Vec3> cleanRing(const std::vector<Vec3>& ring, double tolerance)
{
    std::vector<Vec3> out;
    const auto same = [&](const Vec3& a, const Vec3& b) {
        return std::fabs(a.x - b.x) <= tolerance && std::fabs(a.y - b.y) <= tolerance && std::fabs(a.z - b.z) <= tolerance;
    };
    for (const Vec3& p : ring) {
        if (!out.empty() && same(out.back(), p)) continue;
        out.push_back(p);
    }
    while (out.size() > 1 && same(out.front(), out.back())) out.pop_back();
    return out;
}


namespace {

constexpr double kSliverRatio = 50.0;
constexpr double kSliverArea = 1e-4;
constexpr double kFairRatio = 40.0;
constexpr int kMaxPieces = 64;


Vec3 centroid(const std::vector<Vec3>& ring)
{
    Vec3 sum;
    for (const Vec3& p : ring) sum = add(sum, p);
    return scale(sum, 1.0 / static_cast<double>(ring.size()));
}

// A triangle whose longest edge is long against its height and whose area is small is a sliver.
bool sliver(Vec3 a, Vec3 b, Vec3 c)
{
    const double longest = std::max({length(sub(b, a)), length(sub(c, b)), length(sub(a, c))});
    const double twice = length(cross(sub(b, a), sub(c, a)));
    if (longest <= 0.0) return false;
    return twice * 0.5 < kSliverArea && longest * longest > kSliverRatio * twice;
}

// How many pieces the stretch between two rings is cut into so no side face of it splits into slivers.
int piecesBetween(const std::vector<Vec3>& first, const std::vector<Vec3>& second)
{
    const std::size_t count = first.size();
    int need = 1;
    for (std::size_t j = 0; j < count; ++j) {
        const std::size_t j1 = (j + 1) % count;
        const Vec3 a = first[j];
        const Vec3 b = first[j1];
        const Vec3 c = second[j1];
        const Vec3 d = second[j];
        if (!(sliver(a, b, c) || sliver(a, c, d) || sliver(a, b, d) || sliver(b, c, d))) continue;
        const double width = 0.5 * (length(sub(b, a)) + length(sub(c, d)));
        const double len = 0.5 * (length(sub(d, a)) + length(sub(c, b)));
        if (width <= 1e-12 || len <= width * kFairRatio) continue;
        need = std::max(need, std::min(kMaxPieces, static_cast<int>(std::ceil(len / (kFairRatio * width)))));
    }
    return need;
}

// The rings with rings added on the straight line between two rings wherever a side face would split into slivers.
std::vector<std::vector<Vec3>> fairRings(const std::vector<std::vector<Vec3>>& rings, bool closed)
{
    std::vector<std::vector<Vec3>> out;
    const std::size_t total = rings.size();
    for (std::size_t k = 0; k < total; ++k) {
        out.push_back(rings[k]);
        if (k == total - 1 && !closed) break;
        const std::vector<Vec3>& first = rings[k];
        const std::vector<Vec3>& second = rings[(k + 1) % total];
        const int pieces = piecesBetween(first, second);
        for (int step = 1; step < pieces; ++step) {
            const double t = static_cast<double>(step) / pieces;
            std::vector<Vec3> ring;
            ring.reserve(first.size());
            for (std::size_t i = 0; i < first.size(); ++i) ring.push_back(add(first[i], scale(sub(second[i], first[i]), t)));
            out.push_back(std::move(ring));
        }
    }
    return out;
}

// The UVs of a cap: the ring's points measured in metres in the ring's own plane.
std::vector<Vec2> capUvs(const std::vector<Vec3>& ring)
{
    const Vec3 c = centroid(ring);
    Vec3 normal = newellNormal(ring);
    const double size = length(normal);
    normal = size > 0.0 ? scale(normal, 1.0 / size) : Vec3{0, 0, 1};
    Vec3 first = sub(ring[1], ring[0]);
    if (length(first) < 1e-12) first = {1, 0, 0};
    Vec3 a = cross(normal, cross(first, normal));
    const double aSize = length(a);
    a = aSize > 0.0 ? scale(a, 1.0 / aSize) : Vec3{1, 0, 0};
    const Vec3 b = cross(normal, a);
    std::vector<Vec2> out;
    for (const Vec3& p : ring) out.push_back({dot(sub(p, c), a), dot(sub(p, c), b)});
    return out;
}

bool finiteSweep(const Sweep& sweep)
{
    if (sweep.sections.size() < 2) return false;
    const std::size_t count = sweep.sections.front().size();
    if (count < 3) return false;
    for (const auto& ring : sweep.sections) {
        if (ring.size() != count) return false;
        for (const Vec3& p : ring) {
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return false;
        }
    }
    return true;
}


}

// The indexed mesh of a swept profile with its UVs.
bool sweepMesh(const Sweep& sweep, SweepMeshData& out)
{
    if (!finiteSweep(sweep)) return false;
    const std::vector<std::vector<Vec3>> rings = fairRings(sweep.sections, sweep.closed);
    const std::size_t count = rings.front().size();
    const std::size_t total = rings.size();
    std::vector<Vec3> vertices;
    for (const auto& ring : rings) vertices.insert(vertices.end(), ring.begin(), ring.end());
    std::vector<Vec3> middles;
    for (const auto& ring : rings) middles.push_back(centroid(ring));
    std::vector<double> along{0.0};
    for (std::size_t k = 1; k < total; ++k) along.push_back(along.back() + length(sub(middles[k], middles[k - 1])));
    const double pathEnd = along.back() + (sweep.closed ? length(sub(middles.front(), middles.back())) : 0.0);
    const std::vector<Vec3>& first = rings.front();
    std::vector<double> roundProfile{0.0};
    for (std::size_t j = 1; j < count; ++j) roundProfile.push_back(roundProfile.back() + length(sub(first[j], first[j - 1])));
    const double profileEnd = roundProfile.back() + length(sub(first.front(), first.back()));

    std::vector<std::vector<std::size_t>> faces;
    std::vector<std::vector<Vec2>> uvs;
    const std::size_t segments = sweep.closed ? total : total - 1;
    for (std::size_t k = 0; k < segments; ++k) {
        const std::size_t k1 = (k + 1) % total;
        const double u0 = along[k];
        const double u1 = k1 != 0 ? along[k1] : pathEnd;
        for (std::size_t j = 0; j < count; ++j) {
            const std::size_t j1 = (j + 1) % count;
            const double v0 = roundProfile[j];
            const double v1 = j1 != 0 ? roundProfile[j1] : profileEnd;
            faces.push_back({k * count + j, k * count + j1, k1 * count + j1, k1 * count + j});
            uvs.push_back({{u0, v0}, {u0, v1}, {u1, v1}, {u1, v0}});
        }
    }
    if (!sweep.closed) {
        std::vector<std::size_t> start;
        for (std::size_t j = count; j > 0; --j) start.push_back(j - 1);
        std::vector<std::size_t> end;
        for (std::size_t j = 0; j < count; ++j) end.push_back((total - 1) * count + j);
        for (const auto& cap : {start, end}) {
            std::vector<Vec3> ring;
            for (const std::size_t i : cap) ring.push_back(vertices[i]);
            faces.push_back(cap);
            uvs.push_back(capUvs(ring));
        }
    }
    double volume = 0.0;
    for (const auto& face : faces) {
        const Vec3 a = vertices[face[0]];
        for (std::size_t i = 1; i + 1 < face.size(); ++i) volume += dot(a, cross(vertices[face[i]], vertices[face[i + 1]]));
    }
    if (volume < 0.0) {
        for (auto& face : faces) std::reverse(face.begin(), face.end());
        for (auto& corner : uvs) std::reverse(corner.begin(), corner.end());
    }
    out.vertices = std::move(vertices);
    out.faces = std::move(faces);
    out.uvs = std::move(uvs);
    return true;
}

// The faces of a swept profile with their UVs.
bool sweepFaces(const Sweep& sweep, std::vector<SweepFace>& out)
{
    SweepMeshData mesh;
    if (!sweepMesh(sweep, mesh)) return false;
    for (std::size_t f = 0; f < mesh.faces.size(); ++f) {
        SweepFace face;
        for (const std::size_t i : mesh.faces[f]) face.ring.push_back(mesh.vertices[i]);
        face.uvs = mesh.uvs[f];
        out.push_back(std::move(face));
    }
    return true;
}

}
