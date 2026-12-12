#include "plynth/core/PlanShapes.h"

#include "commands/CommandSupport.h"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace plynth {

namespace {

// Says whether a number is finite and from low to high, allowing for rounding.
bool inRange(double v, double low, double high)
{
    return std::isfinite(v) && v >= low - 1e-9 && v <= high + 1e-9;
}

// A refusal with where made from path and a field name, or without one when path is empty.
Status refuse(const std::string& message, const std::string& path, const std::string& field)
{
    return fail(ErrorCode::InvalidValue, message, path.empty() ? std::string() : path + "/" + field);
}

// The area an outline encloses, in square metres.
double areaOf(const std::vector<PlanXY>& outline)
{
    double twice = 0.0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const PlanXY& a = outline[i];
        const PlanXY& b = outline[(i + 1) % outline.size()];
        twice += a.x * b.y - b.x * a.y;
    }
    return std::abs(twice) / 2.0;
}

// Says whether an image path is relative, uses forward slashes and has no ".." part.
bool relativeImagePath(std::string_view path)
{
    if (path.empty() || path.front() == '/' || path.find('\\') != std::string_view::npos) return false;
    if (path.size() >= 2 && path[1] == ':') return false;
    std::size_t start = 0;
    while (start <= path.size()) {
        std::size_t end = path.find('/', start);
        if (end == std::string_view::npos) end = path.size();
        const std::string_view part = path.substr(start, end - start);
        if (part.empty() || part == "..") return false;
        start = end + 1;
    }
    return true;
}

}

// Checks a room's level offset.
Status checkLevelOffset(double offset, const std::string& path)
{
    if (!inRange(offset, -kMaxLevelOffset, kMaxLevelOffset)) {
        return refuse("The level offset must be from -3 to 3 metres.", path, "level_offset");
    }
    return {};
}

// Checks a room's own ceiling height.
Status checkRoomCeilingHeight(double height, double floorCeilingHeight, const std::string& path)
{
    if (!inRange(height, 0.5 * floorCeilingHeight, std::min(3.0 * floorCeilingHeight, 30.0))) {
        return refuse("The room ceiling height must be from half to three times the floor's ceiling height, at most 30 metres.",
                      path, "ceiling_height");
    }
    return {};
}

// Checks a wall's lean and batter.
Status checkWallLean(double lean, double batter, const std::string& path)
{
    if (!inRange(lean, -kMaxWallLean, kMaxWallLean)) {
        return refuse("The wall lean must be from -45 to 45 degrees.", path, "lean");
    }
    if (!inRange(batter, -kMaxWallBatter, kMaxWallBatter)) {
        return refuse("The wall batter must be from -2 to 2 metres.", path, "batter");
    }
    return {};
}

// Checks that a batter leaves the top of a wall thick enough.
Status checkBatterFits(double batter, double thickness, const std::string& path)
{
    if (batter > 0.0 && thickness - 2.0 * batter < kMinWallTopThickness - 1e-9) {
        return refuse("The batter leaves the top of the wall thinner than 0.05 metres. Use a smaller batter or a thicker wall.",
                      path, "batter");
    }
    return {};
}

// Checks a jali fill.
Status checkJaliValues(const JaliFill& jali, const std::string& path)
{
    if (!detail::isMaterialName(jali.pattern)) {
        return refuse("The jali pattern \"" + jali.pattern + "\" is not a valid name.", path, "pattern");
    }
    if (jali.pattern == "image") {
        if (!jali.image) return refuse("A jali with the pattern \"image\" needs an image path.", path, "image");
        if (!relativeImagePath(*jali.image)) {
            return refuse("The jali image must be a path inside the project folder, with forward slashes and no \"..\".", path,
                          "image");
        }
    } else if (jali.image) {
        return refuse("A jali image can only be set with the pattern \"image\".", path, "image");
    }
    if (!inRange(jali.thickness, 0.005, 0.5)) {
        return refuse("The jali thickness must be from 0.005 to 0.5 metres.", path, "thickness");
    }
    if (!inRange(jali.depth, 0.002, jali.thickness)) {
        return refuse("The jali depth must be from 0.002 metres up to its thickness.", path, "depth");
    }
    return {};
}

