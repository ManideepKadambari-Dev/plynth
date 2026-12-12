#include "plynth/core/BuildParts.h"
#include "plynth/core/Collision.h"
#include "plynth/core/Decks.h"
#include "plynth/core/Storeys.h"
#include "plynth/core/WallGeometry.h"

#include "parts/DeckShape.h"
#include "parts/FoundationBand.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace plynth {

namespace {

using namespace deckshape;

// A plan ring in world X and Y, keeping its turning direction.
std::vector<Vec2> worldRing(const std::vector<Vec2>& ring)
{
    std::vector<Vec2> out;
    for (auto it = ring.rbegin(); it != ring.rend(); ++it) out.push_back(planToWorld(*it));
    return out;
}

// A plan piece as a world polygon.
WorldPolygon worldPolygon(const RingPiece& piece)
{
    WorldPolygon polygon;
    polygon.outline = worldRing(piece.outline);
    for (const std::vector<Vec2>& hole : piece.holes) polygon.holes.push_back(worldRing(hole));
    return polygon;
}

// Makes one part per deck: the floor boards or slab, the skirt under it and the collision.
class DeckMaker final : public PartMaker {
public:
    std::string_view id() const override { return "decks"; }
    int order() const override { return 20; }
    std::vector<std::string> kinds() const override { return {"deck"}; }
    std::string_view exportGroup() const override { return "surfaces"; }

    // The decks of one floor.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project) return out;
        const Floor& floor = *input.floor;
        const double level = input.levels && input.floorIndex < input.levels->size() ? (*input.levels)[input.floorIndex] : 0.0;
        std::set<Id> refused;
        for (const DeckProblem& problem : deckProblems(input.project->plan, floor)) {
            if (problem.error) refused.insert(problem.deck);
            out.problems.push_back({problem.code, problem.error ? BuildSeverity::Error : BuildSeverity::Warning,
                                    problem.message, floor.id, problem.deck, std::string(kCheckStep)});
        }
        // On the ground floor the foundation band stands out of the outer walls; a deck that reaches down beside it
        // stops at its face instead of running into it.
        const Plan& plan = input.project->plan;
        const bool banded = plan.foundation.enabled && groundLevelFloor(plan).id == floor.id;
        const Clipper2Lib::PathsD band = banded ? parts::foundationBandPaths(plan.foundation, floor, level, &input.project->settings.trim) : Clipper2Lib::PathsD{};
        for (const Deck& deck : floor.decks) {
            if (refused.count(deck.id)) continue;
            std::vector<Vec2> outline;
            for (const PlanXY& p : deck.outline) outline.push_back({p.x, p.y});
            std::vector<RingPiece> pieces = cutByWalls(floor, outline);
            if (!band.empty() && deck.top - deck.thickness < plan.foundation.height - 1e-9) {
                Clipper2Lib::PathsD subject;
                for (const RingPiece& piece : pieces) {
                    const Clipper2Lib::PathsD paths = pathsOf(piece);
                    subject.insert(subject.end(), paths.begin(), paths.end());
                }
                pieces = piecesOf(clipAndTidy(Clipper2Lib::ClipType::Difference, subject, band));
            }
            if (!pieces.empty()) out.parts.push_back(deckPart(*input.project, floor, deck, pieces, level));
        }
        return out;
    }

private:
    // The part of one deck from the pieces of its outline left outside the walls.
    static BuildPart deckPart(const Project& project, const Floor& floor, const Deck& deck,
                              const std::vector<RingPiece>& pieces, double level)
    {
        BuildPart part;
        part.object = floor.id + "_" + deck.id + "_Deck";
        part.kind = "deck";
        part.id = deck.id;
        const std::string slot = partSlot(project, Surface::Deck, deck.material).slot;
        const double top = level + deck.top;
        const double bottom = top - deck.thickness;
        const bool skirt = deck.skirt && deck.top - deck.thickness > 1e-6;
        for (const RingPiece& piece : pieces) {
            const WorldPolygon polygon = worldPolygon(piece);
            part.prisms.push_back({polygon.outline, polygon.holes, bottom, top, slot, std::string()});
            const double from = skirt ? std::min(level, bottom) : bottom;
            for (std::vector<Vec2>& convex : convexPieces(polygon)) part.collision.push_back({std::move(convex), from, top});
        }
        if (skirt) {
            const std::string skirtSlot = partSlot(project, Surface::Deck, deck.skirtMaterial).slot;
            for (const RingPiece& piece : pieces) {
                for (const RingPiece& inner : piecesOf(offsetByTurning(pathsOf(piece), -kSkirtInset))) {
                    const WorldPolygon polygon = worldPolygon(inner);
                    part.prisms.push_back({polygon.outline, polygon.holes, level, bottom, skirtSlot, std::string()});
                }
            }
        }
        return part;
    }
};

const PartMakerRegistrar registrar(std::make_unique<DeckMaker>());

}

}
