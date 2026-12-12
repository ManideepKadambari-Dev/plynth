#include "plynth/core/BuildParts.h"
#include "plynth/core/Columns.h"
#include "plynth/core/Pergolas.h"

#include "parts/PartAssetBoxes.h"
#include "parts/PartGeometry.h"

#include <cmath>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

namespace plynth {

namespace {

// An id as it may stand in an object name: "-" becomes "_".
std::string plain(const Id& id)
{
    std::string out = id;
    for (char& c : out) {
        if (c == '-') c = '_';
    }
    return out;
}

// A box seen from above: the rectangle of the given width round the line from a to b, with the ends pushed out by
// extend, as an anticlockwise ring in world X and Y. Empty for a line that is a point.
std::vector<Vec2> boxRing(Vec2 a, Vec2 b, double width, double extend)
{
    const double length = std::hypot(b.x - a.x, b.y - a.y);
    if (length < 1e-9) return {};
    const Vec2 d{(b.x - a.x) / length, (b.y - a.y) / length};
    const Vec2 n{-d.y, d.x};
    const double h = width / 2.0;
    const Vec2 from{a.x - d.x * extend, a.y - d.y * extend};
    const Vec2 to{b.x + d.x * extend, b.y + d.y * extend};
    std::vector<Vec2> ring;
    for (const Vec2& p : {Vec2{from.x + n.x * h, from.y + n.y * h}, Vec2{to.x + n.x * h, to.y + n.y * h},
                          Vec2{to.x - n.x * h, to.y - n.y * h}, Vec2{from.x - n.x * h, from.y - n.y * h}}) {
        ring.push_back(planToWorld(p));
    }
    return partgeometry::anticlockwise(std::move(ring));
}

// The beams of a closed outline as rings seen from above, each of the given width round its edge's line. At every
// corner the two beams meet on the line that bisects the bend, so they share that edge and neither overlaps the
// other. A bend sharper than about 137 degrees keeps square ends instead.
std::vector<std::vector<Vec2>> beamRings(const std::vector<Vec2>& outline, double width)
{
    constexpr double kLeast = 0.15; // the least 1 + cos of the bend
    const std::size_t n = outline.size();
    std::vector<std::vector<Vec2>> out;
    if (n < 3) return out;
    const double h = width / 2.0;
    std::vector<Vec2> normal(n);
    std::vector<bool> usable(n, false);
    for (std::size_t i = 0; i < n; ++i) {
        const Vec2 a = outline[i];
        const Vec2 b = outline[(i + 1) % n];
        const double length = std::hypot(b.x - a.x, b.y - a.y);
        if (length < 1e-9) continue;
        normal[i] = {-(b.y - a.y) / length, (b.x - a.x) / length};
        usable[i] = true;
    }
    // The point on the left or the right of the corner at vertex k, where the beams of the edges before and after it
    // meet; edge is the edge whose beam the point is for, which it falls back to a square end of.
    const auto corner = [&](std::size_t k, bool left, std::size_t edge) {
        const std::size_t before = (k + n - 1) % n;
        const Vec2 p = outline[k];
        const double side = left ? 1.0 : -1.0;
        if (usable[before] && usable[k]) {
            const Vec2 a = normal[before];
            const Vec2 b = normal[k];
            const double scale = 1.0 + a.x * b.x + a.y * b.y;
            if (scale >= kLeast) return Vec2{p.x + side * h * (a.x + b.x) / scale, p.y + side * h * (a.y + b.y) / scale};
        }
        return Vec2{p.x + side * h * normal[edge].x, p.y + side * h * normal[edge].y};
    };
    for (std::size_t i = 0; i < n; ++i) {
        if (!usable[i]) continue;
        const std::size_t next = (i + 1) % n;
        std::vector<Vec2> ring;
        for (const Vec2& p : {corner(i, true, i), corner(next, true, i), corner(next, false, i), corner(i, false, i)}) {
            ring.push_back(planToWorld(p));
        }
        out.push_back(partgeometry::anticlockwise(std::move(ring)));
    }
    return out;
}

// Makes one part for each pergola of a floor, and gives the problems of the floor's pergolas.
class PergolaParts final : public PartMaker {
public:
    std::string_view id() const override { return "pergolas"; }
    int order() const override { return 42; }
    std::vector<std::string> kinds() const override { return {"pergola"}; }
    std::string_view exportGroup() const override { return "structure"; }

