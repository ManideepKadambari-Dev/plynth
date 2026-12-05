#pragma once

#include "plynth/core/BuildGeometry.h"
#include "plynth/core/CeilingFixtures.h"
#include "plynth/core/FalseCeilings.h"
#include "plynth/core/Items.h"
#include "plynth/core/Rooms.h"

#include "parts/PartGeometry.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <utility>
#include <vector>

// Shapes the false ceiling and ceiling fixture makers share. Plan values in metres; shapes in world X and Y.
namespace plynth::ceilings {

inline constexpr double kBoardThickness = 0.02;      // a false ceiling board
inline constexpr double kMinUnderside = 1.8;         // the lowest a false ceiling may hang above its floor
inline constexpr double kMaxDrop = 2.0;
inline constexpr double kMaxBorder = 10.0;
inline constexpr double kMaxStep = 1.0;
inline constexpr double kMinCofferSize = 0.3;
inline constexpr double kMaxCofferSize = 10.0;
inline constexpr double kCoveReach = 0.15;           // how far the raised middle of a cove reaches over the band
inline constexpr double kCoveLipWidth = 0.02;
inline constexpr double kCoveLipHeight = 0.05;
inline constexpr double kCoveLightInset = 0.06;      // the cove light behind the lip, from the band's inner edge
inline constexpr double kCoveLightWidth = 0.02;
inline constexpr double kCovePowerPerMetre = 10.0;
inline constexpr double kRibWidth = 0.1;             // the ribs between coffers
inline constexpr double kFixtureRecess = 0.05;       // how far a fixture that cuts a false ceiling reaches up into it
inline constexpr double kRoundFixtureLimit = 0.3;    // a square fixture smaller than this is round
inline constexpr int kRoundFixtureSides = 24;
inline constexpr double kDownlightAngle = 60.0;
inline constexpr double kLightBelow = 0.01;          // a downlight's light just below its trim

// What a false ceiling builds, read from its style's flags so a new style needs no code here: a band along the
// walls when it uses a border, a raised middle when it uses a step, a cove light and lip when it uses the cove
// light, ribs when it uses a coffer size. An unknown style builds flat.
struct CeilingForm {
    bool band = false;
    bool cove = false;
    bool coffers = false;
};

// The form of a false ceiling.
inline CeilingForm formOf(const FalseCeiling& ceiling)
{
    CeilingForm form;
    const FalseCeilingStyle* style = findFalseCeilingStyle(ceiling.style);
    if (!style || !style->usesBorder() || !(ceiling.border > 1e-6)) return form;
    form.band = true;
    form.cove = style->usesCoveLight();
    form.coffers = style->usesCofferSize();
    return form;
}

// The floor area of a room as Clipper paths in world X and Y. Empty when its walls do not close.
inline Clipper2Lib::PathsD roomAreaPaths(const Floor& floor, const Room& room)
{
    const RoomShape shape = roomShape(floor, room);
    Clipper2Lib::PathsD paths;
    if (!shape.closed) return paths;
    for (const std::vector<Vec2>& ring : shape.floorArea) paths.push_back(partgeometry::pathOf(partgeometry::worldRingOf(ring)));
    return paths;
}

// Paths moved in (negative) or out (positive) by delta, keeping every ring's turning.
inline Clipper2Lib::PathsD offsetPaths(const Clipper2Lib::PathsD& paths, double delta)
{
    if (paths.empty()) return {};
    return offsetByTurning(paths, delta);
}

// The middle of a false ceiling with a band: the room's area moved in by the border.
inline Clipper2Lib::PathsD middlePaths(const Clipper2Lib::PathsD& area, const FalseCeiling& ceiling)
{
    return offsetPaths(area, -ceiling.border);
}

// Says whether a world point lies inside paths, outlines less holes.
inline bool insidePaths(const Clipper2Lib::PathsD& paths, Vec2 p)
{
    int winding = 0;
    for (const Clipper2Lib::PathD& path : paths) {
        const std::vector<Vec2> ring = ringOfPath(path);
        if (ring.size() < 3 || !insidePolygon(p, ring)) continue;
        winding += ringAreaOf(ring) > 0.0 ? 1 : -1;
    }
    return winding > 0;
}

// The underside of a room's ceiling, worked out once for a room: low on the band (or everywhere), raised by the
// step inside middle for a style with a band and a step. Heights above the floor's level.
struct RoomUnderside {
    double low = 0.0;
    double raised = 0.0;
    Clipper2Lib::PathsD middle;

