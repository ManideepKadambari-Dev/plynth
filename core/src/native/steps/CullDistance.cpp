#include "ExportState.h"

#include "plynth/core/BudgetChoices.h"
#include "plynth/core/native/NativeBuild.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace plynth {

namespace {

// The largest side in metres of the objects of one placement, measured along the axes of its first object, so a turned
// prop is as large as an upright one.
double largestSide(const NativeScene& scene, const std::vector<std::size_t>& objects)
{
    const NativeMatrix& first = scene.instances[objects.front()].transform;
    std::array<std::array<double, 3>, 3> axes{};
    for (std::size_t a = 0; a < 3; ++a) {
        const double x = first[a * 4], y = first[a * 4 + 1], z = first[a * 4 + 2];
        const double size = std::sqrt(x * x + y * y + z * z);
        if (size > 0.0) axes[a] = {x / size, y / size, z / size};
    }
    std::array<double, 3> low;
    std::array<double, 3> high;
    low.fill(std::numeric_limits<double>::max());
    high.fill(std::numeric_limits<double>::lowest());
    for (const std::size_t i : objects) {
        const NativeMesh& mesh = scene.meshes[scene.instances[i].mesh];
        const NativeMatrix& m = scene.instances[i].transform;
        for (int corner = 0; corner < 8; ++corner) {
            const double px = (corner & 1) ? mesh.boundsMax.x : mesh.boundsMin.x;
            const double py = (corner & 2) ? mesh.boundsMax.y : mesh.boundsMin.y;
            const double pz = (corner & 4) ? mesh.boundsMax.z : mesh.boundsMin.z;
            const std::array<double, 3> w{m[0] * px + m[4] * py + m[8] * pz + m[12], m[1] * px + m[5] * py + m[9] * pz + m[13],
                                          m[2] * px + m[6] * py + m[10] * pz + m[14]};
            for (std::size_t a = 0; a < 3; ++a) {
                const double along = w[0] * axes[a][0] + w[1] * axes[a][1] + w[2] * axes[a][2];
                low[a] = std::min(low[a], along);
                high[a] = std::max(high[a], along);
            }
        }
    }
    return std::max({high[0] - low[0], high[1] - low[1], high[2] - low[2]});
}

// Gives every prop a distance beyond which an engine stops drawing it, by its size class, when the project's cull budget
// is on (issue 258). An item made of several objects is one prop and has one size. A prop larger than every class, or in
// a class that is never culled, gets none.
class CullDistanceStep final : public NativeStep {
public:
    std::string_view id() const override { return "cull_distance"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return 110; }

    Status run(NativeBuildContext& context) const override
    {
        nativeexport::State* state = nativeexport::g_state;
        if (!state || !context.input || !context.input->project) return {};
        const CullBudget& budget = context.input->project->settings.budget.cull;
        if (!budget.enabled) return {};
        NativeScene& scene = context.scene;
        std::map<std::pair<std::string, std::string>, std::vector<std::size_t>> placements;
        for (std::size_t i = 0; i < scene.instances.size(); ++i) {
            const NativeInstance& instance = scene.instances[i];
            if (instance.mesh >= scene.meshes.size() || (instance.kind != "item" && instance.kind != "dressing")) continue;
            // The objects of an item share its id. Set dressing scatters many copies under one id, so each stands alone.
            const bool shared = instance.kind == "item" && !instance.id.empty();
            placements[{shared ? instance.id : std::string(), shared ? std::string() : std::to_string(i)}].push_back(i);
        }
        for (const auto& [key, objects] : placements) {
            const std::optional<double> distance = cullDistanceFor(budget, largestSide(scene, objects));
            if (!distance) continue;
            for (const std::size_t i : objects) scene.instances[i].maxDistance = *distance;
            ++state->facts.culledProps;
        }
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<CullDistanceStep>());

}

}
