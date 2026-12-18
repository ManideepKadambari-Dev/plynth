#include "StepSupport.h"

namespace plynth {

namespace {

using namespace nativegeo;
using namespace nativesteps;

constexpr double kSameHeight = 1e-6;
constexpr double kFlatTolerance = 1e-4;

// True when the top points of a sloped step lie on one plane.
bool topIsFlat(const std::vector<Vec2>& outline, const std::vector<double>& heights)
{
    const double n = static_cast<double>(outline.size());
    double cx = 0, cy = 0, cz = 0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        cx += outline[i].x;
        cy += outline[i].y;
        cz += heights[i];
    }
    cx /= n;
    cy /= n;
    cz /= n;
    double sxx = 0, syy = 0, sxy = 0, sxz = 0, syz = 0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const double dx = outline[i].x - cx, dy = outline[i].y - cy, dz = heights[i] - cz;
        sxx += dx * dx;
        syy += dy * dy;
        sxy += dx * dy;
        sxz += dx * dz;
        syz += dy * dz;
    }
    const double det = sxx * syy - sxy * sxy;
    if (std::fabs(det) < 1e-18) return false;
    const double gx = (sxz * syy - syz * sxy) / det;
    const double gy = (syz * sxx - sxz * sxy) / det;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        if (std::fabs(cz + gx * (outline[i].x - cx) + gy * (outline[i].y - cy) - heights[i]) > kFlatTolerance) return false;
    }
    return true;
}

// Adds a face of points; its UVs are filled in afterwards.
void addProjected(MeshBuilder& builder, const std::vector<Vec3>& ring, const std::string& slot)
{
    if (ring.size() >= 3) builder.addFace(ring, {}, slot);
}

// One step as a closed solid. False with the reason in why when the step cannot be made.
bool addStep(MeshBuilder& builder, const StairStepBuild& step, const std::string& slot, std::string& why)
{
    std::vector<Vec2> outline = cleanRing(step.outline);
    if (outline.size() < 3) {
        why = "a step has a bad outline";
        return false;
    }
    const double area = ringArea(outline);
    if (std::fabs(area) < 1e-9) {
        why = "a step has no area";
        return false;
    }
    if (!step.slopedTop.empty()) {
        std::vector<double> heights = step.slopedTop;
        if (heights.size() != step.outline.size()) {
            why = "a ramp step has bad top heights";
            return false;
        }
        outline = step.outline;
        if (area < 0.0) {
            std::reverse(outline.begin(), outline.end());
            std::reverse(heights.begin(), heights.end());
        }
        for (const double h : heights) {
            if (h < step.bottom - kSameHeight) {
                why = "a ramp step dips below its bottom";
                return false;
            }
        }
        if (*std::max_element(heights.begin(), heights.end()) - step.bottom <= kSameHeight) {
            why = "a step has no height";
            return false;
        }
        if (!topIsFlat(outline, heights)) {
            why = "a ramp step has a top that is not flat";
            return false;
        }
        const std::size_t n = outline.size();
        std::vector<Vec3> high;
        for (std::size_t i = 0; i < n; ++i) high.push_back({outline[i].x, outline[i].y, heights[i]});
        addProjected(builder, high, slot);
        for (const auto& t : triangulate(outline, {})) {
            addProjected(builder, {{outline[static_cast<std::size_t>(t[0])].x, outline[static_cast<std::size_t>(t[0])].y, step.bottom},
                                   {outline[static_cast<std::size_t>(t[2])].x, outline[static_cast<std::size_t>(t[2])].y, step.bottom},
                                   {outline[static_cast<std::size_t>(t[1])].x, outline[static_cast<std::size_t>(t[1])].y, step.bottom}},
                         slot);
        }
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t j = (i + 1) % n;
            const bool lowI = heights[i] - step.bottom <= kSameHeight;
            const bool lowJ = heights[j] - step.bottom <= kSameHeight;
            std::vector<Vec3> face;
            face.push_back({outline[i].x, outline[i].y, step.bottom});
            face.push_back({outline[j].x, outline[j].y, step.bottom});
            if (!lowJ) face.push_back({outline[j].x, outline[j].y, heights[j]});
            if (!lowI) face.push_back({outline[i].x, outline[i].y, heights[i]});
            // Points that share a vertex (a top at the bottom) merge, as in the Blender build.
            std::vector<Vec3> ring;
            for (const Vec3& p : face) {
                if (ring.empty() || !(ring.back() == p)) ring.push_back(p);
            }
            if (ring.size() > 1 && ring.front() == ring.back()) ring.pop_back();
            if (ring.size() >= 3) addProjected(builder, ring, slot);
        }
        return true;
    }
    if (step.top <= step.bottom) {
        why = "a step has no height";
        return false;
    }
    builder.addPrism(outline, {}, step.bottom, step.top, slot);
    return true;
}

class StairsStep final : public NativeStep {
public:
    std::string_view id() const override { return "stairs"; }
    NativePhase phase() const override { return NativePhase::Build; }
    int order() const override { return 130; }

    // Builds every stair of every floor, one mesh for each. A stair built from a library asset is made by the items step.
    Status run(NativeBuildContext& context) const override
    {
        const BuildPlan& plan = *context.input->plan;
        for (const FloorBuild& floor : plan.floors) {
            const FloorMaterials* materials = materialsOf(plan, floor.id);
            for (std::size_t s = 0; s < floor.stairs.size(); ++s) {
                if (context.stop.stop_requested()) return fail(ErrorCode::Cancelled, "The build was cancelled.");
                const StairBuild& stair = floor.stairs[s];
                if (stair.asset) continue;
                const StairMaterialId* ids = materials && s < materials->stairs.size() ? &materials->stairs[s] : nullptr;
                const std::string slot = ids && !ids->slot.empty() ? ids->slot : std::string(kStairSlot);
                MeshBuilder builder;
                std::string why;
                bool ok = true;
                for (const StairStepBuild& step : stair.steps) {
                    if (!addStep(builder, step, slot, why)) {
                        ok = false;
                        break;
                    }
                }
                const std::string name = floor.id + "_" + stair.id + "_Stair";
                if (!ok) {
                    addProblem(context, "stair_failed", BuildSeverity::Error, "Stair " + stair.id + " could not be built: " + why,
                               floor.id, stair.id, "stairs");
                    continue;
                }
                NativeMesh mesh = builder.takeKeepingUvGaps(name);
                if (mesh.indices.empty()) continue;
                fillUvGaps(mesh, [](const Vec3& p, const Vec3& n) { return projectedUv(p, n); });
                context.objects.push_back(workObject(name, "stair", stair.id, floor.id, "shell", false, std::move(mesh)));
                ++context.counts.stairs;
            }
        }
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<StairsStep>());

}

}