// Checks a decal.
Status checkDecalValues(const Decal& decal, const std::string& path)
{
    if (!detail::isMaterialName(decal.decal)) {
        return refuse("The decal \"" + decal.decal + "\" is not a valid name.", path, "decal");
    }
    if (decal.surface == DecalSurface::Wall) {
        if (!decal.wall) return refuse("A wall decal needs its wall.", path, "wall");
        if (!isValidId(*decal.wall)) {
            return refuse("The decal wall id \"" + *decal.wall + "\" is not valid.", path, "wall");
        }
        if (!decal.side) return refuse("A wall decal needs its side, \"left\" or \"right\".", path, "side");
    } else {
        if (decal.wall) return refuse("Only a wall decal has a wall.", path, "wall");
        if (decal.side) return refuse("Only a wall decal has a side.", path, "side");
    }
    if (!std::isfinite(decal.x)) return refuse("The decal x coordinate must be a finite number.", path, "x");
    if (!std::isfinite(decal.y)) return refuse("The decal y coordinate must be a finite number.", path, "y");
    if (decal.surface == DecalSurface::Wall) {
        if (!inRange(decal.z, 0.0, 100.0)) return refuse("The decal height above the floor must be from 0 to 100 metres.", path, "z");
    } else if (!std::isfinite(decal.z) || std::abs(decal.z) > 1e-9) {
        return refuse("A floor or ceiling decal has z 0.", path, "z");
    }
    if (!inRange(decal.width, 0.01, 20.0)) return refuse("The decal width must be from 0.01 to 20 metres.", path, "width");
    if (!inRange(decal.height, 0.01, 20.0)) return refuse("The decal height must be from 0.01 to 20 metres.", path, "height");
    if (!std::isfinite(decal.rotation) || decal.rotation < 0.0 || decal.rotation >= 360.0) {
        return refuse("The decal rotation must be from 0 up to 360 degrees.", path, "rotation");
    }
    if (decal.style && !detail::isMaterialName(*decal.style)) {
        return refuse("The decal style \"" + *decal.style + "\" is not a valid name.", path, "style");
    }
    return {};
}

// Checks a shell and its openings.
Status checkShellValues(const Shell& shell, const std::string& path)
{
    if (!detail::isMaterialName(shell.type)) {
        return refuse("The shell type \"" + shell.type + "\" is not a valid name.", path, "type");
    }
    for (std::size_t i = 0; i < shell.outline.size(); ++i) {
        if (!std::isfinite(shell.outline[i].x) || !std::isfinite(shell.outline[i].y)) {
            return refuse("The shell outline points must be finite numbers.", path, "outline/" + std::to_string(i));
        }
    }
    if (shell.outline.size() < 3) return refuse("A shell outline needs at least three points.", path, "outline");
    if (!(areaOf(shell.outline) > 0.01)) {
        return refuse("The shell outline must enclose more than 0.01 square metres.", path, "outline");
    }
    if (!inRange(shell.rise, 0.1, 50.0)) return refuse("The shell rise must be from 0.1 to 50 metres.", path, "rise");
    if (!inRange(shell.thickness, 0.02, 3.0)) {
        return refuse("The shell thickness must be from 0.02 to 3 metres.", path, "thickness");
    }
    if (shell.material && !detail::isMaterialName(*shell.material)) {
        return refuse("The shell material \"" + *shell.material + "\" is not a valid name.", path, "material");
    }
    if (shell.openings.size() > kMaxShellOpenings) {
        return refuse("A shell has at most 64 openings.", path, "openings");
    }
    for (std::size_t i = 0; i < shell.openings.size(); ++i) {
        const ShellOpening& o = shell.openings[i];
        const std::string at = path.empty() ? std::string() : path + "/openings/" + std::to_string(i);
        if (!isValidId(o.id)) return refuse("The shell opening id \"" + o.id + "\" is not valid.", at, "id");
        if (!detail::isMaterialName(o.shape)) {
            return refuse("The shell opening shape \"" + o.shape + "\" is not a valid name.", at, "shape");
        }
        if (!std::isfinite(o.angle) || o.angle < 0.0 || o.angle >= 360.0) {
            return refuse("The shell opening angle must be from 0 up to 360 degrees.", at, "angle");
        }
        if (!inRange(o.width, 0.2, 20.0)) return refuse("The shell opening width must be from 0.2 to 20 metres.", at, "width");
        if (!inRange(o.height, 0.2, 50.0)) return refuse("The shell opening height must be from 0.2 to 50 metres.", at, "height");
        if (!std::isfinite(o.sill) || o.sill < 0.0) return refuse("The shell opening sill must be zero or more.", at, "sill");
    }
    return {};
}

}
