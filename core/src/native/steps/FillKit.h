#pragma once

#include "StepKit.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth::nativefill {

using nativekit::Soup;
using UV = std::vector<Vec2>;
using Joint = std::function<double(double)>;

inline constexpr double kEpsilon = 1e-6;

// The slots of one fill's parts, the way the opening's materials name them.
struct FillSlots {
    std::string frame;
    std::string door;
    std::string glass;
    std::string handle;
};

// Where a point of the opening's own box lies in the world (BuildGeometry.h OpeningBuild).
struct Place {
    double cx = 0.0;
    double cy = 0.0;
    double tx = 1.0;
    double ty = 0.0;
    double rx = 0.0;
    double ry = 1.0;
    double z0 = 0.0;
    double sill = 0.0;
    double shear = 0.0;

    Vec3 operator()(double u, double v, double w) const {
        const double across = w + shear * (sill + v);
        return {cx + tx * u + rx * across, cy + ty * u + ry * across, z0 + v};
    }
};

// What a fill is given and what it fills.
struct FillInput {
    const BuildPlan* plan = nullptr;
    const FloorBuild* floor = nullptr;
    const OpeningBuild* opening = nullptr; // already moved across the wall by its depth
    FillSlots slots;
    Place place;
    Soup soup;
    Soup moving;          // the part that swings (a door leaf and its handles, a window sash), made into its own object
    double openAngle = 0.0; // degrees the moving part opens by; set by a fill that makes one
    std::string suffix;   // object name ending: Door, Window
    std::string kind;     // plynth_kind: door, window
    std::string projectFolder;
    std::vector<std::pair<std::string, std::string>> warnings; // code, message
    const std::vector<PartAssetPlacement>* partAssets = nullptr;
};

// Runs body so that what it adds goes into the moving part instead of the fixed one.
template <class Body>
void asMoving(FillInput& in, Body&& body) {
    std::swap(in.soup, in.moving);
    body();
    std::swap(in.soup, in.moving);
}

// Makes the faces of one fill into input.soup. False when nothing was made.
using FillBuild = std::function<bool(FillInput&)>;

// Adds a fill to the registry. False, and it is dropped, when the id is taken.
bool registerFill(std::string id, std::vector<OpeningType> types, FillBuild build);

// The fill with an id, or the one that serves an opening type; null when there is none.
const FillBuild* findFill(std::string_view id);
const FillBuild* fillForType(OpeningType type);

// How far a hinged door leaf or window sash opens, in degrees.
inline double openAngleOf(OpeningType type) {
    return type == OpeningType::Window ? 70.0 : 90.0;
}

// The angle a leaf opens by: positive when its free edge turns counter clockwise seen from above.
inline double openingAngle(const OpeningBuild& o, double angle) {
    const double free = o.hinge == HingeEnd::Start ? 1.0 : -1.0;
    const double toward = o.swing == WallSide::Right ? 1.0 : -1.0;
    const double turn = (free * o.tangent.x) * (toward * o.right.y) - (free * o.tangent.y) * (toward * o.right.x);
    return turn > 0.0 ? angle : -angle;
}

struct FillRegistrar {
    FillRegistrar(std::string id, std::vector<OpeningType> types, FillBuild build) {
        registerFill(std::move(id), std::move(types), std::move(build));
    }
};

// ----- shapes in the opening's box -----

inline UV oriented(UV ring, bool anticlockwise) {
    if ((nativekit::ringArea(ring) > 0.0) != anticlockwise) {
        std::reverse(ring.begin(), ring.end());
    }
    return ring;
}

