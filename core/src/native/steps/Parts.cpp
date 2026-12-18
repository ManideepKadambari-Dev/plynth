#include "StepSupport.h"
#include "Shells.h"

namespace plynth {

namespace {

using namespace nativegeo;
using namespace nativesteps;

constexpr double kMinArea = 1e-9;
constexpr double kMinHeight = 1e-6;
constexpr double kMinLength = 1e-6;
constexpr double kFlatLimit = 0.70710678118654752440;

// One face of a part before it is cut into triangles.
struct PartFaceData {
    std::vector<Vec3> ring;
    std::string slot;
    bool swept = false;
    std::vector<Vec2> ownUv; // the sweep's own UVs, one per point
};

// Adds the faces of a prism: top and bottom as triangles in slot, sides as quads in the side slot.
bool expandPrism(const PartPrism& prism, std::vector<PartFaceData>& out, std::string& why)
{
    std::vector<Vec2> outline = cleanRing(prism.outline);
    std::vector<std::vector<Vec2>> holes;
    if (outline.size() < 3) {
        why = "an outline has fewer than three points";
        return false;
    }
    for (const auto& hole : prism.holes) {
        std::vector<Vec2> clean = cleanRing(hole);
        if (clean.size() < 3) {
            why = "an outline has fewer than three points";
            return false;
        }
        holes.push_back(std::move(clean));
    }
    if (!std::isfinite(prism.bottom) || !std::isfinite(prism.top) || prism.top - prism.bottom < kMinHeight) {
        why = "a prism has no height";
        return false;
    }
    if (std::fabs(ringArea(outline)) < kMinArea) {
        why = "a prism has no area";
        return false;
    }
    if (ringArea(outline) < 0.0) std::reverse(outline.begin(), outline.end());
    for (auto& hole : holes) {
        if (ringArea(hole) > 0.0) std::reverse(hole.begin(), hole.end());
    }
    const std::string& cap = prism.slot;
    const std::string& side = prism.sideSlot.empty() ? prism.slot : prism.sideSlot;
    std::vector<Vec2> flat = outline;
    for (const auto& hole : holes) flat.insert(flat.end(), hole.begin(), hole.end());
    for (const auto& t : triangulate(outline, holes)) {
        const auto at = [&](int k, double z) {
            const Vec2 p = flat[static_cast<std::size_t>(k)];
            return Vec3{p.x, p.y, z};
        };
        out.push_back({{at(t[0], prism.top), at(t[1], prism.top), at(t[2], prism.top)}, cap, false, {}});
        out.push_back({{at(t[0], prism.bottom), at(t[2], prism.bottom), at(t[1], prism.bottom)}, cap, false, {}});
    }
    const auto sides = [&](const std::vector<Vec2>& ring) {
        for (std::size_t i = 0; i < ring.size(); ++i) {
            const Vec2 a = ring[i];
            const Vec2 b = ring[(i + 1) % ring.size()];
            out.push_back({{{a.x, a.y, prism.bottom}, {b.x, b.y, prism.bottom}, {b.x, b.y, prism.top}, {a.x, a.y, prism.top}}, side, false, {}});
        }
    };
    sides(outline);
    for (const auto& hole : holes) sides(hole);
    return true;
}

// Adds the triangles of a planar face with holes.
bool expandFace(const PartFace& face, std::vector<PartFaceData>& out, std::string& why)
{
    for (const Vec3& p : face.outline) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
            why = "a point is not 3 finite numbers";
            return false;
        }
    }
    const std::vector<Vec3> outline = cleanRing(face.outline);
    if (outline.size() < 3) {
        why = "an outline has fewer than three points";
        return false;
    }
    std::vector<std::vector<Vec3>> holes;
    for (const auto& hole : face.holes) {
        std::vector<Vec3> clean = cleanRing(hole);
        if (clean.size() < 3) {
            why = "an outline has fewer than three points";
            return false;
        }
        holes.push_back(std::move(clean));
    }
    const Vec3 normal = normalized(newellNormal(outline));
    if (length(normal) < 0.5 || length(newellNormal(outline)) < kMinArea) {
        why = "a face has no area";
        return false;
    }
    std::vector<Vec3> points = outline;
    for (const auto& hole : holes) points.insert(points.end(), hole.begin(), hole.end());
    for (const auto& t : triangulate(outline, holes, normal)) {
        out.push_back({{points[static_cast<std::size_t>(t[0])], points[static_cast<std::size_t>(t[1])], points[static_cast<std::size_t>(t[2])]},
                       face.slot, false, {}});
    }
    return true;
}

