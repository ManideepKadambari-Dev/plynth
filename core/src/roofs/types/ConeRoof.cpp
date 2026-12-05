#include "plynth/core/Roofs.h"
#include "roofs/RoofParts.h"
#include "roofs/Skeleton.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace plynth {

namespace {

constexpr std::string_view kConeRoofId = "cone";

// How far inside every edge line the middle must lie, so no face is a sliver standing on its edge. An outline with
// inward corners needs more, so its nearest edge line does not flatten the whole cone.
constexpr double kMinApexDistance = 1e-3;
constexpr double kMinApexDistanceInward = 0.1;

// The middle of a ring by area, measured from its first point so a place far from the origin loses no digits.
Vec2 middleOf(const std::vector<Vec2>& ring)
{
    const Vec2 o = ring.front();
    double twice = 0.0;
    double sx = 0.0;
    double sy = 0.0;
    for (std::size_t i = 1; i + 1 < ring.size(); ++i) {
        const Vec2 a{ring[i].x - o.x, ring[i].y - o.y};
        const Vec2 b{ring[i + 1].x - o.x, ring[i + 1].y - o.y};
        const double c = a.x * b.y - a.y * b.x;
        twice += c;
        sx += (a.x + b.x) * c;
        sy += (a.y + b.y) * c;
    }
    if (std::fabs(twice) < 1e-18) return o;
    return {o.x + sx / (3.0 * twice), o.y + sy / (3.0 * twice)};
}

// The cross product of two plan directions.
double crossOf(Vec2 a, Vec2 b)
{
    return a.x * b.y - a.y * b.x;
}

// One edge line of a ring: its inward unit normal and offset, so the distance inside it is n . p - offset.
struct EdgeLine {
    Vec2 normal;
    double offset = 0.0;
};

// The edge lines of a ring turning anticlockwise. Empty when an edge has no length.
std::vector<EdgeLine> edgeLines(const std::vector<Vec2>& ring)
{
    std::vector<EdgeLine> lines;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec2 a = ring[i];
        const Vec2 b = ring[(i + 1) % ring.size()];
        const double len = std::hypot(b.x - a.x, b.y - a.y);
        if (!(len > 1e-12)) return {};
        EdgeLine line;
        line.normal = roofparts::leftOf({(b.x - a.x) / len, (b.y - a.y) / len});
        line.offset = line.normal.x * a.x + line.normal.y * a.y;
        lines.push_back(line);
    }
    return lines;
}

// The distance of the nearest edge line to a point inside them all. Below kMinApexDistance when the point does not
// see the whole ring.
double nearestLine(const std::vector<EdgeLine>& lines, Vec2 p)
{
    double nearest = 1e18;
    for (const EdgeLine& line : lines) {
        nearest = std::min(nearest, line.normal.x * p.x + line.normal.y * p.y - line.offset);
    }
    return lines.empty() ? -1.0 : nearest;
}

// A cone roof (issue 138): one face per outline edge rising to one apex above the section's middle. On a round room
// the outline has the arc segments of the room (arcSegmentCount), so the cone keeps its full detail. The apex stands
// as high as the pitch reaches from the nearest edge, so no face is steeper than the pitch; on a circle or a regular
// polygon every face has the pitch. Unlike the pyramid it also roofs outlines with inward corners, as long as the
// whole outline is seen from the middle: each face then covers the wedge between the lines from the apex through
// its edge's two ends, and two faces meet in a valley along the line to an inward corner. Other sections, and
// sections with holes, are built as a hip.
class ConeRoof final : public RoofType {
public:
    std::string_view id() const override { return kConeRoofId; }
    std::string_view name() const override { return "Cone"; }
    int sortKey() const override { return 86; }
    bool usesPitch() const override { return true; }
    bool usesDirection() const override { return false; }
    bool usesOverhang() const override { return true; }
    bool usesParapet() const override { return false; }
    std::string_view fallback() const override { return kHipRoofId; }

