#include "plynth/core/native/NativeBuild.h"

#include "NativeGeometry.h"

#include <algorithm>
#include <chrono>
#include <mutex>

namespace plynth {

namespace {

struct StepRegistry {
    std::mutex mutex;
    std::vector<std::unique_ptr<NativeStep>> steps;
};

// The one step registry, made on first use so registrars in any file can use it while the program starts.
StepRegistry& registry()
{
    static StepRegistry instance;
    return instance;
}

// Says whether an id is a lower case name: a letter, then letters, digits or "_".
bool wellFormed(std::string_view id)
{
    if (id.empty() || id.size() > 64 || !(id[0] >= 'a' && id[0] <= 'z')) return false;
    return std::all_of(id.begin(), id.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

// A rough count of the bytes the build holds, for the peak.
long long heldBytes(const NativeBuildContext& context)
{
    const auto meshBytes = [](const NativeMesh& m) {
        long long total = static_cast<long long>(m.positions.size() * sizeof(Float3) + m.normals.size() * sizeof(Float3) +
                                                 m.tangents.size() * sizeof(Float4) + m.indices.size() * sizeof(std::uint32_t) +
                                                 (m.colours.size() + m.weathering.size()) * sizeof(Float4));
        for (const auto& set : m.uvs) total += static_cast<long long>(set.size() * sizeof(Float2));
        for (const NativeLod& lod : m.lods) total += static_cast<long long>(lod.indices.size() * sizeof(std::uint32_t));
        return total;
    };
    long long total = 0;
    for (const NativeWorkObject& object : context.objects) total += meshBytes(object.mesh);
    for (const NativeMesh& mesh : context.scene.meshes) total += meshBytes(mesh);
    return total;
}

long long since(std::chrono::steady_clock::time_point start)
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
}

}

// Adds a step.
bool registerNativeStep(std::unique_ptr<NativeStep> step)
{
    if (!step || !wellFormed(step->id())) return false;
    StepRegistry& r = registry();
    std::lock_guard lock(r.mutex);
    for (const auto& existing : r.steps) {
        if (existing->id() == step->id()) return false;
    }
    r.steps.push_back(std::move(step));
    return true;
}

// Adds the step to the registry when the program starts.
NativeStepRegistrar::NativeStepRegistrar(std::unique_ptr<NativeStep> step)
{
    registerNativeStep(std::move(step));
}

// The steps of a phase in order.
std::vector<const NativeStep*> nativeSteps(NativePhase phase)
{
    StepRegistry& r = registry();
    std::lock_guard lock(r.mutex);
    std::vector<const NativeStep*> out;
    for (const auto& step : r.steps) {
        if (step->phase() == phase) out.push_back(step.get());
    }
    std::sort(out.begin(), out.end(), [](const NativeStep* a, const NativeStep* b) {
        if (a->order() != b->order()) return a->order() < b->order();
        return a->id() < b->id();
    });
    return out;
}

// Runs every Build phase step in order, timing each.
NativeBuildOutcome buildNativeScene(const NativeBuildInput& input, std::stop_token stop)
{
    NativeBuildOutcome outcome;
    NativeBuildContext context;
    context.input = &input;
    context.stop = stop;
    const std::vector<const NativeStep*> steps = nativeSteps(NativePhase::Build);
    int index = 0;
    for (const NativeStep* step : steps) {
        ++index;
        if (stop.stop_requested()) {
            outcome.status = fail(ErrorCode::Cancelled, "The build was cancelled.");
            break;
        }
        if (input.onStep) input.onStep(step->id(), index, static_cast<int>(steps.size()));
        const auto started = std::chrono::steady_clock::now();
        const std::size_t problemsBefore = context.problems.size();
        Status status = step->run(context);
        outcome.steps.push_back({std::string(step->id()), since(started)});
        for (std::size_t i = problemsBefore; i < context.problems.size(); ++i) {
            if (context.problems[i].step.empty()) context.problems[i].step = std::string(step->id());
        }
        outcome.objects = std::max<long long>(outcome.objects, static_cast<long long>(context.objects.size()));
        outcome.peakBytes = std::max(outcome.peakBytes, heldBytes(context));
        if (!status.ok()) {
            outcome.status = std::move(status);
            break;
        }
    }
    outcome.scene = std::move(context.scene);
    outcome.problems = std::move(context.problems);
    outcome.counts = context.counts;
    outcome.triangles = sceneTriangles(outcome.scene);
    return outcome;
}

}
