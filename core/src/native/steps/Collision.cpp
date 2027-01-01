#include "Hull.h"
#include "LibraryCollision.h"
#include "StepKit.h"

#include "plynth/core/Collision.h"

#include <map>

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
        nativecollision::StairSlopes slopes;
        for (std::size_t f = 0; f < plan.collision.size() && f < plan.floors.size(); ++f) {
            std::map<std::pair<std::string, Id>, std::size_t> seen;
            for (const CollisionShape& shape : plan.collision[f]) {
                if (nativekit::stopped(context)) {
                    return fail(ErrorCode::Cancelled, "The build was cancelled.");
                }
                const std::string kind(collisionTargetKindName(shape.kind));
                // A stair from the library is no object of the build but a placed asset, which gets the slope below.
                if (shape.kind == CollisionTargetKind::Stair && !shape.hulls.empty() &&
                    nativecollision::hasAssetStair(context.scene, plan.floors[f].id, shape.id)) {
                    slopes[{plan.floors[f].id, shape.id}] = shape.hulls.front();
                    continue;
                }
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
        context.counts.collision += nativecollision::setLibraryCollision(context.scene, slopes);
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
};

const NativeStepRegistrar kCollisionRegistrar(std::make_unique<CollisionStep>());

}

}
