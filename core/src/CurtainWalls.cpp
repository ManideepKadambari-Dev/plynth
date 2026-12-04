#include "plynth/core/CurtainWalls.h"

#include "commands/CommandSupport.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace plynth {

namespace {

constexpr double kEps = 1e-9;

// Says whether a number is finite and from low to high, allowing for rounding.
bool inRange(double v, double low, double high)
{
    return std::isfinite(v) && v >= low - kEps && v <= high + kEps;
}

// A refusal with where made from path and a field name, or without one when path is empty.
Status refuse(const std::string& message, const std::string& path, const char* field)
{
    return fail(ErrorCode::InvalidValue, message, path.empty() ? std::string() : path + "/" + field);
}

// Whether a mullion centred at u would touch a break, with a mullion width of room on each side.
bool touchesBreak(double u, double width, const std::vector<CurtainBreak>& breaks)
{
    for (const CurtainBreak& b : breaks) {
        if (u > b.u0 - width - kEps && u < b.u1 + width + kEps) return true;
    }
    return false;
}

// The break whose span holds the clear span from a to b, or null.
const CurtainBreak* breakOfBay(double a, double b, const std::vector<CurtainBreak>& breaks)
{
    for (const CurtainBreak& br : breaks) {
        if (a > br.u0 - 1e-6 && b < br.u1 + 1e-6) return &br;
    }
    return nullptr;
}

}

// Checks the values of a curtain grid.
Status checkCurtainGrid(const CurtainGrid& grid, const std::string& path)
{
    if (!inRange(grid.mullionSpacing, kMinMullionSpacing, kMaxMullionSpacing)) {
        return refuse("The mullion spacing must be from 0.3 to 6 metres.", path, "mullion_spacing");
    }
    if (!std::isfinite(grid.transomSpacing)
        || (grid.transomSpacing != 0.0 && !inRange(grid.transomSpacing, kMinTransomSpacing, kMaxTransomSpacing))) {
        return refuse("The transom spacing must be 0 for none, or from 0.3 to 6 metres.", path, "transom_spacing");
    }
    if (!inRange(grid.mullionWidth, kMinMullionWidth, kMaxMullionWidth)) {
        return refuse("The mullion width must be from 0.01 to 0.5 metres.", path, "mullion_width");
    }
    if (!inRange(grid.mullionDepth, kMinMullionDepth, kMaxMullionDepth)) {
        return refuse("The mullion depth must be from 0.02 to 1 metre.", path, "mullion_depth");
    }
    if (grid.mullionWidth * 2.0 >= grid.mullionSpacing - kEps) {
        return refuse("The mullions must be narrower than half their spacing.", path, "mullion_width");
    }
    if (grid.transomSpacing != 0.0 && grid.mullionWidth * 2.0 >= grid.transomSpacing - kEps) {
        return refuse("The mullions must be narrower than half the transom spacing.", path, "mullion_width");
    }
    if (grid.frameMaterial && !detail::isMaterialName(*grid.frameMaterial)) {
        return refuse("The frame material \"" + *grid.frameMaterial + "\" is not a valid name.", path, "frame_material");
    }
    if (grid.glassMaterial && !detail::isMaterialName(*grid.glassMaterial)) {
        return refuse("The glass material \"" + *grid.glassMaterial + "\" is not a valid name.", path, "glass_material");
    }
    return {};
}

// The wall's own grid, or the defaults.
CurtainGrid curtainGridOf(const Wall& wall)
{
    return wall.curtain ? *wall.curtain : CurtainGrid{};
}

// Lays out the mullions, bars and cells of a curtain wall.
CurtainLayout curtainLayout(const CurtainGrid& grid, double length, double height, const std::vector<CurtainBreak>& breaks)
{
    CurtainLayout out;
    const double w = grid.mullionWidth;
    if (!(w > 0.0) || !(grid.mullionSpacing > 0.0) || !std::isfinite(length) || !std::isfinite(height)
        || length < 2.0 * w + 1e-6 || height < 2.0 * w + 1e-6) {
        return out;
    }
    const double first = w / 2.0;
    const double last = length - w / 2.0;

    std::vector<double> mullions{first, last};
    const int bays = std::max(1, static_cast<int>(std::lround((last - first) / grid.mullionSpacing)));
    for (int i = 1; i < bays; ++i) {
        const double u = first + (last - first) * i / bays;
        if (!touchesBreak(u, w, breaks)) mullions.push_back(u);
    }
    for (const CurtainBreak& b : breaks) {
        mullions.push_back(std::clamp(b.u0 - w / 2.0, first, last));
        mullions.push_back(std::clamp(b.u1 + w / 2.0, first, last));
    }
    std::sort(mullions.begin(), mullions.end());
    // Two mullions that would overlap become one: the earlier, unless the later is the end of the wall.
    std::vector<double> kept;
    for (double u : mullions) {
        if (!kept.empty() && u - kept.back() < w - 1e-9) {
            if (std::abs(u - last) < 1e-9) kept.back() = u;
            continue;
        }
        kept.push_back(u);
    }
    out.mullions = kept;

    const double low = w;           // the top of the sill
    const double high = height - w; // the bottom of the head
    std::vector<double> levels;     // transom centres of a bay without a break
    if (grid.transomSpacing > 0.0) {
        const int rows = std::max(1, static_cast<int>(std::lround(height / grid.transomSpacing)));
        for (int j = 1; j < rows; ++j) {
            const double v = height * j / rows;
            if (v - w / 2.0 > low + 1e-6 && v + w / 2.0 < high - 1e-6) levels.push_back(v);
        }
    }

    for (std::size_t i = 0; i + 1 < kept.size(); ++i) {
        const double a = kept[i] + w / 2.0;
        const double b = kept[i + 1] - w / 2.0;
        if (b - a < 1e-6) continue;
        std::vector<double> bars;                     // bar centres of the bay, from the sill up
        std::vector<std::pair<double, double>> skip;  // the opening, with its own bars: no glass there
        if (const CurtainBreak* br = breakOfBay(a, b, breaks)) {
            const bool under = br->v0 - w > low + 1e-6;
            const bool over = br->v1 + w < high - 1e-6;
            if (under) bars.push_back(br->v0 - w / 2.0);
            if (over) bars.push_back(br->v1 + w / 2.0);
            skip.emplace_back(under ? br->v0 - w : br->v0, over ? br->v1 + w : br->v1);
        } else {
            bars = levels;
        }
        for (double v : bars) out.transoms.push_back({a, b, v});
        const auto addCell = [&](double v0, double v1) {
            for (const auto& [s0, s1] : skip) {
                if (v0 >= s0 - 1e-6 && v1 <= s1 + 1e-6) return;
            }
            if (v1 - v0 > 1e-6) out.cells.push_back({a, b, v0, v1});
        };
        double from = low;
        for (double v : bars) {
            addCell(from, v - w / 2.0);
            from = v + w / 2.0;
        }
        addCell(from, high);
    }
    return out;
}

// The spans of the openings on a curtain wall.
std::vector<CurtainBreak> curtainBreaks(const Floor& floor, const Wall& wall)
{
    std::vector<CurtainBreak> out;
    for (const Opening& o : floor.openings) {
        if (o.wall != wall.id) continue;
        out.push_back({o.offset - o.width / 2.0, o.offset + o.width / 2.0, o.sill, o.sill + o.height});
    }
    return out;
}

}
