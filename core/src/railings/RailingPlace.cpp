#include "railings/RailingPlace.h"

#include "plynth/core/Geometry.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace plynth::railing {

namespace {

constexpr double kSharpestMitre = 0.2;      // cosine of half the turn; sharper corners stay square
constexpr double kAtRunEnd = 1e-7;          // metres; a point this near u = 0 or u = length is at the end
constexpr double kMinCollisionHalf = 0.02;  // metres; half the width of the thinnest collision box

// A run of the railing in the world: where it starts, which way it goes, and the mitres at its two ends.
struct RunFrame {
    Vec2 origin;
    Vec2 along{1.0, 0.0};
    Vec2 right{0.0, -1.0};
    double length = 0.0;
    double foot = 0.0;
    std::optional<Vec2> startMitre;
    std::optional<Vec2> endMitre;
};

// The unit direction of a run seen from above, or empty for a run with no length.
std::optional<Vec2> directionOf(const RailingRun& run)
{
    const double dx = run.end.x - run.start.x;
    const double dy = run.end.y - run.start.y;
    const double length = std::hypot(dx, dy);
    if (length < 1e-9) return std::nullopt;
    return Vec2{dx / length, dy / length};
}

// The direction across the mitre line where a run going in meets a run going out, or empty when the turn is
// too sharp to mitre.
std::optional<Vec2> mitreNormal(Vec2 in, Vec2 out)
{
    Vec2 n{in.x + out.x, in.y + out.y};
    const double length = std::hypot(n.x, n.y);
    if (length < 1e-9) return std::nullopt;
    n = {n.x / length, n.y / length};
    if (in.x * n.x + in.y * n.y < kSharpestMitre) return std::nullopt;
    return n;
}

// Moves a point along the run until it lies on the mitre line through a corner.
Vec2 ontoMitre(Vec2 p, Vec2 corner, Vec2 along, Vec2 normal)
{
    const double t = -((p.x - corner.x) * normal.x + (p.y - corner.y) * normal.y) / (along.x * normal.x + along.y * normal.y);
    return {p.x + along.x * t, p.y + along.y * t};
}

// A point of the run's frame in world X and Y, mitred where it lies at an end that meets another run.
Vec2 place(const RunFrame& f, double u, double v)
{
    const Vec2 p{f.origin.x + f.along.x * u + f.right.x * v, f.origin.y + f.along.y * u + f.right.y * v};
    if (f.startMitre && std::fabs(u) <= kAtRunEnd) return ontoMitre(p, f.origin, f.along, *f.startMitre);
    if (f.endMitre && std::fabs(u - f.length) <= kAtRunEnd) {
        const Vec2 corner{f.origin.x + f.along.x * f.length, f.origin.y + f.along.y * f.length};
        return ontoMitre(p, corner, f.along, *f.endMitre);
    }
    return p;
}

// A ring of the run's frame in the world, turned the way it is asked to turn.
std::vector<Vec2> placeRing(const RunFrame& f, const std::vector<Vec2>& ring, bool anticlockwise)
{
    std::vector<Vec2> out;
    for (const Vec2& p : ring) out.push_back(place(f, p.x, p.y));
    if ((signedArea(out) > 0.0) != anticlockwise) std::reverse(out.begin(), out.end());
    return out;
}

// A prism of the run's frame in the world, with its slot.
PartPrism placePrism(const RunFrame& f, const PartPrism& prism, const std::string& slot)
{
    PartPrism out;
    out.outline = placeRing(f, prism.outline, true);
    for (const std::vector<Vec2>& hole : prism.holes) out.holes.push_back(placeRing(f, hole, false));
    out.bottom = f.foot + prism.bottom;
    out.top = f.foot + prism.top;
    out.slot = slot;
    return out;
}

// A sweep of the run's frame in the world, with its slot. The frame is a mirror image of the world's, so every
// section is turned round to keep its faces looking out.
PartSweep placeSweep(const RunFrame& f, const PartSweep& sweep, const std::string& slot)
{
    PartSweep out;
    out.sweep.closed = sweep.sweep.closed;
    for (const std::vector<Vec3>& section : sweep.sweep.sections) {
        std::vector<Vec3> placed;
        for (auto it = section.rbegin(); it != section.rend(); ++it) {
            const Vec2 p = place(f, it->x, it->y);
            placed.push_back({p.x, p.y, f.foot + it->z});
        }
        out.sweep.sections.push_back(std::move(placed));
    }
    out.slot = slot;
    return out;
}

// How far the widest piece of a run reaches across its line.
double halfWidthOf(const std::vector<RailingPiece>& pieces)
{
    double half = kMinCollisionHalf;
    for (const RailingPiece& piece : pieces) {
        for (const PartPrism& prism : piece.prisms) {
            for (const Vec2& p : prism.outline) half = std::max(half, std::fabs(p.y));
        }
        for (const PartSweep& sweep : piece.sweeps) {
            for (const auto& section : sweep.sweep.sections) {
                for (const Vec3& p : section) half = std::max(half, std::fabs(p.y));
            }
        }
    }
    return half;
}

// The frame of a run with square ends.
RunFrame frameOf(const RailingRun& run, Vec2 along)
{
    RunFrame frame;
    frame.origin = {run.start.x, run.start.y};
    frame.along = along;
    frame.right = {along.y, -along.x};
    frame.length = std::hypot(run.end.x - run.start.x, run.end.y - run.start.y);
    frame.foot = run.start.z;
    return frame;
}

// Puts the pieces of one run into the part in their slots.
void addPlaced(BuildPart& part, const RunFrame& frame, const std::vector<RailingPiece>& pieces, const std::string& railSlot,
               const std::string& glassSlot)
{
    for (const RailingPiece& piece : pieces) {
        const std::string& slot = piece.role == RailingPiece::Role::Glass ? glassSlot : railSlot;
        for (const PartPrism& prism : piece.prisms) {
            if (prism.outline.size() < 3 || !(prism.top > prism.bottom)) continue;
            part.prisms.push_back(placePrism(frame, prism, slot));
        }
        for (const PartSweep& sweep : piece.sweeps) {
            if (sweep.sweep.sections.size() < 2) continue;
            part.sweeps.push_back(placeSweep(frame, sweep, slot));
        }
    }
}

}

