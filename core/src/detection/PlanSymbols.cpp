#include "plynth/core/detection/PlanSymbols.h"

#include "SymbolDetect.h"

#include "plynth/core/Geometry.h"
#include "plynth/core/Railings.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <mutex>
#include <set>
#include <utility>

namespace plynth {

namespace {

// The registry: symbols by id, guarded because registration and lookup may meet on different threads.
struct Registry {
    std::mutex mutex;
    std::map<std::string, std::unique_ptr<Symbol>, std::less<>> symbols;
};

// The one registry, made on first use so registrars in any file can use it while the program starts.
Registry& registry()
{
    static Registry instance;
    return instance;
}

// Says whether a name is lower case: a letter, then letters, digits or "_".
bool isWellFormedName(std::string_view name)
{
    if (name.empty() || !(name[0] >= 'a' && name[0] <= 'z')) return false;
    for (char c : name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        if (!ok) return false;
    }
    return true;
}

bool finite(double v)
{
    return std::isfinite(v);
}

bool finite(Vec2 p)
{
    return std::isfinite(p.x) && std::isfinite(p.y);
}

// How far a position is from a polyline.
double distanceToLine(Vec2 p, const std::vector<PlanXY>& line, bool closed)
{
    double best = 1e18;
    const std::size_t n = line.size();
    for (std::size_t i = 0; i + 1 < n + (closed ? 1 : 0); ++i) {
        const PlanXY& a = line[i];
        const PlanXY& b = line[(i + 1) % n];
        best = std::min(best, projectOntoSegment(p, {a.x, a.y}, {b.x, b.y}).distance);
    }
    return best;
}

constexpr double kExistingItemRadius = 0.25;
constexpr double kExistingRailingRadius = 0.15;
constexpr double kExistingStairRadius = 0.5;

}

bool registerSymbol(std::unique_ptr<Symbol> symbol)
{
    if (!symbol) return false;
    const std::string id(symbol->id());
    if (!isWellFormedName(id) || !isWellFormedName(symbol->kind())) return false;
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    return r.symbols.emplace(id, std::move(symbol)).second;
}

SymbolRegistrar::SymbolRegistrar(std::unique_ptr<Symbol> symbol)
{
    registerSymbol(std::move(symbol));
}

// Looks a symbol up by id.
const Symbol* findSymbol(std::string_view id)
{
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    const auto it = r.symbols.find(id);
    return it == r.symbols.end() ? nullptr : it->second.get();
}

// Lists the symbols in id order.
std::vector<const Symbol*> allSymbols()
{
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    std::vector<const Symbol*> out;
    out.reserve(r.symbols.size());
    for (const auto& entry : r.symbols) out.push_back(entry.second.get());
    return out;
}

// Lists the kinds of the registered symbols.
std::vector<std::string> symbolKinds()
{
    std::set<std::string> kinds;
    for (const Symbol* s : allSymbols()) kinds.emplace(s->kind());
    return {kinds.begin(), kinds.end()};
}

Status checkSymbolParams(const SymbolParams& p)
{
    if (!finite(p.sensitivity) || !finite(p.minWallThickness) || !finite(p.minScore) || !finite(p.railingHeight)) {
        return fail(ErrorCode::InvalidValue, "Every detection setting must be a number.");
    }
    if (p.sensitivity < 0.0 || p.sensitivity > 1.0) {
        return fail(ErrorCode::InvalidValue, "The sensitivity must be from 0 to 1.");
    }
    if (p.minScore < 0.0 || p.minScore > 1.0) {
        return fail(ErrorCode::InvalidValue, "The minimum score must be from 0 to 1.");
    }
    if (!(p.minWallThickness > 0.0)) {
        return fail(ErrorCode::InvalidValue, "The thinnest wall must be above zero.");
    }
    if (p.railingHeight < kMinDrawnRailingHeight || p.railingHeight > kMaxDrawnRailingHeight) {
        return fail(ErrorCode::InvalidValue, "The railing height must be from 0.3 to 3 metres.");
    }
    for (const auto& ring : p.roomRings) {
        for (const Vec2& v : ring) {
            if (!finite(v)) return fail(ErrorCode::InvalidValue, "A room outline has a point that is not a number.");
        }
    }
    return {};
}

Status checkSymbolProposals(const SymbolProposals& proposals)
{
    for (std::size_t i = 0; i < proposals.furniture.size(); ++i) {
        const ProposedFurniture& f = proposals.furniture[i];
        if (!finite(f.centre) || !finite(f.rotation) || !finite(f.score) || !(f.width > 0.0) || !(f.depth > 0.0) ||
            !finite(f.width) || !finite(f.depth) || !(f.height >= 0.0) || !finite(f.height)) {
            return fail(ErrorCode::InvalidValue, "Furniture proposal " + std::to_string(i) + " has a size or position that is not valid.");
        }
        if (f.kind.empty()) {
            return fail(ErrorCode::InvalidValue, "Furniture proposal " + std::to_string(i) + " has no kind.");
        }
    }
    for (std::size_t i = 0; i < proposals.railings.size(); ++i) {
        const ProposedRailing& r = proposals.railings[i];
        if (r.points.size() < 2) {
            return fail(ErrorCode::InvalidValue, "Railing proposal " + std::to_string(i) + " has fewer than two points.");
        }
        for (const Vec2& p : r.points) {
            if (!finite(p)) return fail(ErrorCode::InvalidValue, "Railing proposal " + std::to_string(i) + " has a point that is not a number.");
        }
        if (!finite(r.height) || !(r.height > 0.0)) {
            return fail(ErrorCode::InvalidValue, "Railing proposal " + std::to_string(i) + " has no height.");
        }
    }
    for (std::size_t i = 0; i < proposals.stairs.size(); ++i) {
        const ProposedStair& s = proposals.stairs[i];
        if (!finite(s.start) || !finite(s.rotation) || !(s.width > 0.0) || !finite(s.width)) {
            return fail(ErrorCode::InvalidValue, "Stair proposal " + std::to_string(i) + " has a size or position that is not valid.");
        }
    }
    return {};
}

SymbolProposals symbolsOnPlan(const Floor& floor, SymbolProposals detected)
{
    const double ppm = detected.pixelsPerMetre;
    if (floor.imageOffset == ImageOffset{} || !(ppm > 0.0)) return detected;
    const auto move = [&](Vec2& p) { p = imageToPlan(floor, ppm, {p.x * ppm, p.y * ppm}); };
    for (ProposedFurniture& f : detected.furniture) move(f.centre);
    for (ProposedRailing& r : detected.railings) {
        for (Vec2& p : r.points) move(p);
    }
    for (ProposedStair& s : detected.stairs) move(s.start);
    return detected;
}

void markExistingSymbols(const Floor& floor, SymbolProposals& proposals)
{
    for (ProposedFurniture& f : proposals.furniture) {
        f.state = ProposalState::New;
        for (const Item& item : floor.items) {
            if (distance(f.centre, {item.x, item.y}) <= kExistingItemRadius) {
                f.state = ProposalState::Existing;
                break;
            }
        }
    }
    for (ProposedRailing& r : proposals.railings) {
        r.state = ProposalState::New;
        std::vector<Vec2> samples;
        const std::size_t n = r.points.size();
        for (std::size_t i = 0; i + 1 < n + (r.closed ? 1 : 0); ++i) {
            const Vec2 a = r.points[i];
            const Vec2 b = r.points[(i + 1) % n];
            const double length = distance(a, b);
            const int steps = std::max(1, static_cast<int>(std::ceil(length / 0.1)));
            for (int k = 0; k <= steps; ++k) {
                const double t = static_cast<double>(k) / steps;
                samples.push_back({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t});
            }
        }
        for (const Railing& existing : floor.railings) {
            if (existing.points.size() < 2) continue;
            const bool all = std::all_of(samples.begin(), samples.end(), [&](Vec2 s) {
                return distanceToLine(s, existing.points, existing.closed) <= kExistingRailingRadius;
            });
            if (all && !samples.empty()) {
                r.state = ProposalState::Existing;
                break;
            }
        }
    }
    for (ProposedStair& s : proposals.stairs) {
        s.state = ProposalState::New;
        for (const Stair& existing : floor.stairs) {
            if (distance(s.start, {existing.x, existing.y}) <= kExistingStairRadius) {
                s.state = ProposalState::Existing;
                break;
            }
        }
    }
}

SymbolCounts countSymbols(const SymbolProposals& proposals)
{
    SymbolCounts c;
    c.furniture = proposals.furniture.size();
    for (const ProposedFurniture& f : proposals.furniture) {
        if (f.state == ProposalState::New) ++c.newFurniture;
        if (f.kind == kFootprintKind) ++c.footprints;
        if (f.state == ProposalState::New && f.accepted && !f.asset.empty()) ++c.furnitureWithAsset;
    }
    c.railings = proposals.railings.size();
    for (const ProposedRailing& r : proposals.railings) {
        if (r.state == ProposalState::New) ++c.newRailings;
    }
    c.stairs = proposals.stairs.size();
    for (const ProposedStair& s : proposals.stairs) {
        if (s.state == ProposalState::New) ++c.newStairs;
    }
    return c;
}

SymbolProposals detectSymbols(const GrayImage& image, double pixelsPerMetre, const SymbolParams& params,
                              std::stop_token stop)
{
    SymbolProposals out;
    out.params = params;
    out.pixelsPerMetre = pixelsPerMetre;
    out.imageWidth = image.width;
    out.imageHeight = image.height;
    if (const Status s = checkSymbolParams(params); !s.ok()) {
        out.status = s;
        return out;
    }
    if (!finite(pixelsPerMetre) || !(pixelsPerMetre > 0.0)) {
        out.status = fail(ErrorCode::InvalidValue, "The scale must be a number above zero.");
        return out;
    }
    if (image.width <= 0 || image.height <= 0 ||
        image.pixels.size() != static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height)) {
        out.status = fail(ErrorCode::ImageError, "The plan image is empty.");
        return out;
    }
    const auto start = std::chrono::steady_clock::now();
    SymbolFindings found = findSymbols(image, pixelsPerMetre, params, stop);
    if (stop.stop_requested()) {
        out.cancelled = true;
        return out;
    }
    out.furniture = std::move(found.furniture);
    out.railings = std::move(found.railings);
    out.stairs = std::move(found.stairs);
    out.elapsedMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    return out;
}

}
