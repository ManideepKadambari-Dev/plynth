#include "plynth/core/BuildParts.h"
#include "plynth/core/PartAssets.h"
#include "plynth/core/Ruins.h"
#include "plynth/core/SeededChoice.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace plynth {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kRings = 4;        // rings of points from the top of a heap to its foot
constexpr int kHalfSteps = 8;    // steps round a heap against a wall, from one side of it to the other
constexpr int kRoundSteps = 12;  // steps round a free heap

// An id as it may stand in an object name: "-" becomes "_".
std::string plain(const Id& id)
{
    std::string out = id;
    for (char& c : out) {
        if (c == '-') c = '_';
    }
    return out;
}

// Repeatable numbers for one heap, as the ruin's own (Ruins.cpp): splitmix64 from the score of the seed and key.
class Dice {
public:
    Dice(int seed, const std::string& key) : state_(choiceScore(static_cast<std::uint32_t>(seed), key, "rubble")) {}

    // A number from low up to high.
    double between(double low, double high) { return low + (high - low) * (static_cast<double>(next() >> 11) / 9007199254740992.0); }

private:
    std::uint64_t next()
    {
        state_ += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = state_;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }

    std::uint64_t state_;
};

// A face of a heap, turned so it looks away from a point inside the heap.
PartFace faceAway(std::vector<Vec3> outline, const Vec3& inside, const std::string& slot)
{
    Vec3 normal;
    Vec3 middle;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const Vec3& a = outline[i];
        const Vec3& b = outline[(i + 1) % outline.size()];
        normal.x += (a.y - b.y) * (a.z + b.z);
        normal.y += (a.z - b.z) * (a.x + b.x);
        normal.z += (a.x - b.x) * (a.y + b.y);
        middle.x += a.x;
        middle.y += a.y;
        middle.z += a.z;
    }
    const double count = static_cast<double>(outline.size());
    const Vec3 out{middle.x / count - inside.x, middle.y / count - inside.y, middle.z / count - inside.z};
    if (normal.x * out.x + normal.y * out.y + normal.z * out.z < 0.0) std::reverse(outline.begin(), outline.end());
    PartFace face;
    face.outline = std::move(outline);
    face.slot = slot;
    return face;
}

// The box an asset copy fills for one heap (PartAssets.h, fit Scatter): along the wall and out from it for a heap
// against a wall, square for a free one.
PartAssetTarget heapTarget(const RubbleHeap& heap)
{
    PartAssetTarget target;
    const bool againstWall = std::hypot(heap.facing.x, heap.facing.y) > 1e-9;
    if (!againstWall) {
        target.base = heap.base;
        target.width = 2.0 * heap.radius;
        target.depth = 2.0 * heap.radius;
        target.height = heap.height;
        return target;
    }
    // The box's front (its -y) looks the way the heap spreads, so its +y points at the wall.
    target.rotationZ = std::atan2(heap.facing.x, -heap.facing.y);
    target.base = {heap.base.x + heap.facing.x * heap.radius / 2.0, heap.base.y + heap.facing.y * heap.radius / 2.0, heap.base.z};
    target.width = 2.0 * heap.radius;
    target.depth = heap.radius;
    target.height = heap.height;
    return target;
}

