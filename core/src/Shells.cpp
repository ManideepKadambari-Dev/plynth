#include "plynth/core/Shells.h"

#include "plynth/core/BuildGeometry.h"
#include "plynth/core/OpeningShapes.h"

#include "NamedRegistry.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>

namespace plynth {

namespace {

// Keeps the entries of the shell type registry; entries only need id() and sortKey().
struct ShellTypeEntry {
    std::unique_ptr<ShellType> type;

    std::string_view id() const { return type->id(); }
    int sortKey() const { return type->sortKey(); }
};

detail::NamedRegistry<ShellTypeEntry>& typeRegistry()
{
    static detail::NamedRegistry<ShellTypeEntry> instance;
    return instance;
}

// A length for a message: metres with up to two places.
std::string metres(double value)
{
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%.2f", value);
    std::string text = buffer;
    while (!text.empty() && text.back() == '0') text.pop_back();
    if (!text.empty() && text.back() == '.') text.pop_back();
    return text + " m";
}

// Makes one problem of the check step.
BuildProblem problemOf(std::string code, BuildSeverity severity, std::string message, const Id& floor, const Id& object)
{
    return {std::move(code), severity, std::move(message), floor, object, std::string(kCheckStep)};
}

constexpr double kTwoPi = 2.0 * std::numbers::pi;

// A shell opening's angle in radians.
double angleOf(const ShellOpening& o)
{
    return o.angle * std::numbers::pi / 180.0;
}

// How much of the shell's circle an opening takes, as half an angle in radians, at the radius it is cut from.
double halfSpan(const ShellOpening& o, double radius)
{
    return radius > 1e-9 ? std::asin(std::min(1.0, o.width / (2.0 * radius))) : std::numbers::pi / 2.0;
}

// The smallest angle between two directions, 0 to pi.
double angleBetween(double a, double b)
{
    double d = std::fmod(std::abs(a - b), kTwoPi);
    return d > std::numbers::pi ? kTwoPi - d : d;
}

}

// Adds a type to the registry.
bool registerShellType(std::unique_ptr<ShellType> type)
{
    if (!type) return false;
    auto entry = std::make_unique<ShellTypeEntry>();
    entry->type = std::move(type);
    return typeRegistry().add(std::move(entry));
}

// Registers a type while the program starts.
ShellTypeRegistrar::ShellTypeRegistrar(std::unique_ptr<ShellType> type)
{
    registerShellType(std::move(type));
}

// Finds a type by id.
const ShellType* findShellType(std::string_view id)
{
    const ShellTypeEntry* entry = typeRegistry().find(id);
    return entry ? entry->type.get() : nullptr;
}

// Lists the types in order.
std::vector<const ShellType*> allShellTypes()
{
    std::vector<const ShellType*> out;
    for (const ShellTypeEntry* entry : typeRegistry().all()) out.push_back(entry->type.get());
    return out;
}

// Lists the ids of the types in one text.
std::string shellTypeList()
{
    std::string out;
    for (const ShellType* type : allShellTypes()) {
        if (!out.empty()) out += ", ";
        out += std::string(type->id());
    }
    return out;
}

// The area centre of the outline.
Vec2 shellCentre(const std::vector<Vec2>& outline)
{
    double area = 0.0;
    double cx = 0.0;
    double cy = 0.0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const Vec2& a = outline[i];
        const Vec2& b = outline[(i + 1) % outline.size()];
        const double cross = a.x * b.y - b.x * a.y;
        area += cross;
        cx += (a.x + b.x) * cross;
        cy += (a.y + b.y) * cross;
    }
    if (std::abs(area) < 1e-12) return outline.empty() ? Vec2{} : outline.front();
    return {cx / (3.0 * area), cy / (3.0 * area)};
}

// The distance from the centre to the outline in one direction.
double shellRadius(const std::vector<Vec2>& outline, Vec2 centre, double angle)
{
    const double dx = std::cos(angle);
    const double dy = std::sin(angle);
    double best = 0.0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const Vec2& a = outline[i];
        const Vec2& b = outline[(i + 1) % outline.size()];
        const double ex = b.x - a.x;
        const double ey = b.y - a.y;
        const double det = dx * ey - dy * ex;
        if (std::abs(det) < 1e-12) continue;
        const double ax = a.x - centre.x;
        const double ay = a.y - centre.y;
        const double t = (ax * ey - ay * ex) / det;
        const double s = (ax * dy - ay * dx) / det;
        if (t > 1e-9 && s >= -1e-9 && s <= 1.0 + 1e-9) best = std::max(best, t);
    }
    return best;
}

// True when the angles of the points round the centre all turn the same way and add up to one turn.
bool shellOutlineIsRound(const std::vector<Vec2>& outline, Vec2 centre)
{
    if (outline.size() < 3) return false;
    double total = 0.0;
    int sign = 0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const Vec2& a = outline[i];
        const Vec2& b = outline[(i + 1) % outline.size()];
        const double ax = a.x - centre.x;
        const double ay = a.y - centre.y;
        const double bx = b.x - centre.x;
        const double by = b.y - centre.y;
        const double cross = ax * by - ay * bx;
        const double dot = ax * bx + ay * by;
        if (std::abs(cross) < 1e-9) return false;
        const int here = cross > 0.0 ? 1 : -1;
        if (sign != 0 && here != sign) return false;
        sign = here;
        total += std::atan2(cross, dot);
    }
    return std::abs(std::abs(total) - kTwoPi) < 1e-6;
}

