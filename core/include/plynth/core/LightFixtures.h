#pragma once

#include "Plan.h"

#include <array>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Light fixture types (issue 297): the lamps the light plan places, each with a body Plynth builds round a light marker
// (LightMarker::fixture) and the light it gives. A marker swapped for a lamp asset (LightMarker::asset) keeps the
// fixture's light and loses Plynth's body, so every fixture has Plynth's own version and an asset swap.
//
// Types are registry entries: one file each in core/src/lightplan/fixtures/ with a LightFixtureRegistrar at namespace
// scope. Built in: "downlight", "accent_spot", "wall_washer", "ceiling_light", "pendant", "wall_sconce",
// "bedside_light", "mirror_light", "cabinet_strip", "floor_lamp", "step_light", "entrance_light", "bollard",
// "facade_uplight".
//
// The part maker "light_fixtures" (order 47, kind "light_fixture", group "surfaces") builds the bodies and gives the
// lights as SpotLight entries (BuildParts.h), so light markers with a fixture are not point lights of their own.

// Where a fixture is fixed, which says what the marker's z means.
//   Ceiling   on the ceiling: the body hangs below the ceiling's underside, z is not used for the body
//   Hanging   on a cable from the ceiling: z is the bottom of the body
//   Wall      on a wall: z is the middle of the body, rotation turns its front into the room
//   Standing  on the floor or the ground: the body stands from 0, z is the height of the light
enum class FixtureMount { Ceiling, Hanging, Wall, Standing };

// The way a fixture's light shines, in its own frame.
//   Down      straight down
//   Up        straight up
//   Forward   out from the wall, along its front
//   All       a point light, every way
enum class FixtureBeam { Down, Up, Forward, All };

// One piece of a fixture's body in its own frame: side runs to its right, forward along its front (into the room for a
// wall fixture), z up from the mount point (the ceiling underside for Ceiling, the body's bottom for Hanging, the
// body's middle for Wall, the floor for Standing). round pieces are cylinders width across, others boxes width by
// depth. glows puts the piece in the slot that takes the light's glow.
struct FixturePiece {
    bool round = true;
    double width = 0.1;
    double depth = 0.1;
    double bottom = 0.0;
    double top = 0.01;
    double side = 0.0;
    double forward = 0.0;
    bool glows = false;

    bool operator==(const FixturePiece&) const = default;
};

// A kind of light fixture.
class LightFixtureType {
public:
    virtual ~LightFixtureType() = default;

    // Stable lower case id stored in plan.json, for example "pendant". A library lamp with this tag stands in for it.
    virtual std::string_view id() const = 0;
    // Short name for the app, for example "Pendant".
    virtual std::string_view name() const = 0;
    // Types are listed by this key, then by id.
    virtual int sortKey() const = 0;
    virtual FixtureMount mount() const = 0;
    // The role it usually has in a room.
    virtual LightRole role() const = 0;
    // The marker kind it is placed as.
    virtual LightKind kind() const = 0;
    virtual FixtureBeam beam() const = 0;
    // "point", "spot" or "rect", as AssetLight::type.
    virtual std::string_view lightType() const = 0;
    // The full cone of a spot light in degrees.
    virtual double beamAngle() const { return 60.0; }
    // The size of a rect light in metres: along the fixture and across it.
    virtual std::array<double, 2> rectSize() const { return {0.5, 0.05}; }
    // Its usual output in lumens.
    virtual double lumens() const = 0;
    // The Plynth IES profile (IesProfiles.h) that shapes its beam, or empty for none.
    virtual std::string_view iesProfile() const { return {}; }
    // Where the light sits in its own frame, as a piece's side, forward and z.
    virtual std::array<double, 3> lightOffset() const { return {0.0, 0.0, 0.0}; }
    // The pieces of Plynth's body.
    virtual std::vector<FixturePiece> pieces() const = 0;
};

// Adds a type. False, and it is dropped, when its id is taken or not a well formed lower case name.
bool registerLightFixture(std::unique_ptr<LightFixtureType> type);

// Registers a type while the program starts.
struct LightFixtureRegistrar {
    explicit LightFixtureRegistrar(std::unique_ptr<LightFixtureType> type);
};

// The type with this id. Null when there is none.
const LightFixtureType* findLightFixture(std::string_view id);

// Every registered type, sorted by sortKey and then id.
std::vector<const LightFixtureType*> allLightFixtures();

// The names used in files for a mount, a beam and a role, and the role for a name (empty for an unknown one).
std::string_view fixtureMountName(FixtureMount mount);
std::string_view fixtureBeamName(FixtureBeam beam);
std::string_view lightRoleName(LightRole role);
std::optional<LightRole> lightRoleFromName(std::string_view name);

}
