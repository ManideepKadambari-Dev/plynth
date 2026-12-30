#include "Hull.h"
#include "StepKit.h"

#include "plynth/core/Collision.h"

#include <algorithm>
#include <map>
#include <oneapi/tbb/parallel_for.h>
#include <set>

namespace plynth {

namespace {

constexpr int kCollisionOrder = 500;
constexpr std::size_t kMaxHullPoints = 64;

// A hull with the corner points of a point set, no more than kMaxHullPoints of them.
std::vector<Vec3> reducedHull(const std::vector<Vec3>& points) {
    return nativekit::spreadPoints(nativekit::convexHullVertices(points), kMaxHullPoints);
}

class CollisionStep final : public NativeStep {
public:
    std::string_view id() const override { return "collision"; }
    NativePhase phase() const override { return NativePhase::Build; }
    int order() const override { return kCollisionOrder; }

    Status run(NativeBuildContext& context) const override {
        const BuildPlan& plan = *context.input->plan;
        for (std::size_t f = 0; f < plan.collision.size() && f < plan.floors.size(); ++f) {
            std::map<std::pair<std::string, Id>, std::size_t> seen;
            for (const CollisionShape& shape : plan.collision[f]) {
                if (nativekit::stopped(context)) {
                    return fail(ErrorCode::Cancelled, "The build was cancelled.");
                }
                const std::string kind(collisionTargetKindName(shape.kind));
                const std::size_t ordinal = seen[{kind, shape.id}]++;
                NativeWorkObject* target = find(context, kind, shape.id, ordinal, shape.index);
                if (target == nullptr) {
                    nativekit::report(context, "collision", "collision_failed", BuildSeverity::Warning,
                                      "The " + kind + " of " + shape.id + " was not built, so it has no collision.",
                                      plan.floors[f].id, shape.id);
                    continue;
                }
                target->collision.insert(target->collision.end(), shape.pieces.begin(), shape.pieces.end());
                for (const auto& hull : shape.hulls) {
                    std::vector<Vec3> reduced = reducedHull(hull);
                    if (reduced.size() >= 4) {
                        target->hulls.push_back(std::move(reduced));
                    }
                }
                context.counts.collision += static_cast<int>(shape.pieces.size() + shape.hulls.size());
            }
        }
        boxItems(context);
        return {};
    }

private:
    static NativeWorkObject* find(NativeBuildContext& context, const std::string& kind, const Id& id, std::size_t ordinal, int roofIndex) {
        if (kind == "roof") {
            for (NativeWorkObject& o : context.objects) {
                if (o.kind == kind && o.id == id && o.index == roofIndex) {
                    return &o;
                }
            }
        }
        std::size_t at = 0;
        NativeWorkObject* last = nullptr;
        for (NativeWorkObject& o : context.objects) {
            if (o.kind == kind && o.id == id) {
                last = &o;
                if (at == ordinal) {
                    return &o;
                }
                ++at;
            }
        }
        // A kind with one object serves every shape of it.
        return at == 1 ? last : nullptr;
    }

    // One tight box for each placed library item mesh and each building part (cladding, skirting, cornice, casing, sill,
    // overhang, band) that came without collision of its own. The box is the mesh bounds, which Unreal turns into simple
    // box collision; no hull is worked out. Doors, windows, their leaves and the far version keep none: a box would close
    // the opening or block the ground.
    static void boxItems(NativeBuildContext& context) {
        NativeScene& scene = context.scene;
        std::set<std::size_t> done;
        std::vector<std::size_t> boxed;
        // A mesh a door or window shows gets no box from another placement of the same asset either.
        for (const NativeInstance& instance : scene.instances) {
            if (instance.kind == "door" || instance.kind == "window") {
                done.insert(instance.mesh);
            }
        }
        for (const NativeInstance& instance : scene.instances) {
            const bool moving = instance.kind == "door" || instance.kind == "window" || instance.kind == "far";
            if (moving) {
                continue;
            }
            if (instance.mesh >= scene.meshes.size() || !done.insert(instance.mesh).second) {
                continue;
            }
            NativeMesh& mesh = scene.meshes[instance.mesh];
            if (mesh.collision != AssemblyCollision::None || mesh.positions.empty()) {
                continue;
            }
            mesh.collision = mesh.hulls.empty() ? AssemblyCollision::Box : AssemblyCollision::Convex;
            boxed.push_back(instance.mesh);
        }
        // The hash covers the collision kind, so each changed mesh is hashed again, all of them side by side.
        tbb::parallel_for(std::size_t(0), boxed.size(), [&](std::size_t i) { setMeshHash(scene.meshes[boxed[i]]); });
        context.counts.collision += static_cast<int>(boxed.size());
    }
};

const NativeStepRegistrar kCollisionRegistrar(std::make_unique<CollisionStep>());

}

}