// Adds a prism whose cross section is a polygon with holes in the (u, v) plane, between w0 and w1.
inline void addPrism(FillInput& in, const UV& outline, const std::vector<UV>& holes, double w0, double w1,
                     const std::string& slot) {
    if (outline.size() < 3) {
        return;
    }
    const Place& place = in.place;
    std::vector<UV> rings;
    rings.push_back(oriented(outline, true));
    for (const UV& h : holes) {
        if (h.size() >= 3) {
            rings.push_back(oriented(h, false));
        }
    }
    const Vec3 right{place.rx, place.ry, 0.0};
    const auto tris = nativekit::triangulate(rings);
    std::vector<Vec2> flat;
    for (const UV& r : rings) {
        flat.insert(flat.end(), r.begin(), r.end());
    }
    for (const nativekit::Tri& t : tris) {
        const Vec3 f[3] = {place(flat[t[0]].x, flat[t[0]].y, w1), place(flat[t[1]].x, flat[t[1]].y, w1),
                           place(flat[t[2]].x, flat[t[2]].y, w1)};
        const Vec3 b[3] = {place(flat[t[0]].x, flat[t[0]].y, w0), place(flat[t[1]].x, flat[t[1]].y, w0),
                           place(flat[t[2]].x, flat[t[2]].y, w0)};
        if (nativekit::dot(nativekit::cross(f[1] - f[0], f[2] - f[0]), right) >= 0.0) {
            in.soup.triangle(f[0], f[1], f[2], slot);
            in.soup.triangle(b[0], b[2], b[1], slot);
        } else {
            in.soup.triangle(f[0], f[2], f[1], slot);
            in.soup.triangle(b[0], b[1], b[2], slot);
        }
    }
    const Vec3 up{0.0, 0.0, 1.0};
    const Vec3 along{place.tx, place.ty, 0.0};
    for (const UV& ring : rings) {
        for (std::size_t i = 0; i < ring.size(); ++i) {
            const Vec2& p = ring[i];
            const Vec2& q = ring[(i + 1) % ring.size()];
            const Vec2 e{q.x - p.x, q.y - p.y};
            const Vec2 out{e.y, -e.x};
            const Vec3 outward = along * out.x + up * out.y;
            const Vec3 a0 = place(p.x, p.y, w0);
            const Vec3 a1 = place(q.x, q.y, w0);
            const Vec3 b1 = place(q.x, q.y, w1);
            const Vec3 b0 = place(p.x, p.y, w1);
            if (nativekit::dot(nativekit::cross(a1 - a0, b1 - a1), outward) >= 0.0) {
                in.soup.quad(a0, a1, b1, b0, slot);
            } else {
                in.soup.quad(a0, b0, b1, a1, slot);
            }
        }
    }
}

// Returns the box around a list of (u, v) points as {u0, u1, v0, v1}.
struct Bounds {
    double u0 = 0.0;
    double u1 = 0.0;
    double v0 = 0.0;
    double v1 = 0.0;
};

inline Bounds boundsOf(const UV& points) {
    Bounds b{points[0].x, points[0].x, points[0].y, points[0].y};
    for (const Vec2& p : points) {
        b.u0 = std::min(b.u0, p.x);
        b.u1 = std::max(b.u1, p.x);
        b.v0 = std::min(b.v0, p.y);
        b.v1 = std::max(b.v1, p.y);
    }
    return b;
}

// Says whether an outline is a plain rectangle that covers its box.
inline bool isBox(const UV& points) {
    if (points.size() < 4) {
        return false;
    }
    const Bounds b = boundsOf(points);
    if (b.u1 - b.u0 <= kEpsilon || b.v1 - b.v0 <= kEpsilon) {
        return false;
    }
    for (const Vec2& p : points) {
        const bool onU = std::abs(p.x - b.u0) <= kEpsilon || std::abs(p.x - b.u1) <= kEpsilon;
        const bool onV = std::abs(p.y - b.v0) <= kEpsilon || std::abs(p.y - b.v1) <= kEpsilon;
        if (!(onU || onV)) {
            return false;
        }
    }
    const double box = (b.u1 - b.u0) * (b.v1 - b.v0);
    return std::abs(std::abs(nativekit::ringArea(points)) - box) <= kEpsilon * std::max(1.0, box);
}