    // One part for each pergola that can be built.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project) return out;
        const Floor& floor = *input.floor;
        if (floor.pergolas.empty()) return out;
        out.problems = pergolaProblems(floor);
        if (!input.levels || input.floorIndex >= input.levels->size()) return out;
        const double elevation = (*input.levels)[input.floorIndex];
        for (const Pergola& pergola : floor.pergolas) {
            if (leftOut(out.problems, pergola)) continue;
            const std::vector<Column> posts = pergolaPosts(input.project->plan, floor, pergola);
            const BuildPart whole = makePart(*input.project, floor, pergola, elevation, posts, true);
            if (pergola.asset && !wholeAsset(input, pergola, whole, elevation, out)) continue;
            const std::vector<PartAssetTarget> postBoxes = postAssetBoxes(pergola, posts, elevation);
            const bool ownPosts =
                partassets::takeFit(fitPartAsset(input, pergola.id, "pergola", "post", pergola.postAsset, PartAssetFit::Post, postBoxes), out);
            out.parts.push_back(ownPosts ? whole : makePart(*input.project, floor, pergola, elevation, posts, false));
        }
        return out;
    }

private:
    // Tries the whole pergola's asset over the outline's rectangle along the rafters. Says whether Plynth's pergola is
    // still to be built.
    static bool wholeAsset(const PartInput& input, const Pergola& pergola, const BuildPart& whole, double elevation,
                           PartOutput& out)
    {
        std::vector<Vec2> outline;
        for (const PlanXY& p : pergola.outline) outline.push_back(planToWorld({p.x, p.y}));
        outline = partgeometry::withoutRepeatedPoints(outline);
        if (!isRectangle(outline)) {
            out.problems.push_back(partassets::cannotFitShape(input, pergola.id, "pergola", pergola.asset->id,
                                                              "its outline is not a rectangle."));
            return true;
        }
        Vec2 along{outline[1].x - outline[0].x, outline[1].y - outline[0].y};
        const std::vector<PergolaLine> rafters = pergolaRafters(pergola);
        if (!rafters.empty()) {
            const Vec2 a = planToWorld(rafters.front().from);
            const Vec2 b = planToWorld(rafters.front().to);
            const Vec2 r{b.x - a.x, b.y - a.y};
            const Vec2 other{outline[2].x - outline[1].x, outline[2].y - outline[1].y};
            const auto across = [&](Vec2 e) { return std::fabs(e.x * r.y - e.y * r.x) / (std::hypot(e.x, e.y) + 1e-12); };
            if (across(other) < across(along)) along = other;
        }
        double top = elevation;
        for (const Vec3& p : partassets::partPoints(whole)) top = std::max(top, p.z);
        std::vector<Vec3> corners;
        for (const Vec2& p : outline) {
            corners.push_back({p.x, p.y, elevation});
            corners.push_back({p.x, p.y, top});
        }
        const PartAssetTarget box = partassets::boxAround(corners, {along.y, -along.x});
        return partassets::takeFit(fitPartAsset(input, pergola.id, "pergola", "pergola", pergola.asset, PartAssetFit::Box, {box}), out);
    }

    // Whether four world points make a rectangle.
    static bool isRectangle(const std::vector<Vec2>& ring)
    {
        if (ring.size() != 4) return false;
        for (std::size_t i = 0; i < 4; ++i) {
            const Vec2& a = ring[i];
            const Vec2& b = ring[(i + 1) % 4];
            const Vec2& c = ring[(i + 2) % 4];
            const Vec2 u{b.x - a.x, b.y - a.y};
            const Vec2 v{c.x - b.x, c.y - b.y};
            const double lu = std::hypot(u.x, u.y);
            const double lv = std::hypot(v.x, v.y);
            if (!(lu > 1e-6) || !(lv > 1e-6)) return false;
            if (std::fabs(u.x * v.x + u.y * v.y) / (lu * lv) > 1e-3) return false;
        }
        return true;
    }

