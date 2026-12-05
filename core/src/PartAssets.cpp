#include "plynth/core/PartAssets.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <utility>

namespace plynth {

namespace {

// The most copies one box of a Run may take, so a tiny asset in a long box cannot flood the build.
constexpr double kMaxRunCopies = 10000.0;

struct HostRegistry {
    std::mutex mutex;
    std::vector<std::unique_ptr<PartAssetHost>> hosts;
};

// The one host registry, made on first use so registrars in any file can use it while the program starts.
HostRegistry& hostRegistry()
{
    static HostRegistry instance;
    return instance;
}

// Says whether an id is a lower case name: a letter, then letters, digits or "_".
bool isWellFormedHostId(std::string_view id)
{
    if (id.empty() || !(id[0] >= 'a' && id[0] <= 'z')) return false;
    for (const char c : id) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        if (!ok) return false;
    }
    return true;
}

// A number with two digits at least: 1 gives "01".
std::string twoDigits(std::size_t n)
{
    std::string text = std::to_string(n);
    return text.size() < 2 ? "0" + text : text;
}

// A number as people read it, at most three significant digits.
std::string plainNumber(double value)
{
    char text[32];
    std::snprintf(text, sizeof text, "%.3g", value);
    return text;
}

// A problem found before Blender starts, about one part.
BuildProblem partProblem(std::string code, BuildSeverity severity, std::string message, const PartInput& input,
                         const Id& part)
{
    BuildProblem p;
    p.code = std::move(code);
    p.severity = severity;
    p.message = std::move(message);
    p.floor = input.floor ? input.floor->id : Id();
    p.object = part;
    p.step = std::string(kCheckStep);
    return p;
}

// The scale of one copy on the asset's own x, y and z, and where its centre sits along the box's width from the
// box's centre.
struct Copy {
    Vec3 scale;
    double along = 0.0;
};

// The copies one box takes by a fit rule. A box or asset side that cannot be used gives a scale of 0.
std::vector<Copy> copiesFor(PartAssetFit fit, const ItemSize& a, const PartAssetTarget& t)
{
    const auto ratio = [](double box, double side) { return side > 0.0 ? box / side : 0.0; };
    std::vector<Copy> out;
    switch (fit) {
    case PartAssetFit::Box:
        out.push_back({{ratio(t.width, a.width), ratio(t.depth, a.depth), ratio(t.height, a.height)}, 0.0});
        break;
    case PartAssetFit::Post: {
        const double s = ratio(std::max(t.width, t.depth), std::max(a.width, a.depth));
        out.push_back({{s, s, ratio(t.height, a.height)}, 0.0});
        break;
    }
    case PartAssetFit::Run: {
        const double count = ratio(t.width, a.width);
        if (!std::isfinite(count) || count > kMaxRunCopies) {
            out.push_back({{0.0, 0.0, 0.0}, 0.0});
            break;
        }
        const long n = std::max(1L, std::lround(count));
        const double piece = t.width / static_cast<double>(n);
        for (long i = 0; i < n; ++i) {
            const double along = -t.width / 2.0 + piece * (static_cast<double>(i) + 0.5);
            out.push_back({{ratio(piece, a.width), ratio(t.depth, a.depth), ratio(t.height, a.height)}, along});
        }
        break;
    }
    case PartAssetFit::Panel:
        out.push_back({{ratio(t.width, a.width), 1.0, ratio(t.height, a.height)}, 0.0});
        break;
    case PartAssetFit::Scatter: {
        const double s = ratio(std::max({t.width, t.depth, t.height}), std::max({a.width, a.depth, a.height}));
        out.push_back({{s, s, s}, 0.0});
        break;
    }
    }
    return out;
}

// Says whether a scale is within the limits on every axis.
bool scaleFits(const Vec3& s)
{
    for (const double v : {s.x, s.y, s.z}) {
        if (!std::isfinite(v) || v < kMinPartAssetScale - 1e-9 || v > kMaxPartAssetScale + 1e-9) return false;
    }
    return true;
}

// How far a scale is from 1 on its worst axis: 0.1 is 10 percent.
double stretchOf(const Vec3& s)
{
    return std::max({std::fabs(s.x - 1.0), std::fabs(s.y - 1.0), std::fabs(s.z - 1.0)});
}

// Says whether a size has every side finite and above 0.
bool measured(const ItemSize& size)
{
    const auto good = [](double v) { return std::isfinite(v) && v > 0.0; };
    return good(size.width) && good(size.depth) && good(size.height);
}

}

