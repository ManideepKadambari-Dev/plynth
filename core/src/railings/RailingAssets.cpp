#include "plynth/core/RailingAssets.h"

#include "railings/RailingAssetUse.h"
#include "railings/RailingPlace.h"
#include "railings/RailingSupport.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <utility>

namespace plynth {

namespace railing {

namespace {

// Looks at one named asset: its size when it can be used, else the problem to report (once per code and asset).
std::optional<ItemSize> useAsset(const std::string& name, const char* what, const Floor& floor, const Railing& railing,
                                 const PartAssetLookup& lookup, std::set<std::string>& reported,
                                 std::vector<BuildProblem>& problems)
{
    const auto problem = [&](const char* code, BuildSeverity severity, const std::string& message) {
        if (!reported.insert(std::string(code) + "|" + name).second) return;
        BuildProblem p;
        p.code = code;
        p.severity = severity;
        p.message = message;
        p.floor = floor.id;
        p.object = railing.id;
        p.step = std::string(kCheckStep);
        problems.push_back(std::move(p));
    };
    const std::string who = "Railing " + railing.id + " uses the asset " + name + " for its " + what;
    const std::optional<PartAssetState> state = lookup(name);
    if (!state) {
        problem("missing_asset", BuildSeverity::Error, who + ", which is not in the library, so the style's own pieces are built.");
        return std::nullopt;
    }
    if (state->broken) {
        problem("asset_broken", BuildSeverity::Error,
                who + ", which is broken" + (state->problem.empty() ? std::string() : ": " + state->problem) +
                    ", so the style's own pieces are built.");
        return std::nullopt;
    }
    const std::optional<ItemSize>& size = state->size;
    if (!size || !(size->width > 0.0) || !(size->height > 0.0) || !std::isfinite(size->width) || !std::isfinite(size->height) ||
        !std::isfinite(size->depth)) {
        problem("asset_unmeasured", BuildSeverity::Warning,
                who + ", which has no size yet, so the style's own pieces are built. Refresh the asset to measure it.");
        return std::nullopt;
    }
    return size;
}

}

// Works out which assets of a railing are usable.
RailingAssetUse railingAssetUse(const Floor& floor, const Railing& railing, const PartAssetLookup& lookup)
{
    RailingAssetUse out;
    if (!lookup) return out;
    std::set<std::string> reported;
    if (railing.postAsset) out.postSize = useAsset(*railing.postAsset, "posts", floor, railing, lookup, reported, out.problems);
    if (railing.panelAsset) out.panelSize = useAsset(*railing.panelAsset, "panels", floor, railing, lookup, reported, out.problems);
    return out;
}

}

// The name used in the job for a role.
std::string_view railingAssetRoleName(RailingAssetRole role)
{
    return role == RailingAssetRole::Post ? "post" : "panel";
}

// The placements of one railing by the rules of the header.
std::vector<RailingAssetPlacement> railingAssetPlacements(const Plan& plan, const Floor& floor, const Railing& railing,
                                                          const std::vector<double>& levels,
                                                          const std::optional<ItemSize>& postSize,
                                                          const std::optional<ItemSize>& panelSize)
{
    std::vector<RailingAssetPlacement> out;
    const bool posts = postSize && railing.postAsset;
    const bool panels = panelSize && railing.panelAsset;
    if (!posts && !panels) return out;
    const std::vector<RailingRun> runs = railingRuns(plan, floor, railing, levels);
    const std::string prefix = floor.id + "_" + railing.id + "_";
    int postNumber = 0;
    int panelNumber = 0;
    const auto numbered = [](int n) {
        std::string text = std::to_string(n);
        return std::string(text.size() < 2 ? 2 - text.size() : 0, '0') + text;
    };
    for (std::size_t i = 0; i < runs.size(); ++i) {
        const RailingRun& run = runs[i];
        const double dx = run.end.x - run.start.x;
        const double dy = run.end.y - run.start.y;
        const double length = std::hypot(dx, dy);
        if (length < 1e-9) continue;
        const Vec3 along{dx / length, dy / length, 0.0};
        const double turn = std::atan2(along.y, along.x);
        const RailingRunInput input = railing::runInputOf(runs, i, railing.height);
        const auto at = [&](double u) { return Vec3{run.start.x + along.x * u, run.start.y + along.y * u, run.start.z}; };
        if (posts) {
            for (const double u : railing::postPositions(input)) {
                RailingAssetPlacement p;
                p.railing = railing.id;
                p.role = RailingAssetRole::Post;
                p.object = prefix + "Post_" + numbered(++postNumber);
                p.build.asset = *railing.postAsset;
                p.build.location = at(u);
                p.build.rotationZ = turn;
                p.build.scale = {1.0, 1.0, railing.height / postSize->height};
                out.push_back(std::move(p));
            }
        }
        if (panels) {
            const std::vector<double> ends = railing::bayEnds(input);
            for (std::size_t k = 0; k + 1 < ends.size(); ++k) {
                const double gap = ends[k + 1] - ends[k];
                const int count = std::max(1, static_cast<int>(std::lround(gap / panelSize->width)));
                const double each = gap / count;
                for (int c = 0; c < count; ++c) {
                    RailingAssetPlacement p;
                    p.railing = railing.id;
                    p.role = RailingAssetRole::Panel;
                    p.object = prefix + "Panel_" + numbered(++panelNumber);
                    p.build.asset = *railing.panelAsset;
                    p.build.location = at(ends[k] + each * (c + 0.5));
                    p.build.rotationZ = turn;
                    p.build.scale = {each / panelSize->width, 1.0, railing.height / panelSize->height};
                    out.push_back(std::move(p));
                }
            }
        }
    }
    return out;
}

}
