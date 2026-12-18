#include "FillKit.h"

#include <plynth/core/ProjectFiles.h>

#include <cmath>
#include <tuple>

namespace plynth {

namespace {

constexpr int kFillsOrder = 160;
constexpr double kFrameProud = 0.005;
constexpr double kFrameDepth = 0.07;
constexpr double kCutDistance = 1e-6;
constexpr double kMaxSegmentAngle = 0.130899693899574718;

using nativefill::FillInput;

// ----- fills on a curved wall -----

struct Bender {
    Vec2 origin;
    double radius = 0.0;
    Vec2 centre;
    Vec2 tangent;
    Vec2 right;
    double at = 0.0;
    double start = 0.0;
    double turn = 1.0;
    double outward = 1.0;

    Vec2 operator()(double x, double y) const {
        const double px = x - centre.x;
        const double py = y - centre.y;
        const double u = px * tangent.x + py * tangent.y;
        const double w = px * right.x + py * right.y;
        const double angle = start + turn * u / radius;
        const double reach = at + outward * w;
        return {origin.x + reach * std::cos(angle), origin.y + reach * std::sin(angle)};
    }
};

std::optional<Bender> benderOf(const OpeningBuild& o) {
    if (!o.curve || !(o.curve->radius > 0.0)) {
        return std::nullopt;
    }
    Bender b;
    b.origin = o.curve->centre;
    b.radius = o.curve->radius;
    b.centre = o.centre;
    b.tangent = o.tangent;
    b.right = o.right;
    const double dx = o.centre.x - b.origin.x;
    const double dy = o.centre.y - b.origin.y;
    b.at = std::hypot(dx, dy);
    if (b.at <= 0.0) {
        return std::nullopt;
    }
    b.start = std::atan2(dy, dx);
    b.turn = dx * o.tangent.y - dy * o.tangent.x > 0.0 ? 1.0 : -1.0;
    b.outward = o.right.x * dx + o.right.y * dy > 0.0 ? 1.0 : -1.0;
    return b;
}

// Cuts every triangle of a soup across the plane through point with the given level normal.
void slice(nativekit::Soup& soup, Vec2 origin, Vec2 normal) {
    for (nativekit::Soup::Run& run : soup.runs()) {
        std::vector<Vec3> out;
        out.reserve(run.points.size());
        for (std::size_t k = 0; k + 2 < run.points.size(); k += 3) {
            const Vec3 p[3] = {run.points[k], run.points[k + 1], run.points[k + 2]};
            double d[3];
            double lo = 1e300;
            double hi = -1e300;
            for (int c = 0; c < 3; ++c) {
                d[c] = (p[c].x - origin.x) * normal.x + (p[c].y - origin.y) * normal.y;
                lo = std::min(lo, d[c]);
                hi = std::max(hi, d[c]);
            }
            if (lo >= -kCutDistance || hi <= kCutDistance) {
                out.insert(out.end(), {p[0], p[1], p[2]});
                continue;
            }
            std::vector<Vec3> front;
            std::vector<Vec3> back;
            for (int c = 0; c < 3; ++c) {
                const int n = (c + 1) % 3;
                if (d[c] >= 0.0) {
                    front.push_back(p[c]);
                }
                if (d[c] <= 0.0) {
                    back.push_back(p[c]);
                }
                if ((d[c] > 0.0 && d[n] < 0.0) || (d[c] < 0.0 && d[n] > 0.0)) {
                    const bool inOrder = std::tie(p[c].x, p[c].y, p[c].z) < std::tie(p[n].x, p[n].y, p[n].z);
                    const int lowIndex = inOrder ? c : n;
                    const int highIndex = inOrder ? n : c;
                    const double t = d[lowIndex] / (d[lowIndex] - d[highIndex]);
                    const Vec3 m = p[lowIndex] + (p[highIndex] - p[lowIndex]) * t;
                    front.push_back(m);
                    back.push_back(m);
                }
            }
            for (const auto* poly : {&front, &back}) {
                for (std::size_t i = 1; i + 1 < poly->size(); ++i) {
                    out.insert(out.end(), {(*poly)[0], (*poly)[i], (*poly)[i + 1]});
                }
            }
        }
        run.points = std::move(out);
    }
}

// Cuts a fill across at the places the wall's hole has its corners and bends it onto the wall's circle.
void bendSoup(nativekit::Soup& soup, const OpeningBuild& o) {
    const auto bend = benderOf(o);
    if (!bend || soup.empty()) {
        return;
    }
    double low = 1e300;
    double high = -1e300;
    for (const auto& run : soup.runs()) {
        for (const Vec3& p : run.points) {
            const double u = (p.x - o.centre.x) * o.tangent.x + (p.y - o.centre.y) * o.tangent.y;
            low = std::min(low, u);
            high = std::max(high, u);
        }
    }
    if (o.width > 0.0 && high > low) {
        const int count = arcSegmentCount(bend->radius, o.width / bend->radius);
        const double step = o.width / count;
        const long first = static_cast<long>(std::floor((low + o.width / 2.0) / step)) - 1;
        const long last = static_cast<long>(std::ceil((high + o.width / 2.0) / step)) + 1;
        for (long k = first; k <= last; ++k) {
            const double u = -o.width / 2.0 + static_cast<double>(k) * step;
            if (low + kCutDistance < u && u < high - kCutDistance) {
                slice(soup, {o.centre.x + o.tangent.x * u, o.centre.y + o.tangent.y * u}, o.tangent);
            }
        }
    }
    for (auto& run : soup.runs()) {
        for (Vec3& p : run.points) {
            const Vec2 q = (*bend)(p.x, p.y);
            p.x = q.x;
            p.y = q.y;
        }
    }
}

// ----- the step -----

double frameDepthOf(const OpeningBuild& o) {
    const std::string key = o.fill ? *o.fill : (o.type == OpeningType::Door ? "door" : o.type == OpeningType::Window ? "window" : "plain");
    if (key == "door") {
        return o.thickness + 2.0 * kFrameProud;
    }
    if (key == "sliding_door" || key == "garage_door" || key == "roller_shutter" || key == "bifold_door" ||
        key == "double_door") {
        const double wanted = key == "roller_shutter" ? 0.14 : 0.12;
        return std::min(wanted, o.thickness + 0.01);
    }
    if (key == "glass_wall") {
        return 0.09;
    }
    if (key == "shop_front") {
        return 0.1;
    }
    return kFrameDepth;
}

class FillsStep final : public NativeStep {
public:
    std::string_view id() const override { return "fills"; }
    NativePhase phase() const override { return NativePhase::Build; }
    int order() const override { return kFillsOrder; }

