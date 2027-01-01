#include "StepSupport.h"

#include "../NativeWeld.h"

namespace plynth {

namespace {

using namespace nativegeo;
using namespace nativesteps;

constexpr double kOnLine = 1e-4;

// An outside wall face of a floor: a wall edge no room looks at.
struct OuterLine {
    Vec2 a;
    Vec2 b;
    std::string slot;
    double u = 0.0;
};

std::vector<OuterLine> outerLines(const FloorBuild& floor, const FloorMaterials* materials)
{
    std::vector<OuterLine> lines;
    for (const WallSolid& solid : floor.wallSolids) {
        std::vector<const WallRing*> rings{&solid.outline};
        for (const WallRing& hole : solid.holes) rings.push_back(&hole);
        for (const WallRing* ring : rings) {
            const std::size_t n = std::min(ring->points.size(), ring->edges.size());
            for (std::size_t i = 0; i < n; ++i) {
                const WallEdge& edge = ring->edges[i];
                if (!edge.room.empty() || !edge.side) continue;
                const Vec2 a = ring->points[i];
                const Vec2 b = ring->points[(i + 1) % ring->points.size()];
                if (std::hypot(b.x - a.x, b.y - a.y) <= kOnLine) continue;
                lines.push_back({a, b, edgeSlotOf(edge, materials), edge.u});
            }
        }
    }
    return lines;
}

// The outside wall face a plan point lies on, or null.
const OuterLine* lineAt(const std::vector<OuterLine>& lines, Vec2 point)
{
    for (const OuterLine& line : lines) {
        const Vec2 along{line.b.x - line.a.x, line.b.y - line.a.y};
        const double lengthSquared = along.x * along.x + along.y * along.y;
        const double len = std::sqrt(lengthSquared);
        const double t = ((point.x - line.a.x) * along.x + (point.y - line.a.y) * along.y) / lengthSquared;
        const double cross = along.x * (point.y - line.a.y) - along.y * (point.x - line.a.x);
        if (-kOnLine <= t * len && t * len <= len + kOnLine && std::fabs(cross) / len < kOnLine) return &line;
    }
    return nullptr;
}

// The slot of a roof face that lies flat on an outside wall face, or empty for an edge that stands clear of the walls.
std::string flushWallSlot(const std::vector<OuterLine>& lines, const RoofFace& face, Vec3 normal)
{
    if (face.part != RoofPart::Edge || std::fabs(normal.z) > kOnLine || lines.empty()) return {};
    std::vector<Vec2> plan;
    Vec2 middle;
    for (const Vec3& p : face.outline) {
        plan.push_back({p.x, p.y});
        middle.x += p.x;
        middle.y += p.y;
    }
    middle.x /= static_cast<double>(plan.size());
    middle.y /= static_cast<double>(plan.size());
    plan.push_back(middle);
    const OuterLine* first = lineAt(lines, plan.front());
    const std::string slot = first ? first->slot : std::string();
    for (const Vec2& p : plan) {
        const OuterLine* line = lineAt(lines, p);
        if ((line ? line->slot : std::string()) != slot) return {};
    }
    return slot;
}

std::string roofSlot(const RoofMaterialIds* ids, const std::string& type, RoofPart part)
{
    if (ids) {
        const std::string* slot = &ids->coveringSlot;
        switch (part) {
        case RoofPart::Covering: slot = &ids->coveringSlot; break;
        case RoofPart::Underside: slot = &ids->undersideSlot; break;
        case RoofPart::Edge: slot = &ids->edgeSlot; break;
        case RoofPart::Gable: slot = &ids->gableSlot; break;
        case RoofPart::Parapet: slot = &ids->parapetSlot; break;
        case RoofPart::Glazing: slot = &ids->glazingSlot; break;
        }
        if (!slot->empty()) return *slot;
    }
    switch (part) {
    case RoofPart::Covering: return std::string(type == "flat" ? kFlatRoofSlot : kRoofSlot);
    case RoofPart::Underside: return std::string(kSoffitSlot);
    case RoofPart::Edge: return std::string(kFasciaSlot);
    case RoofPart::Gable:
    case RoofPart::Parapet: return std::string(kExteriorWallSlot);
    case RoofPart::Glazing: return std::string(kGlassSlot);
    }
    return std::string(kRoofSlot);
}

// Builds the object of one roof section. False when no face could be made.
bool makeRoof(NativeBuildContext& context, const FloorBuild& floor, const RoofBuild& roof, const RoofMaterialIds* ids,
              const std::vector<OuterLine>& lines)
{
    const Id owner = roof.section.empty() ? floor.id : roof.section;
    if (roof.faces.empty()) {
        addProblem(context, "roof_failed", BuildSeverity::Error,
                   "Roof section " + std::to_string(roof.index) + " of " + floor.id + " could not be built: the section has no faces",
                   floor.id, owner, "roofs");
        return false;
    }
    MeshBuilder builder;
    int skipped = 0;
    std::string skippedWhy;
    for (std::size_t f = 0; f < roof.faces.size(); ++f) {
        const RoofFace& face = roof.faces[f];
        const std::vector<Vec3> outline = cleanRing(face.outline, 1e-6);
        const Vec3 raw = newellNormal(outline);
        if (outline.size() < 3 || length(raw) < 1e-12) {
            ++skipped;
            if (skippedWhy.empty()) skippedWhy = "face " + std::to_string(f) + ": a face has no area";
            continue;
        }
        const Vec3 normal = normalized(raw);
        std::vector<std::vector<Vec3>> holes;
        for (const auto& hole : face.holes) {
            std::vector<Vec3> clean = cleanRing(hole, 1e-6);
            if (clean.size() >= 3) holes.push_back(std::move(clean));
        }
        const std::string flush = flushWallSlot(lines, face, normal);
        const std::string slot = flush.empty() ? roofSlot(ids, roof.type, face.part) : flush;
        if (face.part == RoofPart::Covering) {
            const Vec3 level{-normal.y, normal.x, 0.0};
            if (length(level) < 1e-9) {
                addFaceWithUvs(builder, outline, holes, slot, normal, [](const Vec3& p, const Vec3&) { return Vec2{p.x, p.y}; });
            } else {
                const Vec3 l = normalized(level);
                const Vec3 slope = cross(normal, l);
                addFaceWithUvs(builder, outline, holes, slot, normal,
                               [&](const Vec3& p, const Vec3&) { return Vec2{dot(p, l), dot(p, slope)}; });
            }
            continue;
        }
        const OuterLine* wall = nullptr;
        if (!flush.empty()) {
            Vec2 middle;
            for (const Vec3& p : outline) {
                middle.x += p.x;
                middle.y += p.y;
            }
            middle.x /= static_cast<double>(outline.size());
            middle.y /= static_cast<double>(outline.size());
            wall = lineAt(lines, middle);
        }
        if (wall) {
            const double len = std::hypot(wall->b.x - wall->a.x, wall->b.y - wall->a.y);
            const Vec2 along{(wall->b.x - wall->a.x) / len, (wall->b.y - wall->a.y) / len};
            addFaceWithUvs(builder, outline, holes, slot, normal, [&](const Vec3& p, const Vec3&) {
                return Vec2{wall->u + (p.x - wall->a.x) * along.x + (p.y - wall->a.y) * along.y, p.z};
            });
        } else {
            addFaceWithUvs(builder, outline, holes, slot, normal, [](const Vec3& p, const Vec3& n) { return projectedUv(p, n); });
        }
    }
    NativeMesh mesh = builder.take("");
    const std::string name = floor.id + "_Roof_" + (roof.index < 10 ? "0" : "") + std::to_string(roof.index);
    if (mesh.indices.empty()) {
        addProblem(context, "roof_failed", BuildSeverity::Error,
                   "Roof section " + std::to_string(roof.index) + " of " + floor.id + " could not be built: no face of the section can be built" +
                       (skippedWhy.empty() ? std::string() : " (" + skippedWhy + ")"),
                   floor.id, owner, "roofs");
        return false;
    }
    if (skipped > 0) {
        addProblem(context, "roof_face_skipped", BuildSeverity::Warning,
                   "Roof section " + std::to_string(roof.index) + " of " + floor.id + " was built without " + std::to_string(skipped) +
                       " faces that could not be built (" + skippedWhy + ").",
                   floor.id, owner, "roofs");
    }
    nativeweld::healTJunctions(mesh);
    mesh.name = name;
    context.objects.push_back(workObject(name, "roof", floor.id, floor.id, "shell", false, std::move(mesh)));
    context.objects.back().index = roof.index;
    ++context.counts.roofs;
    return true;
}

class RoofsStep final : public NativeStep {
public:
    std::string_view id() const override { return "roofs"; }
    NativePhase phase() const override { return NativePhase::Build; }
    int order() const override { return 140; }

    // Makes one mesh for every roof section of every floor.
    Status run(NativeBuildContext& context) const override
    {
        const BuildPlan& plan = *context.input->plan;
        for (const FloorBuild& floor : plan.floors) {
            if (floor.roofs.empty()) continue;
            const FloorMaterials* materials = materialsOf(plan, floor.id);
            const std::vector<OuterLine> lines = outerLines(floor, materials);
            for (std::size_t r = 0; r < floor.roofs.size(); ++r) {
                if (context.stop.stop_requested()) return fail(ErrorCode::Cancelled, "The build was cancelled.");
                const RoofMaterialIds* ids = materials && r < materials->roofs.size() ? &materials->roofs[r] : nullptr;
                makeRoof(context, floor, floor.roofs[r], ids, lines);
            }
        }
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<RoofsStep>());

}

}