// Adds one heap: a lumpy mound of triangles with a flat back on the wall (or round when free) and a flat foot, a
// few broken pieces on its skirt, and its collision hull.
void addHeap(const RubbleHeap& heap, int seed, const std::string& key, const std::string& slot, BuildPart& part)
{
    Dice dice(seed, key);
    const bool againstWall = std::hypot(heap.facing.x, heap.facing.y) > 1e-9;
    const Vec2 out = againstWall ? heap.facing : Vec2{1.0, 0.0};
    const Vec2 along{-out.y, out.x};
    const int steps = againstWall ? kHalfSteps : kRoundSteps;
    const double level = heap.base.z;
    const Vec3 peak{heap.base.x, heap.base.y, level + heap.height};

    // rings[k][j]: ring k + 1 from the peak, step j round.
    std::vector<std::vector<Vec3>> rings(kRings);
    for (int k = 0; k < kRings; ++k) {
        const double share = static_cast<double>(k + 1) / kRings;
        const int count = againstWall ? steps + 1 : steps;
        for (int j = 0; j < count; ++j) {
            const double angle = againstWall ? -kPi / 2.0 + kPi * j / steps : 2.0 * kPi * j / steps;
            const double r = heap.radius * share * dice.between(0.9, 1.1);
            const double x = std::cos(angle) * out.x + std::sin(angle) * along.x;
            const double y = std::cos(angle) * out.y + std::sin(angle) * along.y;
            const double z = k + 1 == kRings ? level : level + heap.height * (1.0 - std::pow(share, 1.4)) * dice.between(0.75, 1.1);
            rings[static_cast<std::size_t>(k)].push_back({heap.base.x + x * r, heap.base.y + y * r, z});
        }
    }
    const Vec3 inside{heap.base.x + out.x * heap.radius * (againstWall ? 0.3 : 0.0),
                      heap.base.y + out.y * heap.radius * (againstWall ? 0.3 : 0.0), level + heap.height * 0.3};
    const std::size_t count = rings.front().size();
    const std::size_t spans = againstWall ? count - 1 : count;
    for (std::size_t j = 0; j < spans; ++j) {
        const std::size_t n = (j + 1) % count;
        part.faces.push_back(faceAway({peak, rings[0][j], rings[0][n]}, inside, slot));
        for (std::size_t k = 0; k + 1 < rings.size(); ++k) {
            part.faces.push_back(faceAway({rings[k][j], rings[k + 1][j], rings[k + 1][n]}, inside, slot));
            part.faces.push_back(faceAway({rings[k][j], rings[k + 1][n], rings[k][n]}, inside, slot));
        }
    }
    std::vector<Vec3> foot;
    for (const Vec3& p : rings.back()) foot.push_back(p);
    part.faces.push_back(faceAway(foot, peak, slot));
    if (againstWall) {
        std::vector<Vec3> back{peak};
        for (std::size_t k = 0; k < rings.size(); ++k) back.push_back(rings[k].back());
        for (std::size_t k = rings.size(); k-- > 0;) back.push_back(rings[k].front());
        part.faces.push_back(faceAway(back, inside, slot));
    }

    std::vector<Vec3> hull{peak};
    for (const std::vector<Vec3>& ring : rings) hull.insert(hull.end(), ring.begin(), ring.end());
    part.hulls.push_back(std::move(hull));

    // A few broken pieces on the skirt of the heap.
    const int pieces = static_cast<int>(std::floor(dice.between(2.0, 5.0)));
    for (int p = 0; p < pieces; ++p) {
        const double angle = againstWall ? dice.between(-kPi / 2.5, kPi / 2.5) : dice.between(0.0, 2.0 * kPi);
        const double at = heap.radius * dice.between(0.55, 0.95);
        const double cx = heap.base.x + (std::cos(angle) * out.x + std::sin(angle) * along.x) * at;
        const double cy = heap.base.y + (std::cos(angle) * out.y + std::sin(angle) * along.y) * at;
        const double size = dice.between(0.06, 0.18);
        const double turn = dice.between(0.0, 2.0 * kPi);
        const int sides = dice.between(0.0, 1.0) < 0.5 ? 4 : 5;
        PartPrism piece;
        for (int s = 0; s < sides; ++s) {
            const double a = turn + 2.0 * kPi * (s + dice.between(-0.15, 0.15)) / sides;
            const double r = size * dice.between(0.8, 1.0);
            piece.outline.push_back({cx + std::cos(a) * r, cy + std::sin(a) * r});
        }
        piece.bottom = level;
        piece.top = level + size * dice.between(0.6, 1.1);
        piece.slot = slot;
        part.prisms.push_back(std::move(piece));
    }
}

// Makes the rubble of a ruin on each floor: Plynth's heaps, or the library asset of the rubble role at every heap.
class RuinRubbleParts final : public PartMaker {
public:
    std::string_view id() const override { return "ruin_rubble"; }
    int order() const override { return 90; }
    std::vector<std::string> kinds() const override { return {"rubble"}; }
    std::string_view exportGroup() const override { return "structure"; }
    bool listedFor(const Project& project) const override { return project.plan.ruin && project.plan.ruin->rubble; }

    // One part holding every heap of the floor, or the asset copies that replace them.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project || !input.levels) return out;
        const Plan& plan = input.project->plan;
        if (!plan.ruin || !plan.ruin->rubble) return out;
        const RuinFloor ruin = ruinFloor(*input.project, input.floorIndex, *input.levels, std::vector<RoofBuild>{});
        if (ruin.heaps.empty()) return out;

        const Id partId(kRuinPartId);
        if (plan.ruin->rubbleAsset) {
            std::vector<PartAssetTarget> targets;
            for (const RubbleHeap& heap : ruin.heaps) targets.push_back(heapTarget(heap));
            PartAssetFitResult fitted =
                fitPartAsset(input, partId, "rubble", "rubble", plan.ruin->rubbleAsset, PartAssetFit::Scatter, targets);
            for (BuildProblem& problem : fitted.problems) out.problems.push_back(std::move(problem));
            if (!fitted.usePlynthPart) {
                out.assets = std::move(fitted.placements);
                return out;
            }
        }

        const Floor& floor = *input.floor;
        BuildPart part;
        part.object = plain(floor.id) + "_ruin_Rubble";
        part.kind = "rubble";
        part.id = partId;
        part.bevel = false;
        for (std::size_t i = 0; i < ruin.heaps.size(); ++i) {
            const RubbleHeap& heap = ruin.heaps[i];
            const std::string slot = partSlot(*input.project, Surface::WallOutside, heap.material).slot;
            addHeap(heap, plan.ruin->seed, "ruin/" + floor.id + "/heap/" + std::to_string(i), slot, part);
        }
        out.parts.push_back(std::move(part));
        return out;
    }
};

const PartMakerRegistrar registrar(std::make_unique<RuinRubbleParts>());

}

}