// The level unit direction the along UVs run in.
Vec3 alongDirection(const BuildPart& part)
{
    double bestLength = 0.0;
    Vec3 best{};
    bool found = false;
    const auto consider = [&](Vec3 v) {
        const double len = length(v);
        if (len > kMinLength && len > bestLength) {
            bestLength = len;
            best = v;
            found = true;
        }
    };
    for (const PartPrism& prism : part.prisms) {
        for (std::size_t i = 0; i < prism.outline.size(); ++i) {
            const Vec2 p = prism.outline[i];
            const Vec2 q = prism.outline[(i + 1) % prism.outline.size()];
            consider({q.x - p.x, q.y - p.y, 0.0});
        }
    }
    if (!found) {
        for (const PartSweep& sweep : part.sweeps) {
            if (sweep.sweep.sections.empty()) continue;
            const auto centre = [](const std::vector<Vec3>& ring) {
                Vec3 sum;
                for (const Vec3& p : ring) sum = add(sum, p);
                return ring.empty() ? sum : scale(sum, 1.0 / static_cast<double>(ring.size()));
            };
            const Vec3 first = centre(sweep.sweep.sections.front());
            const Vec3 last = centre(sweep.sweep.sections.back());
            consider({last.x - first.x, last.y - first.y, 0.0});
        }
    }
    if (!found) {
        for (const PartFace& face : part.faces) {
            for (std::size_t i = 0; i < face.outline.size(); ++i) {
                const Vec3 p = face.outline[i];
                const Vec3 q = face.outline[(i + 1) % face.outline.size()];
                consider({q.x - p.x, q.y - p.y, 0.0});
            }
        }
    }
    return found ? normalized(best) : Vec3{1.0, 0.0, 0.0};
}

// The along UV of a point of a face: flat faces run u along the direction and v across it, the others along their level edge.
Vec2 alongUv(Vec3 p, Vec3 n, Vec3 direction)
{
    const Vec3 across{-direction.y, direction.x, 0.0};
    if (std::fabs(n.z) >= kFlatLimit) return {dot(p, direction), dot(p, across)};
    Vec3 tangent{-n.y, n.x, 0.0};
    tangent = length(tangent) > kMinLength ? normalized(tangent) : direction;
    if (std::fabs(dot(tangent, direction)) >= std::fabs(dot(tangent, across))) {
        if (dot(tangent, direction) < 0.0) tangent = scale(tangent, -1.0);
    } else if (dot(tangent, across) < 0.0) {
        tangent = scale(tangent, -1.0);
    }
    Vec3 up = sub(Vec3{0, 0, 1}, scale(n, n.z));
    up = length(up) > kMinLength ? normalized(up) : Vec3{0, 0, 1};
    return {dot(p, tangent), dot(p, up)};
}

// The UV of a point of a face in the grain mode: u along the face's longest edge, v across it in the face's plane.
Vec2 grainUv(Vec3 p, const std::vector<Vec3>& ring, Vec3 n)
{
    double best = 0.0;
    Vec3 direction{};
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Vec3 d = sub(ring[(i + 1) % ring.size()], ring[i]);
        if (length(d) > best) {
            best = length(d);
            direction = d;
        }
    }
    if (best <= kMinLength) return projectedUv(p, n);
    direction = normalized(direction);
    const Vec3 across = cross(n, direction);
    return {dot(p, direction), dot(p, across)};
}

