#pragma once

#include "BuildGeometry.h"
#include "Plan.h"
#include "Status.h"
#include "Storeys.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Roofs (DESIGN.md section 7.9). The roof is derived, not drawn: every piece of roofSectionAreas (Storeys.h)
// is a roof section. A section takes the settings of the RoofSection entry of its floor whose anchor lies in it (the
// first in plan order when several do), or the plan's roof default. Roof types are registry entries: a
// built-in type is one file in core/src/roofs/types/ with a RoofTypeRegistrar at namespace scope. A type turns
// a section into finished faces in world coordinates; the Blender build only makes meshes from them.
//
// Every roof sits on the slab of its floor, at base = level(i + 1) (BuildGeometry.h floorElevations). The
// roof's eaves outline is the section offset outward by the overhang, each of its rings by itself (mitred
// corners, limit 5, so a sharp
// corner reaches at most 5 times the overhang), minus the footprint of the floor above, so a roof never
// reaches into the storey beside it. Pitched roofs are kRoofThickness thick, measured straight down; their top
// surface passes through base at the section's outline where it is lowest.
//
// Rounding noise (the numbers and rules of Storeys.h) is cleaned in three places only:
// - the finished eaves, once, by width (so the eaves may reach kSlabSideTolerance into the storey beside it,
//   no more). The clips and insets inside a type are never cleaned by width, so a hip of many planes keeps its
//   apex and its covering still adds up to the eaves.
// - the sawtooth's eaves after its cut at the high line, once, by width and then piece by piece as the
//   finished eaves are, since a ring that meets that line within rounding leaves a hairline spike along it.
//   No other cut of the sawtooth, and none of another type, is cleaned.
// - every finished face, once, ring by ring in space: points nearer than kRingMergeDistance, spike tips, and
//   rings left under three points or kMinPlanAreaSize. A hole so dropped is filled, an outline so dropped takes
//   the face along. A face keeps its holes and their turning. It is cut only where it comes within w of
//   itself, each loop keeping its turning. A face whose rings cross is united again as a piece is
//   (Storeys.h), and a new point that brings goes on the face's plane.
//
// The built-in types (sort key in brackets), and the fields each uses:
//   flat     (10)  pitch no, direction no, overhang only without a parapet, parapet yes. A layer kRoofThickness
//                  thick over the eaves outline (the section itself when there is a parapet), and when parapet is
//                  above 0 a wall kParapetThickness thick along the inside of the section's outline, parapet high
//                  above the layer. The parapet runs only along the free parts of the outline, never along the
//                  floor above
// Where a roof's outline lies along the footprint of the floor above, that storey's wall rises there, so the roof
// meets it with no edge (fascia) face and no parapet.
//   gable    (20)  pitch, direction (the ridge), overhang. Two planes falling away from a ridge line along the
//                  direction through the middle of the section's extent across it; vertical gable fills between
//                  base and the roof's underside along the section's outline
//   hip      (30)  pitch, overhang. One plane per outline edge rising from it; a face is where its plane is the
//                  lowest. Needs a convex section outline (after dropping points in line within 1e-3 m); other
//                  sections fall back to gable. Inner face points within 1e-4 m of each other, along a chain,
//                  become one shared point (unless the group spreads over 2e-4 m), so a round room's faces meet
//                  in one apex despite rounding in the outline. Points on the eaves never move.
//   shed     (40)  pitch, direction (the way it falls), overhang. One plane; gable fills as for gable
//   sawtooth (50)  pitch, direction (the ridges), overhang. Bays kSawtoothBaySpan wide across the direction, each
//                  a plane rising across its bay, with a vertical glazed face at the high side of each bay
// More types, each one file in core/src/roofs/types/ (sort key in brackets): pyramid (32), dutch_gable (34),
// jerkinhead (36), gambrel (60), mansard (62), saltbox (64), butterfly (66), bonnet (68), clerestory (70),
// a_frame (72), m_shaped (74), barrel (80), dome (82), bow (84), green (12). hip then works for any outline
// through a straight skeleton (no fallback to gable), and sections of one floor whose pitched roofs touch meet
// in valleys instead of gable fills against each other. Curved types cut their curve with arcSegmentCount.
// A dormer (Dormers.h) cuts a hole into the covering face it stands on.
// Automatic direction: along the longer side of the section's bounding box on the plan (+x when it is square);
// a shed falls toward +y on the plan when the ridge would run along x, toward +x otherwise.

inline constexpr std::string_view kFlatRoofId = "flat";
inline constexpr std::string_view kGableRoofId = "gable";
inline constexpr std::string_view kHipRoofId = "hip";
inline constexpr std::string_view kShedRoofId = "shed";
inline constexpr std::string_view kSawtoothRoofId = "sawtooth";

inline constexpr double kMaxRoofPitch = 75.0;      // degrees
inline constexpr double kMinRoofBreakRatio = 0.1;  // share of the run under the lower pitch
inline constexpr double kMaxRoofBreakRatio = 0.9;
inline constexpr double kMaxRoofRidgeOffset = 0.45; // share of the width, either way
inline constexpr double kMinRoofRise = 0.1;        // metres
inline constexpr double kMaxRoofRise = 10.0;       // metres
inline constexpr double kMinPitchedRoofPitch = 5.0; // degrees; a pitched type with less is refused by commands
inline constexpr double kMaxRoofOverhang = 2.0;    // metres
inline constexpr double kMaxParapet = 3.0;         // metres
inline constexpr double kRoofThickness = 0.15;     // metres
inline constexpr double kParapetThickness = 0.2;   // metres
inline constexpr double kSawtoothBaySpan = 3.0;    // metres