    Status run(NativeBuildContext& context) const override {
        if (!context.input->settings.fillOpenings) {
            return {};
        }
        const BuildPlan& plan = *context.input->plan;
        for (std::size_t f = 0; f < plan.floors.size(); ++f) {
            const FloorBuild& floor = plan.floors[f];
            for (const OpeningBuild& opening : floor.openings) {
                if (nativekit::stopped(context)) {
                    return fail(ErrorCode::Cancelled, "The build was cancelled.");
                }
                if (opening.ruined) {
                    continue;
                }
                fillOne(context, plan, f, opening);
            }
        }
        return {};
    }

private:
    static const OpeningMaterialIds* materialsOf(const BuildPlan& plan, std::size_t f, const Id& opening) {
        if (f < plan.floorMaterials.size()) {
            for (const OpeningMaterialIds& m : plan.floorMaterials[f].openings) {
                if (m.opening == opening) {
                    return &m;
                }
            }
        }
        return nullptr;
    }

    static const OpeningAssetPlacement* assetOf(const BuildPlan& plan, std::size_t f, const Id& opening) {
        if (f < plan.finish.size()) {
            for (const OpeningAssetPlacement& a : plan.finish[f].openingAssets) {
                if (a.opening == opening) {
                    return &a;
                }
            }
        }
        return nullptr;
    }

    static OpeningBuild atDepth(const OpeningBuild& o) {
        OpeningBuild moved = o;
        if (o.depth != 0.0) {
            moved.centre = {o.centre.x + o.right.x * o.depth, o.centre.y + o.right.y * o.depth};
        }
        return moved;
    }

    // The point a leaf turns on: the bottom of the hinge side of the inner outline, on the wall's curve for a curved wall.
    static Vec3 hingePoint(const FillInput& in, const OpeningBuild& o) {
        double u = o.innerOutline.front().x;
        double v = o.innerOutline.front().y;
        for (const Vec2& p : o.innerOutline) {
            u = o.hinge == HingeEnd::Start ? std::min(u, p.x) : std::max(u, p.x);
            v = std::min(v, p.y);
        }
        Vec3 point = in.place(u, v, 0.0);
        if (const auto bend = benderOf(o)) {
            const Vec2 q = (*bend)(point.x, point.y);
            point.x = q.x;
            point.y = q.y;
        }
        return point;
    }

    // The angle a leaf opens by: positive when its free edge turns counter clockwise seen from above.
    static double openingAngle(const OpeningBuild& o, double angle) {
        const double free = o.hinge == HingeEnd::Start ? 1.0 : -1.0;
        const double toward = o.swing == WallSide::Right ? 1.0 : -1.0;
        const double turn = (free * o.tangent.x) * (toward * o.right.y) - (free * o.tangent.y) * (toward * o.right.x);
        return turn > 0.0 ? angle : -angle;
    }

