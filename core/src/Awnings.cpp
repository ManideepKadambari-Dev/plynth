#include "plynth/core/Awnings.h"

#include "commands/CommandSupport.h"

#include <algorithm>
#include <cmath>
#include <mutex>

namespace plynth {

namespace {

struct StyleRegistry {
    std::mutex mutex;
    std::vector<std::unique_ptr<AwningStyle>> styles;
};

// The one style registry, made on first use so registrars in any file can use it while the program starts.
StyleRegistry& styleRegistry()
{
    static StyleRegistry instance;
    return instance;
}

// Says whether an id is a lower case name: a letter, then letters, digits or "_".
bool isLowerName(std::string_view id)
{
    if (id.empty() || !(id[0] >= 'a' && id[0] <= 'z')) return false;
    return std::all_of(id.begin(), id.end(),
                       [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

// Says whether a number is finite and from low to high, allowing for rounding.
bool inRange(double v, double low, double high)
{
    return std::isfinite(v) && v >= low - 1e-9 && v <= high + 1e-9;
}

}

// Checks the values of an awning.
Status checkAwningValues(const Awning& a, const std::string& path)
{
    const auto bad = [&](const std::string& message, const char* field) {
        return fail(ErrorCode::InvalidValue, message, path.empty() ? std::string() : path + "/" + field);
    };
    if (a.start && !std::isfinite(*a.start)) return bad("The awning start must be a finite number.", "start");
    if (a.end && !std::isfinite(*a.end)) return bad("The awning end must be a finite number.", "end");
    if (a.start && *a.start < -1e-9) return bad("The awning start must be zero or more.", "start");
    if (a.start && a.end && !(*a.start < *a.end)) return bad("The awning start must be before its end.", "start");
    if (!inRange(a.height, kMinAwningHeight, kMaxAwningHeight)) return bad("The awning height must be from 0.5 to 20 metres.", "height");
    if (!inRange(a.projection, kMinAwningProjection, kMaxAwningProjection)) {
        return bad("The awning projection must be from 0.2 to 4 metres.", "projection");
    }
    if (!inRange(a.pitch, 0.0, kMaxAwningPitch)) return bad("The awning pitch must be from 0 to 60 degrees.", "pitch");
    if (!inRange(a.valance, 0.0, kMaxAwningValance)) return bad("The awning valance must be from 0 to 1 metre.", "valance");
    if (!isLowerName(a.style)) return bad("The awning style must be a lower case name.", "style");
    if (a.material && !detail::isMaterialName(*a.material)) {
        return bad("The material \"" + *a.material + "\" is not a valid name.", "material");
    }
    if (a.frameMaterial && !detail::isMaterialName(*a.frameMaterial)) {
        return bad("The material \"" + *a.frameMaterial + "\" is not a valid name.", "frame_material");
    }
    return {};
}

// Checks the values of an awning with no path.
Status checkAwning(const Awning& awning)
{
    return checkAwningValues(awning, "");
}

// Adds a style unless its id is taken or badly formed.
bool registerAwningStyle(std::unique_ptr<AwningStyle> style)
{
    if (!style) return false;
    const std::string id(style->id());
    if (!isLowerName(id)) return false;
    StyleRegistry& r = styleRegistry();
    std::lock_guard lock(r.mutex);
    for (const auto& existing : r.styles) {
        if (existing->id() == id) return false;
    }
    r.styles.push_back(std::move(style));
    return true;
}

// Adds the style to the registry when the program starts.
AwningStyleRegistrar::AwningStyleRegistrar(std::unique_ptr<AwningStyle> style)
{
    registerAwningStyle(std::move(style));
}

// Finds a style by its id.
const AwningStyle* findAwningStyle(std::string_view id)
{
    StyleRegistry& r = styleRegistry();
    std::lock_guard lock(r.mutex);
    for (const auto& style : r.styles) {
        if (style->id() == id) return style.get();
    }
    return nullptr;
}

// Lists every style by id.
std::vector<const AwningStyle*> allAwningStyles()
{
    StyleRegistry& r = styleRegistry();
    std::lock_guard lock(r.mutex);
    std::vector<const AwningStyle*> out;
    for (const auto& style : r.styles) out.push_back(style.get());
    std::sort(out.begin(), out.end(), [](const AwningStyle* a, const AwningStyle* b) { return a->id() < b->id(); });
    return out;
}

// Cuts the range of an awning to its wall.
AwningRange awningRange(const Awning& awning, double wallLength)
{
    AwningRange out;
    const double wantedFrom = awning.start.value_or(0.0);
    const double wantedTo = awning.end.value_or(wallLength);
    out.from = std::max(0.0, wantedFrom);
    out.to = std::min(wallLength, wantedTo);
    out.cut = wantedFrom < -1e-6 || wantedTo > wallLength + 1e-6;
    if (out.empty()) out.cut = true;
    return out;
}

// An awning with the defaults on a wall face.
Awning defaultAwning(const Id& wall, WallSide side)
{
    Awning a;
    a.wall = wall;
    a.side = side;
    return a;
}

}