// Adds a closed six sided block from u0 to u1, v0 to v1 and w0 to w1. start and end are empty for a square end, or
// give u from w for an end cut on a slant, as at a glass corner. False when the block would have no size.
inline bool addBlock(FillInput& in, double u0, double u1, double v0, double v1, double w0, double w1,
                     const std::string& slot, const Joint& start = {}, const Joint& end = {}) {
    double ends[2][2];
    const double ws[2] = {w0, w1};
    for (int j = 0; j < 2; ++j) {
        const double a = start ? start(ws[j]) : u0;
        const double b = end ? end(ws[j]) : u1;
        if (b - a <= kEpsilon) {
            return false;
        }
        ends[j][0] = a;
        ends[j][1] = b;
    }
    if (v1 - v0 <= kEpsilon || w1 - w0 <= kEpsilon) {
        return false;
    }
    const double vs[2] = {v0, v1};
    Vec3 p[2][2][2];
    Vec3 centre{};
    for (int s = 0; s < 2; ++s) {
        for (int i = 0; i < 2; ++i) {
            for (int j = 0; j < 2; ++j) {
                p[s][i][j] = in.place(ends[j][s], vs[i], ws[j]);
                centre = centre + p[s][i][j] * 0.125;
            }
        }
    }
    auto face = [&](Vec3 a, Vec3 b, Vec3 c, Vec3 d) {
        const Vec3 mid = (a + b + c + d) * 0.25;
        const Vec3 n = nativekit::cross(b - a, c - a);
        if (nativekit::dot(n, mid - centre) >= 0.0) {
            in.soup.quad(a, b, c, d, slot);
        } else {
            in.soup.quad(a, d, c, b, slot);
        }
    };
    face(p[0][0][0], p[0][1][0], p[0][1][1], p[0][0][1]);
    face(p[1][0][0], p[1][0][1], p[1][1][1], p[1][1][0]);
    face(p[0][0][0], p[0][0][1], p[1][0][1], p[1][0][0]);
    face(p[0][1][0], p[1][1][0], p[1][1][1], p[0][1][1]);
    face(p[0][0][0], p[1][0][0], p[1][1][0], p[0][1][0]);
    face(p[0][0][1], p[0][1][1], p[1][1][1], p[1][0][1]);
    return true;
}

// The smallest and largest u of the polygon at height v.
inline std::optional<std::pair<double, double>> spanAt(const UV& points, double v) {
    std::vector<double> found;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const Vec2& a = points[i];
        const Vec2& b = points[(i + 1) % points.size()];
        if ((a.y - v) * (b.y - v) <= 0.0 && std::abs(b.y - a.y) > kEpsilon) {
            found.push_back(a.x + (b.x - a.x) * (v - a.y) / (b.y - a.y));
        }
    }
    if (found.empty()) {
        return std::nullopt;
    }
    return std::make_pair(*std::min_element(found.begin(), found.end()), *std::max_element(found.begin(), found.end()));
}

inline std::optional<std::pair<double, double>> verticalSpan(const UV& points, double u) {
    UV swapped;
    for (const Vec2& p : points) {
        swapped.push_back({p.y, p.x});
    }
    return spanAt(swapped, u);
}