// Makes the mesh of one part. False when nothing could be built. Pieces that fail go into skipped.
bool makePart(const BuildPart& part, NativeMesh& mesh, std::vector<std::string>& skipped)
{
    std::vector<PartFaceData> faces;
    const auto piece = [&](const char* kind, std::size_t number, auto&& expand) {
        std::string why;
        const std::size_t before = faces.size();
        if (!expand(why)) {
            faces.resize(before);
            skipped.push_back(std::string(kind) + " " + std::to_string(number) + ": " + why);
        }
    };
    for (std::size_t i = 0; i < part.prisms.size(); ++i) piece("prism", i, [&](std::string& why) { return expandPrism(part.prisms[i], faces, why); });
    for (std::size_t i = 0; i < part.faces.size(); ++i) piece("face", i, [&](std::string& why) { return expandFace(part.faces[i], faces, why); });
    for (std::size_t i = 0; i < part.sweeps.size(); ++i) {
        piece("sweep", i, [&](std::string& why) {
            std::vector<SweepFace> swept;
            if (!sweepFaces(part.sweeps[i].sweep, swept)) {
                why = "a sweep is not usable";
                return false;
            }
            for (SweepFace& f : swept) faces.push_back({std::move(f.ring), part.sweeps[i].slot, true, std::move(f.uvs)});
            return true;
        });
    }
    if (faces.empty()) return false;

    MeshBuilder builder;
    for (const PartPrism& p : part.prisms) {
        builder.addTriangles({}, p.slot);
        builder.addTriangles({}, p.sideSlot.empty() ? p.slot : p.sideSlot);
    }
    for (const PartFace& f : part.faces) builder.addTriangles({}, f.slot);
    for (const PartSweep& s : part.sweeps) builder.addTriangles({}, s.slot);

    const Vec3 direction = part.uv == PartUv::Along ? alongDirection(part) : Vec3{1, 0, 0};
    for (const PartFaceData& face : faces) {
        const Vec3 n = normalized(newellNormal(face.ring));
        const auto uvOf = [&](std::size_t corner) -> Vec2 {
            const Vec3 p = face.ring[corner];
            if (part.uv == PartUv::Grain) return grainUv(p, face.ring, n);
            if (face.swept) return face.ownUv[corner];
            if (part.uv == PartUv::Along) return alongUv(p, n, direction);
            return projectedUv(p, n);
        };
        std::vector<std::array<int, 3>> triangles;
        if (face.ring.size() == 3) {
            triangles = {{0, 1, 2}};
        } else if (face.ring.size() == 4) {
            triangles = {{0, 1, 2}, {0, 2, 3}};
        } else {
            triangles = triangulate(face.ring, {});
        }
        std::vector<Vec3> points;
        std::vector<Vec2> uvs;
        for (const auto& t : triangles) {
            for (const int k : t) {
                points.push_back(face.ring[static_cast<std::size_t>(k)]);
                uvs.push_back(uvOf(static_cast<std::size_t>(k)));
            }
        }
        builder.addTrianglesUv(points, uvs, face.slot);
    }
    mesh = builder.take(part.object);
    return !mesh.indices.empty();
}

bool isInterior(const std::string& kind)
{
    return kind == "ceiling_fixture" || kind == "false_ceiling" || kind == "light_fixture";
}