// Works out what is wrong with a shell.
ShellCheck checkShellBuild(const Shell& shell, const Id& floor)
{
    ShellCheck check;
    const ShellType* type = findShellType(shell.type);
    if (!type) {
        check.usable = false;
        check.problems.push_back(problemOf("shell_type_unknown", BuildSeverity::Error,
                                           "The shell " + shell.id + " has the type " + shell.type +
                                               ", which Plynth does not have. The types are " + shellTypeList() + ".",
                                           floor, shell.id));
        return check;
    }
    std::vector<Vec2> outline;
    for (const PlanXY& p : shell.outline) outline.push_back({p.x, p.y});
    const Vec2 centre = shellCentre(outline);
    if (!shellOutlineIsRound(outline, centre)) {
        check.usable = false;
        check.problems.push_back(problemOf(
            "shell_outline_not_round", BuildSeverity::Error,
            "The outline of the shell " + shell.id +
                " must go once round its middle, so that every point of it can be seen from the middle. Draw it as a circle or an oval.",
            floor, shell.id));
        return check;
    }
    double smallest = 1e300;
    for (int k = 0; k < 72; ++k) smallest = std::min(smallest, shellRadius(outline, centre, kTwoPi * k / 72.0));
    const double limit = 0.5 * std::min(shell.rise, smallest);
    if (shell.thickness >= limit) {
        check.usable = false;
        check.problems.push_back(problemOf("shell_too_thick", BuildSeverity::Error,
                                           "The shell " + shell.id + " is " + metres(shell.thickness) +
                                               " thick, which is half its rise or half its smallest radius or more. Make it thinner than " +
                                               metres(limit) + ".",
                                           floor, shell.id));
        return check;
    }
    struct Span {
        double angle = 0.0;
        double half = 0.0;
        double low = 0.0;
        double high = 0.0;
    };
    std::vector<Span> kept;
    for (const ShellOpening& o : shell.openings) {
        const double angle = angleOf(o);
        const double radius = shellRadius(outline, centre, angle);
        const OpeningShape* shape = findOpeningShape(o.shape);
        if (!shape || !shape->fits(o.width, o.height)) {
            check.leftOut.insert(o.id);
            check.problems.push_back(problemOf(
                "shell_opening_shape", BuildSeverity::Warning,
                "The opening " + o.id + " of the shell " + shell.id + " has the shape " + o.shape +
                    (shape ? ", which does not fit its size" : ", which Plynth does not have") + ", so it is left out.",
                floor, o.id));
            continue;
        }
        if (o.width >= 2.0 * radius * 0.9) {
            check.leftOut.insert(o.id);
            check.problems.push_back(problemOf("shell_opening_too_wide", BuildSeverity::Warning,
                                               "The opening " + o.id + " of the shell " + shell.id + " is " + metres(o.width) +
                                                   " wide, as wide as the shell is there, so it is left out.",
                                               floor, o.id));
            continue;
        }
        const double edge = std::min(1.0, (o.width / 2.0) / radius);
        const double allowed = shell.rise * type->profile(edge) - shell.thickness;
        if (o.sill + o.height > allowed) {
            check.leftOut.insert(o.id);
            check.problems.push_back(problemOf(
                "shell_opening_too_high", BuildSeverity::Warning,
                "The top of the opening " + o.id + " of the shell " + shell.id + " is " + metres(o.sill + o.height) +
                    " high but the shell only allows " + metres(std::max(0.0, allowed)) +
                    " there. Make the opening lower or narrower, or the shell higher. It is left out.",
                floor, o.id));
            continue;
        }
        Span span{angle, halfSpan(o, radius), o.sill, o.sill + o.height};
        bool overlaps = false;
        for (const Span& other : kept) {
            if (angleBetween(span.angle, other.angle) < span.half + other.half && span.low < other.high && other.low < span.high) {
                overlaps = true;
            }
        }
        if (overlaps) {
            check.leftOut.insert(o.id);
            check.problems.push_back(problemOf("shell_openings_overlap", BuildSeverity::Warning,
                                               "The opening " + o.id + " of the shell " + shell.id +
                                                   " overlaps an opening before it, so it is left out.",
                                               floor, o.id));
            continue;
        }
        kept.push_back(span);
    }
    return check;
}

// The shell in world coordinates.
std::optional<PartShell> shellBuild(const Shell& shell, const ShellCheck& check, double level)
{
    if (!check.usable) return std::nullopt;
    std::vector<Vec2> plan;
    for (const PlanXY& p : shell.outline) plan.push_back({p.x, p.y});
    const Vec2 planCentre = shellCentre(plan);
    PartShell out;
    out.type = shell.type;
    out.centre = planToWorld(planCentre);
    out.base = level;
    out.rise = shell.rise;
    out.thickness = shell.thickness;
    for (const Vec2& p : plan) out.outline.push_back(planToWorld(p));
    double area = 0.0;
    for (std::size_t i = 0; i < out.outline.size(); ++i) {
        const Vec2& a = out.outline[i];
        const Vec2& b = out.outline[(i + 1) % out.outline.size()];
        area += a.x * b.y - b.x * a.y;
    }
    if (area < 0.0) std::reverse(out.outline.begin(), out.outline.end());
    for (const ShellOpening& o : shell.openings) {
        if (check.leftOut.count(o.id)) continue;
        const OpeningShape* shape = findOpeningShape(o.shape);
        if (!shape) continue;
        PartShellOpening part;
        part.id = o.id;
        part.kind = std::string(openingTypeName(o.type));
        const double a = angleOf(o);
        part.direction = planToWorld({std::cos(a), std::sin(a)});
        part.width = o.width;
        part.height = o.height;
        part.sill = o.sill;
        part.outline = shape->outline(o.width, o.height);
        out.openings.push_back(std::move(part));
    }
    return out;
}

}
