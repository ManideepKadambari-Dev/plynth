#include "plynth/core/SlatScreens.h"

#include "commands/CommandSupport.h"

#include <algorithm>
#include <cmath>

namespace plynth {

namespace {

// Says whether a number is finite and from low to high, allowing for rounding.
bool inRange(double v, double low, double high)
{
    return std::isfinite(v) && v >= low - 1e-9 && v <= high + 1e-9;
}

}

// Checks the values of a screen.
Status checkSlatScreenValues(const SlatScreen& s, const std::string& path)
{
    const auto bad = [&](const std::string& message, const char* field) {
        return fail(ErrorCode::InvalidValue, message, path.empty() ? std::string() : path + "/" + field);
    };
    if (s.start && !std::isfinite(*s.start)) return bad("The slat screen start must be a finite number.", "start");
    if (s.end && !std::isfinite(*s.end)) return bad("The slat screen end must be a finite number.", "end");
    if (s.start && *s.start < -1e-9) return bad("The slat screen start must be zero or more.", "start");
    if (s.start && s.end && !(*s.start < *s.end)) return bad("The slat screen start must be before its end.", "start");
    if (!inRange(s.offset, 0.0, kMaxSlatOffset)) return bad("The slat screen offset must be from 0 to 2 metres.", "offset");
    if (!inRange(s.bottom, 0.0, 20.0)) return bad("The slat screen bottom must be from 0 to 20 metres.", "bottom");
    if (s.top && !inRange(*s.top, 0.0, 20.0)) return bad("The slat screen top must be from 0 to 20 metres.", "top");
    if (s.top && !(*s.top > s.bottom + 0.05)) return bad("The slat screen top must be at least 0.05 metres above its bottom.", "top");
    if (!inRange(s.slatWidth, 0.01, 0.5)) return bad("The slat width must be from 0.01 to 0.5 metres.", "slat_width");
    if (!inRange(s.slatDepth, 0.01, 0.5)) return bad("The slat depth must be from 0.01 to 0.5 metres.", "slat_depth");
    if (!inRange(s.gap, 0.005, 1.0)) return bad("The gap between slats must be from 0.005 to 1 metre.", "gap");
    if (s.direction != "vertical" && s.direction != "horizontal") {
        return bad("The slat direction must be \"vertical\" or \"horizontal\".", "direction");
    }
    if (s.material && !detail::isMaterialName(*s.material)) {
        return bad("The material \"" + *s.material + "\" is not a valid name.", "material");
    }
    return {};
}

// Checks the values of a screen with no path.
Status checkSlatScreen(const SlatScreen& screen)
{
    return checkSlatScreenValues(screen, "");
}

// Works out where each slat stands.
SlatLayout layoutSlats(const SlatScreen& s, double wallLength, double wallHeight)
{
    SlatLayout out;
    const double wantedFrom = s.start.value_or(0.0);
    const double wantedTo = s.end.value_or(wallLength);
    const double wantedTop = s.top.value_or(wallHeight);
    out.from = std::max(0.0, wantedFrom);
    out.to = std::min(wallLength, wantedTo);
    out.bottom = s.bottom;
    out.top = std::min(wantedTop, wallHeight);
    out.cut = wantedFrom < -1e-6 || wantedTo > wallLength + 1e-6 || wantedTop > wallHeight + 1e-6;
    if (out.to - out.from <= 1e-6 || out.top - out.bottom <= 1e-6) {
        out.cut = true;
        return out;
    }
    const bool vertical = s.direction != "horizontal";
    const double low = vertical ? out.from : out.bottom;
    const double room = vertical ? out.to - out.from : out.top - out.bottom;
    const double pitch = s.slatWidth + s.gap;
    const int count = static_cast<int>(std::floor((room + s.gap) / pitch + 1e-9));
    if (count < 1) {
        out.cut = true;
        return out;
    }
    if (count > kMaxSlats) {
        out.tooMany = true;
        return out;
    }
    const double used = count * s.slatWidth + (count - 1) * s.gap;
    const double margin = (room - used) / 2.0;
    for (int i = 0; i < count; ++i) {
        const double at = low + margin + i * pitch;
        out.slats.push_back({at, at + s.slatWidth});
    }
    return out;
}

}