    // The height of the underside above a plan point.
    double at(Vec2 planPoint) const
    {
        if (middle.empty()) return low;
        return insidePaths(middle, planToWorld(planPoint)) ? raised : low;
    }
};

// The underside of a room's ceiling: the floor's ceiling without a false ceiling or with one swapped for an asset,
// the false ceiling's underside on its band, and its raised middle inside the band.
inline RoomUnderside roomUnderside(const Floor& floor, const Room& room)
{
    RoomUnderside out;
    out.low = roomCeilingUnderside(floor, room);
    out.raised = out.low;
    if (!room.falseCeiling || room.falseCeiling->asset) return out;
    const FalseCeiling& ceiling = *room.falseCeiling;
    const FalseCeilingStyle* style = findFalseCeilingStyle(ceiling.style);
    if (!formOf(ceiling).band || !style || !style->usesStep()) return out;
    out.raised = out.low + ceiling.step;
    out.middle = middlePaths(roomAreaPaths(floor, room), ceiling);
    return out;
}

// The outline of one fixture seen from above, anticlockwise in world X and Y: a rectangle of the kind's width and
// depth turned by the set's rotation (degrees clockwise on the plan), or a circle for a small square kind.
inline std::vector<Vec2> fixtureFootprint(Vec2 planPoint, const ItemSize& size, double rotationDegrees)
{
    const Vec2 c = planToWorld(planPoint);
    std::vector<Vec2> ring;
    if (std::fabs(size.width - size.depth) < 1e-9 && size.width < kRoundFixtureLimit) {
        const double r = size.width / 2.0;
        for (int i = 0; i < kRoundFixtureSides; ++i) {
            const double a = 2.0 * std::numbers::pi * i / kRoundFixtureSides;
            ring.push_back({c.x + r * std::cos(a), c.y + r * std::sin(a)});
        }
        return ring;
    }
    const double turn = -rotationDegrees * std::numbers::pi / 180.0;
    const Vec2 a{std::cos(turn), std::sin(turn)};
    const Vec2 b{-a.y, a.x};
    const double w = size.width / 2.0;
    const double d = size.depth / 2.0;
    for (const auto& [s, t] : {std::pair{-1.0, -1.0}, std::pair{1.0, -1.0}, std::pair{1.0, 1.0}, std::pair{-1.0, 1.0}}) {
        ring.push_back({c.x + a.x * w * s + b.x * d * t, c.y + a.y * w * s + b.y * d * t});
    }
    return ring;
}

// The world turn about Z of a fixture set, in radians.
inline double fixtureTurn(const FixtureSet& set)
{
    return set.rotation == 0.0 ? 0.0 : -set.rotation * std::numbers::pi / 180.0;
}

// The fixtures of a floor that cut a room's false ceiling, as Clipper paths in world X and Y.
inline Clipper2Lib::PathsD fixtureCutouts(const Floor& floor, const Room& room)
{
    Clipper2Lib::PathsD out;
    for (const FixtureSet& set : floor.fixtures) {
        if (set.room != room.id) continue;
        const FixtureKind* kind = findFixtureKind(set.kind);
        if (!kind || !kind->cutsFalseCeiling()) continue;
        for (const PlanXY& p : fixturePositions(floor, set)) {
            out.push_back(partgeometry::pathOf(fixtureFootprint({p.x, p.y}, kind->size(), set.rotation)));
        }
    }
    if (out.empty()) return out;
    return Clipper2Lib::Union(out, Clipper2Lib::FillRule::NonZero, kRingDigits);
}

}