// A role as it stands in an object name: "lift_door" becomes "LiftDoor".
std::string partAssetRoleWord(std::string_view role)
{
    std::string out;
    bool upper = true;
    for (const char c : role) {
        if (c == '_') {
            upper = true;
            continue;
        }
        out += upper && c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
        upper = false;
    }
    return out;
}

// Fits the asset into every box, or into none.
PartAssetFitResult fitPartAsset(const PartInput& input, const Id& part, std::string_view kind, std::string_view role,
                                const std::optional<PartAsset>& asset, PartAssetFit fit,
                                const std::vector<PartAssetTarget>& targets)
{
    PartAssetFitResult result;
    if (!asset || targets.empty() || !input.asset) return result;
    const std::string who = "The " + std::string(role) + " of " + part + " uses the asset " + asset->id;
    const std::optional<PartAssetState> state = input.asset(asset->id);
    if (!state) {
        result.problems.push_back(partProblem("missing_asset", BuildSeverity::Error,
                                              who + ", which is not in the library, so Plynth's own is built.", input,
                                              part));
        return result;
    }
    if (state->broken) {
        std::string message = who + ", which is broken";
        message += state->problem.empty() ? "." : ": " + state->problem;
        message += " Plynth's own is built.";
        result.problems.push_back(partProblem("asset_broken", BuildSeverity::Error, std::move(message), input, part));
        return result;
    }
    if (!state->size || !measured(*state->size)) {
        result.problems.push_back(partProblem("asset_unmeasured", BuildSeverity::Warning,
                                              who + ", which has no size yet, so Plynth's own is built. Refresh it "
                                                    "in the Assets window.",
                                              input, part));
        return result;
    }
    const ItemSize& size = *state->size;

    const std::string prefix =
        (input.floor ? input.floor->id : std::string("Site")) + "_" + part + "_" + partAssetRoleWord(role) + "_";
    std::vector<PartAssetPlacement> placements;
    double worst = 0.0;
    for (const PartAssetTarget& target : targets) {
        const double c = std::cos(target.rotationZ);
        const double s = std::sin(target.rotationZ);
        for (const Copy& copy : copiesFor(fit, size, target)) {
            if (!scaleFits(copy.scale)) {
                result.problems.push_back(partProblem(
                    "part_asset_cannot_fit", BuildSeverity::Warning,
                    who + ", which would have to be scaled by " + plainNumber(copy.scale.x) + " x " +
                        plainNumber(copy.scale.y) + " x " + plainNumber(copy.scale.z) + " to fit. An asset fits from " +
                        plainNumber(kMinPartAssetScale) + " to " + plainNumber(kMaxPartAssetScale) +
                        " times its size, so Plynth's own is built.",
                    input, part));
                return result;
            }
            worst = std::max(worst, stretchOf(copy.scale));
            PartAssetPlacement placement;
            placement.part = part;
            placement.kind = std::string(kind);
            placement.role = std::string(role);
            placement.object = prefix + twoDigits(placements.size() + 1);
            placement.build.asset = asset->id;
            placement.build.location = {target.base.x + c * copy.along, target.base.y + s * copy.along, target.base.z};
            placement.build.rotationZ = target.rotationZ;
            placement.rotationX = target.rotationX;
            placement.build.scale = copy.scale;
            for (const ItemMaterial& m : asset->materials) placement.materials.push_back({m.slot, m.material, {}});
            placement.hiddenParts = asset->hiddenParts;
            placements.push_back(std::move(placement));
        }
    }
    if (worst > kPartAssetStretchWarning + 1e-9) {
        result.problems.push_back(partProblem("part_asset_stretched", BuildSeverity::Warning,
                                              who + ", which is stretched by up to " +
                                                  std::to_string(std::lround(worst * 100.0)) + " percent to fit.",
                                              input, part));
    }
    result.usePlynthPart = false;
    result.placements = std::move(placements);
    return result;
}