    // One box for each post place, as a column of the post's width from the floor to the underside of the beams.
    static std::vector<PartAssetTarget> postAssetBoxes(const Pergola& pergola, const std::vector<Column>& posts, double elevation)
    {
        std::vector<PartAssetTarget> out;
        if (!pergola.postAsset) return out;
        for (const Column& post : posts) {
            PartAssetTarget box;
            box.base = {post.x, -post.y, elevation};
            box.rotationZ = post.rotation == 0.0 ? 0.0 : -post.rotation * std::numbers::pi / 180.0;
            box.width = post.width;
            box.depth = post.width;
            box.height = pergola.height;
            out.push_back(box);
        }
        return out;
    }

    // Whether a problem of the floor leaves the pergola out.
    static bool leftOut(const std::vector<BuildProblem>& problems, const Pergola& pergola)
    {
        for (const BuildProblem& problem : problems) {
            if (problem.object == pergola.id && problem.severity == BuildSeverity::Error) return true;
        }
        return false;
    }

    // The part of one pergola: posts (when withPosts), beams, rafters and battens.
    static BuildPart makePart(const Project& project, const Floor& floor, const Pergola& pergola, double elevation,
                              const std::vector<Column>& posts, bool withPosts)
    {
        BuildPart part;
        part.object = plain(floor.id) + "_" + plain(pergola.id) + "_Pergola";
        part.kind = "pergola";
        part.id = pergola.id;
        part.bevel = false;
        part.uv = PartUv::Grain;
        const std::string slot = partSlot(project, Surface::Deck, pergola.material).slot;

        const double beamBottom = elevation + pergola.height;
        const double beamTop = beamBottom + pergola.beamDepth;
        const double rafterTop = beamTop + pergola.rafterDepth;
        const double battenTop = rafterTop + pergola.rafterWidth;

        for (const Column& post : posts) {
            if (!withPosts) break;
            BuildPart postPart = columnPart(project, post, elevation, beamBottom, std::string());
            for (PartPrism& prism : postPart.prisms) {
                if (!pergola.postMaterial) prism.slot = slot;
                part.prisms.push_back(std::move(prism));
            }
            for (PartFace& face : postPart.faces) {
                if (!pergola.postMaterial) face.slot = slot;
                part.faces.push_back(std::move(face));
            }
            for (CollisionPiece& piece : postPart.collision) part.collision.push_back(std::move(piece));
        }

        std::vector<Vec2> outline;
        for (const PlanXY& p : pergola.outline) outline.push_back({p.x, p.y});
        outline = partgeometry::withoutRepeatedPoints(outline);
        const std::size_t n = outline.size();
        for (std::vector<Vec2>& ring : beamRings(outline, pergola.beamWidth)) {
            part.collision.push_back({ring, beamBottom, beamTop});
            part.prisms.push_back({std::move(ring), {}, beamBottom, beamTop, slot, std::string()});
        }
        for (const PergolaLine& line : pergolaRafters(pergola)) {
            std::vector<Vec2> ring = boxRing(line.from, line.to, pergola.rafterWidth, 0.0);
            if (ring.empty()) continue;
            part.prisms.push_back({std::move(ring), {}, beamTop, rafterTop, slot, std::string()});
        }
        for (const PergolaLine& line : pergolaBattens(pergola)) {
            std::vector<Vec2> ring = boxRing(line.from, line.to, pergola.rafterWidth, 0.0);
            if (ring.empty()) continue;
            part.prisms.push_back({std::move(ring), {}, rafterTop, battenTop, slot, std::string()});
        }
        if (pergola.covering && *pergola.covering == kCoveringGlass && n >= 3) {
            std::vector<Vec2> pane;
            for (const Vec2& p : outline) pane.push_back(planToWorld(p));
            const std::string glass = partSlot(project, Surface::Glass, std::nullopt).slot;
            part.prisms.push_back({partgeometry::anticlockwise(std::move(pane)), {}, rafterTop, rafterTop + kPergolaGlassThickness, glass,
                                   std::string()});
        }
        return part;
    }
};

const PartMakerRegistrar registrar(std::make_unique<PergolaParts>());

}

}