// Builds one part and records it.
void buildPart(NativeBuildContext& context, const BuildPart& part, const Id& floor)
{
    if (part.shell) {
        ShellMesh shell;
        std::string why;
        if (!buildShellMesh(part, shell, why)) {
            addProblem(context, "part_failed", BuildSeverity::Warning, "The " + part.kind + " " + part.object + " could not be built: " + why,
                       floor, part.id, "parts");
            return;
        }
        for (const auto& [code, message] : shell.warnings) addProblem(context, code, BuildSeverity::Warning, message, floor, part.id, "parts");
        NativeWorkObject object = workObject(part.object, part.kind, part.id, floor, "shell", false, std::move(shell.mesh));
        object.bevel = false;
        object.hulls = std::move(shell.hulls);
        context.objects.push_back(std::move(object));
        return;
    }
    NativeMesh mesh;
    std::vector<std::string> skipped;
    const bool ok = makePart(part, mesh, skipped);
    if (!ok) {
        addProblem(context, "part_failed", BuildSeverity::Warning,
                   "The " + part.kind + " " + part.object + " could not be built: " + (skipped.empty() ? std::string("it has no faces") : skipped.front()),
                   floor, part.id, "parts");
        return;
    }
    if (!skipped.empty()) {
        std::string list;
        for (std::size_t i = 0; i < skipped.size() && i < 3; ++i) list += (i ? "; " : "") + skipped[i];
        addProblem(context, "part_piece_skipped", BuildSeverity::Warning,
                   "The " + part.kind + " " + part.object + " was built without " + std::to_string(skipped.size()) +
                       " of its pieces that could not be built (" + list + ").",
                   floor, part.id, "parts");
    }
    NativeWorkObject object = workObject(part.object, part.kind, part.id, floor, "shell", isInterior(part.kind), std::move(mesh));
    object.bevel = part.bevel;
    object.bevelWidth = part.bevelWidth;
    object.uv = part.uv;
    object.collision = part.collision;
    object.hulls = part.hulls;
    context.objects.push_back(std::move(object));
}

// Builds the skirting, cornices, casings and sills of a floor and the railings and guards of its stairs. Each is one
// object skinned from its sweeps, as the Blender build makes them.
void buildFinish(NativeBuildContext& context, const FloorFinish& finish)
{
    const auto make = [&](const std::string& object, const std::string& kind, const Id& id, const Id& floor, const std::string& slot,
                          const std::vector<Sweep>& sweeps) {
        BuildPart part;
        part.object = object;
        part.kind = kind;
        part.id = id;
        part.bevel = false;
        for (const Sweep& sweep : sweeps) part.sweeps.push_back({sweep, slot});
        if (part.sweeps.empty()) return;
        buildPart(context, part, floor);
    };
    for (const TrimBuild& trim : finish.trim) {
        make(trimObjectName(finish.floor, trim.kind), "trim", finish.floor, finish.floor, finish.trimSlot, trim.sweeps);
    }
    for (const StairRailing& railing : finish.railings) {
        make(railingObjectName(railing), railing.kind, railing.stair, railing.floor, finish.railingSlot, railing.sweeps);
    }
}

class PartsStep final : public NativeStep {
public:
    std::string_view id() const override { return "parts"; }
    NativePhase phase() const override { return NativePhase::Build; }
    int order() const override { return 150; }

    // Builds every part of every floor and the site parts, one mesh for each.
    Status run(NativeBuildContext& context) const override
    {
        const BuildPlan& plan = *context.input->plan;
        for (std::size_t f = 0; f < plan.floors.size() && f < plan.floorParts.size(); ++f) {
            for (const BuildPart& part : plan.floorParts[f]) {
                if (context.stop.stop_requested()) return fail(ErrorCode::Cancelled, "The build was cancelled.");
                buildPart(context, part, plan.floors[f].id);
            }
        }
        for (const FloorFinish& finish : plan.finish) {
            if (context.stop.stop_requested()) return fail(ErrorCode::Cancelled, "The build was cancelled.");
            buildFinish(context, finish);
        }
        for (const BuildPart& part : plan.siteParts) {
            if (context.stop.stop_requested()) return fail(ErrorCode::Cancelled, "The build was cancelled.");
            buildPart(context, part, Id());
        }
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<PartsStep>());

}

}