// Says whether a line of runs closes on itself.
bool lineIsClosed(const std::vector<RailingRun>& runs)
{
    const auto same = [](const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y) < 1e-6; };
    return runs.size() >= 3 && same(runs.back().end, runs.front().start);
}

// The input of one run of a line.
RailingRunInput runInputOf(const std::vector<RailingRun>& runs, std::size_t i, double height)
{
    RailingRunInput input;
    input.length = std::hypot(runs[i].end.x - runs[i].start.x, runs[i].end.y - runs[i].start.y);
    input.height = height;
    input.postAtStart = true;
    input.postAtEnd = !lineIsClosed(runs) && i + 1 == runs.size();
    return input;
}

// Places the style's pieces along every run, with mitres at the corners and a collision box per run.
void addRuns(BuildPart& part, const std::vector<RailingRun>& runs, const RailingStyle& style, double height,
             const std::string& railSlot, const std::string& glassSlot, LeaveOut leaveOut)
{
    if (runs.empty()) return;
    std::vector<std::optional<Vec2>> directions;
    for (const RailingRun& run : runs) directions.push_back(directionOf(run));
    const bool closed = lineIsClosed(runs);
    const std::size_t last = runs.size() - 1;

    for (std::size_t i = 0; i < runs.size(); ++i) {
        if (!directions[i]) continue;
        RunFrame frame = frameOf(runs[i], *directions[i]);
        const bool hasBefore = i > 0 || closed;
        const bool hasAfter = i < last || closed;
        const std::optional<Vec2>& before = directions[i == 0 ? last : i - 1];
        const std::optional<Vec2>& after = directions[i == last ? 0 : i + 1];
        if (hasBefore && before) frame.startMitre = mitreNormal(*before, frame.along);
        if (hasAfter && after) frame.endMitre = mitreNormal(frame.along, *after);

        RailingRunInput runInput;
        runInput.length = frame.length;
        runInput.height = height;
        runInput.postAtStart = true;
        runInput.postAtEnd = !closed && i == last;
        const std::vector<RailingPiece> pieces = style.run(runInput);
        if (!leaveOut.posts && !leaveOut.infill) {
            addPlaced(part, frame, pieces, railSlot, glassSlot);
        } else {
            std::vector<RailingPiece> kept;
            for (const RailingPiece& piece : pieces) {
                const bool post = piece.role == RailingPiece::Role::Post;
                const bool infill = piece.role == RailingPiece::Role::Infill || piece.role == RailingPiece::Role::Glass;
                if ((post && leaveOut.posts) || (infill && leaveOut.infill)) continue;
                kept.push_back(piece);
            }
            addPlaced(part, frame, kept, railSlot, glassSlot);
        }

        const double half = halfWidthOf(pieces);
        RunFrame square = frame;
        square.startMitre.reset();
        square.endMitre.reset();
        CollisionPiece box;
        box.outline = placeRing(square, {{0.0, -half}, {frame.length, -half}, {frame.length, half}, {0.0, half}}, true);
        box.bottom = frame.foot;
        box.top = frame.foot + height;
        part.collision.push_back(std::move(box));
    }
}

// Places pieces of one straight run with square ends.
void addPieces(BuildPart& part, const RailingRun& run, const std::vector<RailingPiece>& pieces, const std::string& railSlot,
               const std::string& glassSlot)
{
    const std::optional<Vec2> along = directionOf(run);
    if (!along) return;
    addPlaced(part, frameOf(run, *along), pieces, railSlot, glassSlot);
}

}