    static void finishObject(NativeBuildContext& context, const FloorBuild& floor, const OpeningBuild& moved,
                             FillInput& in, const std::string& suffix, const std::string& kind) {
        const bool leaf = !in.moving.empty() && !in.soup.empty() && !moved.innerOutline.empty();
        if (!leaf && !in.moving.empty()) {
            for (const auto& run : in.moving.runs()) {
                for (std::size_t i = 0; i + 2 < run.points.size(); i += 3) {
                    in.soup.triangle(run.points[i], run.points[i + 1], run.points[i + 2], run.slot);
                }
            }
            in.moving = {};
        }
        bendSoup(in.soup, moved);
        NativeWorkObject object;
        object.object = floor.id + "_" + moved.id + "_" + suffix;
        object.kind = kind;
        object.id = moved.id;
        object.floor = floor.id;
        object.group = "openings";
        object.interior = false;
        object.bevel = true;
        object.uv = PartUv::World;
        object.mesh = in.soup.take(object.object);
        context.objects.push_back(std::move(object));
        if (!leaf) {
            return;
        }
        bendSoup(in.moving, moved);
        NativeWorkObject piece;
        piece.object = floor.id + "_" + moved.id + "_" + (kind == "door" ? "Leaf" : "Sash");
        piece.kind = kind;
        piece.id = moved.id;
        piece.floor = floor.id;
        piece.group = "openings";
        piece.interior = false;
        piece.bevel = true;
        piece.uv = PartUv::World;
        piece.hinge = hingePoint(in, moved);
        piece.openAngle = openingAngle(moved, in.openAngle);
        piece.mesh = in.moving.take(piece.object);
        context.objects.push_back(std::move(piece));
    }

    void fillOne(NativeBuildContext& context, const BuildPlan& plan, std::size_t f, const OpeningBuild& opening) const {
        const FloorBuild& floor = plan.floors[f];
        const OpeningAssetPlacement* asset = assetOf(plan, f, opening.id);
        const bool frameOnly = asset != nullptr;
        if (frameOnly && !opening.plynthFrame) {
            return;
        }
        const nativefill::FillBuild* entry = nullptr;
        if (!frameOnly) {
            if (opening.fill) {
                entry = nativefill::findFill(*opening.fill);
            }
            if (entry == nullptr) {
                entry = nativefill::fillForType(opening.type);
            }
            if (entry == nullptr) {
                return;
            }
        }
        if (opening.innerOutline.empty()) {
            nativekit::report(context, "fills", "fill_failed", BuildSeverity::Warning,
                              "The opening is too small for a frame.", floor.id, opening.id);
            return;
        }
        const OpeningBuild moved = atDepth(opening);
        const OpeningMaterialIds* mats = materialsOf(plan, f, opening.id);
        FillInput in;
        in.plan = &plan;
        in.floor = &floor;
        in.opening = &moved;
        in.projectFolder = pathToUtf8(context.input->projectFolder);
        if (mats != nullptr) {
            in.slots = {mats->frameSlot, mats->doorSlot, mats->glassSlot, mats->handleSlot};
        }
        in.place.cx = moved.centre.x;
        in.place.cy = moved.centre.y;
        in.place.tx = moved.tangent.x;
        in.place.ty = moved.tangent.y;
        in.place.rx = moved.right.x;
        in.place.ry = moved.right.y;
        in.place.z0 = floor.elevation + moved.sill;
        in.place.sill = moved.sill;
        in.place.shear = moved.shear;
        if (f < plan.partAssets.size()) {
            in.partAssets = &plan.partAssets[f];
        }
        if (frameOnly) {
            auto band = nativefill::frameBand(moved.outline, moved.innerOutline);
            const double half = frameDepthOf(moved) / 2.0;
            nativefill::addPrism(in, band.first, band.second, -half, half, in.slots.frame);
            in.suffix = "Frame";
            in.kind = moved.type == OpeningType::Door ? "door" : "window";
            finishObject(context, floor, moved, in, in.suffix, in.kind);
            return;
        }
        const bool made = (*entry)(in);
        for (const auto& [code, message] : in.warnings) {
            nativekit::report(context, "fills", code, BuildSeverity::Warning, message, floor.id, opening.id);
        }
        if (made && !in.soup.empty()) {
            const std::string suffix = in.suffix;
            const std::string kind = in.kind;
            finishObject(context, floor, moved, in, suffix, kind);
            ++context.counts.fills;
        }
        if (opening.cornerStart || opening.cornerEnd) {
            FillInput corner;
            corner.plan = &plan;
            corner.floor = &floor;
            corner.opening = &moved;
            corner.slots = in.slots;
            corner.place = in.place;
            corner.partAssets = in.partAssets;
            if (const nativefill::FillBuild* build = nativefill::findFill("corner")) {
                if ((*build)(corner) && !corner.soup.empty()) {
                    const std::string suffix = corner.suffix;
                    const std::string kind = corner.kind;
                    finishObject(context, floor, moved, corner, suffix, kind);
                }
            }
        }
    }
};

const NativeStepRegistrar kFillsRegistrar(std::make_unique<FillsStep>());

}

}