    // Fits a section without holes whose middle sees its whole outline.
    Status fits(const RoofInput& input) const override
    {
        if (input.section.holes.empty()) {
            const std::vector<Vec2> ring = roofskeleton::withoutStraightPoints(input.section.outline);
            if (ring.size() >= 3) {
                const std::vector<EdgeLine> lines = edgeLines(ring);
                const double least = roofskeleton::convexRing(ring) ? kMinApexDistance : kMinApexDistanceInward;
                if (nearestLine(lines, middleOf(ring)) >= least) return {};
            }
        }
        return fail(ErrorCode::InvalidValue,
                    "A cone roof needs a section without holes whose whole outline is seen from its middle, so it "
                    "is built as a hip.");
    }

    // The covering of one plane per edge, cut along the lines from the apex through the outline's corners.
    std::vector<RoofFace> build(const RoofInput& input) const override
    {
        const std::vector<Vec2> ring = roofskeleton::withoutStraightPoints(input.section.outline);
        const std::size_t count = ring.size();
        if (count < 3) return {};
        const std::vector<EdgeLine> lines = edgeLines(ring);
        if (lines.size() != count) return {};
        const Vec2 apex = middleOf(ring);
        const double nearest = nearestLine(lines, apex);
        if (!(nearest >= kMinApexDistance)) return {};
        const double slope = std::tan(input.settings.pitch * std::numbers::pi / 180.0);
        const double rise = slope * nearest;
        const double base = input.base;

        // Face i rises from its edge at base to the apex at base + rise.
        std::vector<double> rates(count);
        std::vector<Vec2> toCorner(count);
        for (std::size_t i = 0; i < count; ++i) {
            rates[i] = rise / (lines[i].normal.x * apex.x + lines[i].normal.y * apex.y - lines[i].offset);
            toCorner[i] = {ring[i].x - apex.x, ring[i].y - apex.y};
        }

        // Each wedge is the difference of two halves cut once, so neighbours share their line exactly.
        std::vector<std::vector<WorldPolygon>> leftOfRay(count);
        for (std::size_t i = 0; i < count; ++i) {
            leftOfRay[i] = roofparts::keepHalf(input.eaves, apex, roofparts::leftOf(toCorner[i]));
        }
        std::vector<roofparts::Piece> pieces;
        std::vector<roofparts::BreakLine> breaks;
        for (std::size_t i = 0; i < count; ++i) {
            breaks.push_back({apex, toCorner[i]});
            std::vector<WorldPolygon> area =
                leftOfRay[i].empty() ? leftOfRay[i] : roofparts::without(leftOfRay[i], leftOfRay[(i + 1) % count]);
            if (area.empty()) continue;
            roofparts::Piece piece;
            piece.area = std::move(area);
            const Vec2 n = lines[i].normal;
            piece.top = {rates[i] * n.x, rates[i] * n.y, base - rates[i] * lines[i].offset};
            pieces.push_back(std::move(piece));
        }

        roofskeleton::weldInnerPoints(pieces, input.eaves);

        // The height at a plan position is that of the face whose wedge holds it.
        auto height = [=](Vec2 p) {
            const Vec2 toP{p.x - apex.x, p.y - apex.y};
            for (std::size_t i = 0; i < count; ++i) {
                const Vec2 a = toCorner[i];
                const Vec2 b = toCorner[(i + 1) % count];
                if (crossOf(a, toP) >= 0.0 && crossOf(toP, b) >= 0.0) {
                    return base + rates[i] * (lines[i].normal.x * p.x + lines[i].normal.y * p.y - lines[i].offset);
                }
            }
            double lowest = 1e18;
            for (std::size_t i = 0; i < count; ++i) {
                lowest = std::min(lowest, rates[i] * (lines[i].normal.x * p.x + lines[i].normal.y * p.y - lines[i].offset));
            }
            return base + lowest;
        };
        return roofparts::pitchedFaces(input, pieces, breaks, height);
    }
};

const RoofTypeRegistrar registrar(std::make_unique<ConeRoof>());

}

}
