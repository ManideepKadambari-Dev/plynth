#pragma once

#include "Plan.h"
#include "Status.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Ceiling fixtures (issue 155, plan 0.4.3; Floor::fixtures, "ceiling_fixtures" in plan.json, written only when there
// are some). A fixture set puts fixtures of one kind on the ceiling of one room by a layout: "grid", "edge", "count"
// or "point" (Plan.h FixtureSet). Fixtures sit on the false ceiling's underside when the room has one.
//
// Kinds are registry entries (FixtureKind): one file each in core/src/ceilings/fixtures/ with a FixtureKindRegistrar
// at namespace scope. Built in: "downlight", "supply_vent", "return_vent", "linear_diffuser", "sprinkler",
// "smoke_detector", "access_panel".
//
// The part maker "ceiling_fixtures" (order 46, kind "ceiling_fixture", group "surfaces") builds them; downlights give
// SpotLight entries (BuildParts.h). The part asset host "ceiling_fixture" has the role fixture (fit Box at every
// fixture) on the fixture set id. The commands are AddFixtureSetCommand and SetFixtureSetCommand
// (commands/CeilingFixtureCommands.h) and RemoveFixtureSetCommand (commands/RemoveObjectCommands.h); a set goes with
// its room when the room is deleted, and copying a floor copies the sets with new ids and mapped rooms.

// A kind of ceiling fixture.
class FixtureKind {
public:
    virtual ~FixtureKind() = default;

    // Stable lower case id stored in plan.json, for example "downlight".
    virtual std::string_view id() const = 0;
    // Short name for the app, for example "Downlight".
    virtual std::string_view name() const = 0;
    // Kinds are listed by this key, then by id.
    virtual int sortKey() const = 0;
    // The size of one fixture: width along its own x, depth along its own y, height down from the ceiling.
    virtual ItemSize size() const = 0;
    // Watts each when the set gives no power; 0 for a kind that does not light.
    virtual double defaultPower() const { return 0.0; }
    // Whether it gives light (a SpotLight for each fixture).
    virtual bool lights() const { return false; }
    // How wide its light spreads, the full cone in degrees from 0 to 180, for a kind that lights.
    virtual double lightAngle() const { return 60.0; }
    // Whether it cuts a hole in a false ceiling.
    virtual bool cutsFalseCeiling() const { return false; }
};

// Adds a kind. False, and it is dropped, when its id is taken or not a well formed lower case name.
bool registerFixtureKind(std::unique_ptr<FixtureKind> kind);

// Registers a kind while the program starts.
struct FixtureKindRegistrar {
    explicit FixtureKindRegistrar(std::unique_ptr<FixtureKind> kind);
};

// The kind with this id. Null when there is none.
const FixtureKind* findFixtureKind(std::string_view id);

// Every registered kind, sorted by sortKey and then id.
std::vector<const FixtureKind*> allFixtureKinds();

// Checks the values of a fixture set as plain sentences, with where starting at path (empty: no where). These are the
// rules of plan.json.
Status checkFixtureSetValues(const FixtureSet& set, const std::string& path);

// The most fixtures one set places. The count layout is refused above it; the grid and edge layouts stop at it.
inline constexpr int kMaxFixturePlaces = 500;

// The plan positions of the fixtures of a set in its room on a floor, by its layout. Empty when the room is gone. At
// most kMaxFixturePlaces: a grid or edge layout that gives more keeps the first ones in layout order.
std::vector<PlanXY> fixturePositions(const Floor& floor, const FixtureSet& set);

// Whether the layout of a set gives more than kMaxFixturePlaces places, so fixturePositions keeps only the first.
// The part maker reports it as the build problem fixture_places_capped.
bool fixturePositionsCapped(const Floor& floor, const FixtureSet& set);

}
