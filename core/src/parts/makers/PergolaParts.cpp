#include "plynth/core/BuildParts.h"
#include "plynth/core/Columns.h"
#include "plynth/core/Pergolas.h"

#include "parts/PartGeometry.h"

#include <cmath>
#include <memory>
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
            out.parts.push_back(makePart(*input.project, floor, pergola, elevation));
        }
        return out;
    }

private:
    // Whether a problem of the floor leaves the pergola out.
    static bool leftOut(const std::vector<BuildProblem>& problems, const Pergola& pergola)
    {
        for (const BuildProblem& problem : problems) {
            if (problem.object == pergola.id && problem.severity == BuildSeverity::Error) return true;
        }
        return false;
    }

    // The part of one pergola: posts, beams, rafters and battens.
    static BuildPart makePart(const Project& project, const Floor& floor, const Pergola& pergola, double elevation)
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

        for (Column& post : pergolaPosts(project.plan, floor, pergola)) {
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
        for (std::size_t i = 0; i < n; ++i) {
            std::vector<Vec2> ring = boxRing(outline[i], outline[(i + 1) % n], pergola.beamWidth, pergola.beamWidth / 2.0);
            if (ring.empty()) continue;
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