// Adds a host unless its id is taken or badly formed.
bool registerPartAssetHost(std::unique_ptr<PartAssetHost> host)
{
    if (!host) return false;
    const std::string id(host->id());
    if (!isWellFormedHostId(id)) return false;
    HostRegistry& r = hostRegistry();
    std::lock_guard lock(r.mutex);
    for (const auto& existing : r.hosts) {
        if (existing->id() == id) return false;
    }
    r.hosts.push_back(std::move(host));
    return true;
}

// Adds the host to the registry when the program starts.
PartAssetHostRegistrar::PartAssetHostRegistrar(std::unique_ptr<PartAssetHost> host)
{
    registerPartAssetHost(std::move(host));
}

// Every host, sorted by id.
std::vector<const PartAssetHost*> allPartAssetHosts()
{
    HostRegistry& r = hostRegistry();
    std::lock_guard lock(r.mutex);
    std::vector<const PartAssetHost*> out;
    out.reserve(r.hosts.size());
    for (const auto& host : r.hosts) out.push_back(host.get());
    std::sort(out.begin(), out.end(), [](const PartAssetHost* a, const PartAssetHost* b) { return a->id() < b->id(); });
    return out;
}

// The first host, by id, that has a field for this part id. assetField only looks, so the plan is not changed.
const PartAssetHost* partAssetHostFor(const Plan& plan, std::string_view partId)
{
    if (partId.empty()) return nullptr;
    Plan& look = const_cast<Plan&>(plan);
    for (const PartAssetHost* host : allPartAssetHosts()) {
        for (const PartAssetRole& role : host->roles()) {
            if (host->assetField(look, partId, role.role)) return host;
        }
    }
    return nullptr;
}

// The field of one role of one part, from the first host that has it.
std::optional<PartAsset>* partAssetField(Plan& plan, std::string_view partId, std::string_view role)
{
    if (partId.empty()) return nullptr;
    for (const PartAssetHost* host : allPartAssetHosts()) {
        if (std::optional<PartAsset>* field = host->assetField(plan, partId, role)) return field;
    }
    return nullptr;
}

// The same, only to look at.
const std::optional<PartAsset>* partAssetField(const Plan& plan, std::string_view partId, std::string_view role)
{
    return partAssetField(const_cast<Plan&>(plan), partId, role);
}

// Every role with a field for this part.
std::vector<PartAssetRoleOf> partAssetRolesFor(const Plan& plan, std::string_view partId)
{
    std::vector<PartAssetRoleOf> out;
    if (partId.empty()) return out;
    Plan& look = const_cast<Plan&>(plan);
    for (const PartAssetHost* host : allPartAssetHosts()) {
        for (PartAssetRole& role : host->roles()) {
            if (host->assetField(look, partId, role.role)) out.push_back({host, std::move(role)});
        }
    }
    return out;
}

// The asset with its catalog size, or empty when it has not been measured.
std::optional<PartAsset> partAssetFor(const AssetInfo& info)
{
    if (!isMeasured(info.size)) return std::nullopt;
    PartAsset asset;
    asset.id = info.id;
    asset.size = {info.size.width, info.size.depth, info.size.height};
    return asset;
}

// The role with this name.
std::optional<PartAssetRole> findPartAssetRole(const PartAssetHost& host, std::string_view role)
{
    for (PartAssetRole& r : host.roles()) {
        if (r.role == role) return std::move(r);
    }
    return std::nullopt;
}

}