// The band between the outline and the inner outline: one U shaped ring when the inner outline stands on the
// bottom of the outline (a door), otherwise the outline with the inner outline as a hole.
inline std::pair<UV, std::vector<UV>> frameBand(const UV& outline, const UV& inner) {
    double bottom = outline[0].y;
    for (const Vec2& p : outline) {
        bottom = std::min(bottom, p.y);
    }
    double innerBottom = inner[0].y;
    for (const Vec2& p : inner) {
        innerBottom = std::min(innerBottom, p.y);
    }
    if (!(innerBottom <= bottom + kEpsilon)) {
        UV hole = inner;
        std::reverse(hole.begin(), hole.end());
        return {outline, {hole}};
    }
    auto leftmostLow = [&](const UV& ring) {
        std::size_t best = 0;
        for (std::size_t i = 1; i < ring.size(); ++i) {
            const bool ai = ring[i].y > bottom + kEpsilon;
            const bool ab = ring[best].y > bottom + kEpsilon;
            if (ai < ab || (ai == ab && ring[i].x < ring[best].x)) {
                best = i;
            }
        }
        return best;
    };
    const std::size_t start = leftmostLow(inner);
    UV rotated(inner.begin() + static_cast<std::ptrdiff_t>(start), inner.end());
    rotated.insert(rotated.end(), inner.begin(), inner.begin() + static_cast<std::ptrdiff_t>(start));
    std::size_t bottomRight = 1;
    while (bottomRight + 1 < rotated.size() && rotated[bottomRight + 1].y <= bottom + kEpsilon) {
        ++bottomRight;
    }
    const std::size_t leftStart = leftmostLow(outline);
    UV ringOutline(outline.begin() + static_cast<std::ptrdiff_t>(leftStart), outline.end());
    ringOutline.insert(ringOutline.end(), outline.begin(), outline.begin() + static_cast<std::ptrdiff_t>(leftStart));
    std::size_t rightEnd = 1;
    while (rightEnd + 1 < ringOutline.size() && ringOutline[rightEnd + 1].y <= bottom + kEpsilon) {
        ++rightEnd;
    }
    UV ring;
    ring.push_back(ringOutline[0]);
    ring.push_back(rotated[0]);
    for (std::size_t i = rotated.size(); i > bottomRight; --i) {
        ring.push_back(rotated[i - 1]);
    }
    ring.insert(ring.end(), ringOutline.begin() + static_cast<std::ptrdiff_t>(rightEnd), ringOutline.end());
    return {ring, {}};
}

inline std::vector<double> divisions(double a, double b, int count) {
    std::vector<double> out;
    for (int k = 1; k < count; ++k) {
        out.push_back(a + (b - a) * k / count);
    }
    return out;
}

inline int partCount(double span, double most) {
    if (span <= most + kEpsilon) {
        return 1;
    }
    return static_cast<int>(std::ceil(span / most - kEpsilon));
}

// Cuts a polygon to the part between u = a and u = b.
inline UV clipStrip(const UV& points, double a, double b) {
    auto keep = [](const UV& pts, const std::function<bool(Vec2)>& inside, const std::function<Vec2(Vec2, Vec2)>& cross) {
        UV out;
        for (std::size_t i = 0; i < pts.size(); ++i) {
            const Vec2 p = pts[i];
            const Vec2 q = pts[(i + 1) % pts.size()];
            if (inside(p)) {
                out.push_back(p);
            }
            if (inside(p) != inside(q)) {
                out.push_back(cross(p, q));
            }
        }
        return out;
    };
    auto at = [](Vec2 p, Vec2 q, double u) {
        const double t = (u - p.x) / (q.x - p.x);
        return Vec2{u, p.y + (q.y - p.y) * t};
    };
    UV cut = keep(points, [&](Vec2 p) { return p.x >= a; }, [&](Vec2 p, Vec2 q) { return at(p, q, a); });
    if (!cut.empty()) {
        cut = keep(cut, [&](Vec2 p) { return p.x <= b; }, [&](Vec2 p, Vec2 q) { return at(p, q, b); });
    }
    UV unique;
    for (const Vec2& p : cut) {
        if (unique.empty() || std::abs(p.x - unique.back().x) > kEpsilon || std::abs(p.y - unique.back().y) > kEpsilon) {
            unique.push_back(p);
        }
    }
    if (unique.size() > 1 && std::abs(unique.front().x - unique.back().x) <= kEpsilon &&
        std::abs(unique.front().y - unique.back().y) <= kEpsilon) {
        unique.pop_back();
    }
    if (unique.size() < 3 || std::abs(nativekit::ringArea(unique)) <= kEpsilon) {
        return {};
    }
    return unique;
}