// One derived roof section.
struct RoofArea {
    Id floor;
    int index = 0;          // its place in roofSectionAreas of its floor
    PlanArea area;          // plan coordinates
    Vec2 labelPoint;        // a position well inside it, for the label the plan draws and new anchors
    Id section;             // the RoofSection entry that applies; empty when the plan's default does
    RoofSettings settings;  // the settings that apply
    std::optional<std::string> material; // the entry's material; empty for the default or none set

    bool operator==(const RoofArea&) const = default;
};

// Every roof section of the plan, in floor order, then by index.
std::vector<RoofArea> roofAreas(const Plan& plan);

// The roof sections of one floor.
std::vector<RoofArea> roofAreasOf(const Plan& plan, std::string_view floorId);

// The roof section of a floor that holds a plan position. Empty when none does.
std::optional<RoofArea> roofAreaAt(const Plan& plan, std::string_view floorId, Vec2 position);

// RoofSection entries whose anchor lies in no section of their floor, or in a section another entry already
// governs. In plan order.
std::vector<Id> unusedRoofSections(const Plan& plan);

// What a roof type needs to know, in world coordinates.
// A storey under the floor a roof section stands on: its footprint and the world Z its walls reach. A type that
// reaches down past its walls (the A-frame) checks it does not run into them.
struct RoofStorey {
    std::vector<WorldPolygon> footprint;
    double top = 0.0;
};

struct RoofInput {
    WorldPolygon section;             // the section's area
    std::vector<WorldPolygon> eaves;  // the eaves outline as the header says
    double base = 0.0;                // world Z the roof sits on
    RoofSettings settings;
    Vec2 direction;                   // unit world direction resolved from settings.direction, never empty
    std::vector<WorldPolygon> above;  // the footprint of the floor above; empty on the top floor
    std::vector<RoofStorey> below;    // the storeys under this floor, lowest first; empty on the ground floor
};

class RoofType {
public:
    virtual ~RoofType() = default;

    // Stable id stored in plan.json, for example "gable". Lower case letters, digits and "_".
    virtual std::string_view id() const = 0;
    // Short name for the app, for example "Gable".
    virtual std::string_view name() const = 0;
    // Types are listed by this key, then by id.
    virtual int sortKey() const = 0;
    // Which settings the type uses; the app and the CLI list only those.
    virtual bool usesPitch() const = 0;
    virtual bool usesDirection() const = 0;
    virtual bool usesOverhang() const = 0;
    virtual bool usesParapet() const = 0;
    // The fields of plan format 8 (Plan.h RoofSettings). False unless a type says otherwise.
    virtual bool usesSecondPitch() const { return false; }
    virtual bool usesBreakRatio() const { return false; }
    virtual bool usesRidgeOffset() const { return false; }
    virtual bool usesRise() const { return false; }
    // Whether the eaves of this type can be lifted at the corners (RoofSettings::eaveLift, EaveLift.h).
    virtual bool usesEaveLift() const { return false; }
    // Says whether the type can roof this section. When it cannot, the build uses fallback() and reports
    // roof_type_fallback with this status's message.
    virtual Status fits(const RoofInput& input) const = 0;
    // The type used when fits fails; "flat" for types that fit every section.
    virtual std::string_view fallback() const = 0;
    // The faces, only called when fits passes. Every face is planar, with its outline anticlockwise seen from
    // the side it faces.
    virtual std::vector<RoofFace> build(const RoofInput& input) const = 0;
};

// Adds a roof type to the registry. Returns false and drops it when its id is taken or not a well formed lower
// case name.
bool registerRoofType(std::unique_ptr<RoofType> type);

// Registers a roof type while the program starts, for example
// const RoofTypeRegistrar registrar(std::make_unique<GableRoof>());
struct RoofTypeRegistrar {
    explicit RoofTypeRegistrar(std::unique_ptr<RoofType> type);
};

// The roof type with this id. Null when there is none.
const RoofType* findRoofType(std::string_view id);

// Every registered roof type, sorted by sortKey and then id.
std::vector<const RoofType*> allRoofTypes();

// Checks roof settings a command would set: type registered, numbers in range, a pitched type (one that uses
// pitch) at kMinPitchedRoofPitch or more, direction from 0 up to 360 when set. InvalidValue with a plain
// sentence.
Status checkRoofSettings(const RoofSettings& settings);

// Something about a roof section the build reports. Codes and severities:
//   roof_type_unknown (warning: the type is not registered; the section gets a flat roof),
//   roof_type_fallback (warning: the type does not fit the section; it gets the type's fallback),
//   roof_section_unused (warning: an entry of unusedRoofSections; object is the entry id).
struct RoofProblem {
    Id floor;
    Id object; // the RoofSection entry id, or empty for a section on the default
    std::string code;
    std::string message; // one plain sentence

    bool operator==(const RoofProblem&) const = default;
};

// Works out the roofs of floor i at levels (floorElevations), with the problems found, in index order.
struct FloorRoofs {
    std::vector<RoofBuild> roofs;
    std::vector<RoofProblem> problems;
};

FloorRoofs floorRoofs(const Plan& plan, std::size_t floorIndex, const std::vector<double>& levels);

// The storeys under floor i at levels (RoofInput::below), lowest first.
std::vector<RoofStorey> roofStoreysBelow(const Plan& plan, std::size_t floorIndex, const std::vector<double>& levels);

// The covering face an underside face lies under: raised kRoofThickness, every ring turned back. A roof whose
// covering (RoofCoverings.h) replaced the plain one has no covering faces, so what needs them reads them from the
// undersides with this.
RoofFace coveringOver(const RoofFace& underside);

// The faces of a section's covering: its own covering faces, or, when a covering replaced them, the ones over its
// undersides.
std::vector<RoofFace> coveringFacesOf(const RoofBuild& roof);

}