struct MullionSizes {
    double frameDepth = 0.07;
    double mullionWidth = 0.04;
    double mullionDepth = 0.05;
    double glass = 0.006;
    double most = 1.2;
};

// A framed window of any shape with fixed glass: the frame band, vertical mullions so no pane is wider than most,
// and one glass pane between each pair of mullions.
inline void addMullioned(FillInput& in, const UV& outline, const UV& inner, const std::string& frameSlot,
                         const std::string& glassSlot, const MullionSizes& sizes) {
    auto band = frameBand(outline, inner);
    const double half = sizes.frameDepth / 2.0;
    addPrism(in, band.first, band.second, -half, half, frameSlot);
    const Bounds b = boundsOf(inner);
    const std::vector<double> lines = divisions(b.u0, b.u1, partCount(b.u1 - b.u0, sizes.most));
    const double bar = sizes.mullionWidth / 2.0;
    const double depth = sizes.mullionDepth / 2.0;
    for (double u : lines) {
        const auto span = verticalSpan(inner, u);
        if (span) {
            addBlock(in, u - bar, u + bar, span->first, span->second, -depth, depth, frameSlot);
        }
    }
    std::vector<double> edges{b.u0};
    edges.insert(edges.end(), lines.begin(), lines.end());
    edges.push_back(b.u1);
    const double glass = sizes.glass / 2.0;
    for (std::size_t k = 0; k + 1 < edges.size(); ++k) {
        const double left = edges[k] + (k > 0 ? bar : 0.0);
        const double right = edges[k + 1] - (k + 1 < edges.size() - 1 ? bar : 0.0);
        const UV pane = clipStrip(inner, left, right);
        if (!pane.empty()) {
            addPrism(in, pane, {}, -glass, glass, glassSlot);
        }
    }
}

// The joint of one corner jamb: u from w. sign is 1 for the end jamb and -1 for the start jamb.
inline Joint jointOf(const OpeningBuild& opening, const std::optional<OpeningCorner>& corner, const OpeningBuild* other,
                     double sign) {
    if (!corner) {
        return {};
    }
    const double u = corner->u;
    if (other == nullptr || other->id == opening.id) {
        return [u](double) { return u; };
    }
    const Vec2 ta = opening.tangent;
    const Vec2 tb = other->tangent;
    if (std::abs(ta.x * tb.y - ta.y * tb.x) < 0.05) {
        return [u](double) { return u; };
    }
    const double cx = opening.centre.x + ta.x * u;
    const double cy = opening.centre.y + ta.y * u;
    const double alongB = (cx - other->centre.x) * tb.x + (cy - other->centre.y) * tb.y;
    const double signB = alongB > 0.0 ? 1.0 : -1.0;
    const double nx = sign * ta.x - signB * tb.x;
    const double ny = sign * ta.y - signB * tb.y;
    const double along = ta.x * nx + ta.y * ny;
    if (std::abs(along) <= kEpsilon) {
        return [u](double) { return u; };
    }
    const Vec2 ra = opening.right;
    const double slope = (ra.x * nx + ra.y * ny) / along;
    return [u, slope](double w) { return u - w * slope; };
}

inline const OpeningBuild* otherOpening(const FloorBuild& floor, const Id& id) {
    for (const OpeningBuild& o : floor.openings) {
        if (o.id == id) {
            return &o;
        }
    }
    return nullptr;
}

// The joints of the start and end jambs of an opening.
inline std::pair<Joint, Joint> cornerEnds(const FloorBuild& floor, const OpeningBuild& opening) {
    const OpeningBuild* a = opening.cornerStart ? otherOpening(floor, opening.cornerStart->opening) : nullptr;
    const OpeningBuild* b = opening.cornerEnd ? otherOpening(floor, opening.cornerEnd->opening) : nullptr;
    return {jointOf(opening, opening.cornerStart, a, -1.0), jointOf(opening, opening.cornerEnd, b, 1.0)};
}


}
