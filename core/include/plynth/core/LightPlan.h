#pragma once

#include "Choices.h"
#include "Geometry.h"
#include "LightFixtures.h"
#include "Plan.h"
#include "Status.h"

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// The light plan (issue 297): lights placed in each room the way a lighting designer plans them, in layers. The main
// light gives the room its general level, task light falls where something is done, and accent light picks out walls,
// paths and the low lights of the night. The plan places light markers with a fixture (LightFixtures.h), a role, an
// output in lumens, a colour temperature, an IES profile (IesProfiles.h) and a level in each light scene, all marked
// planned. PlanLightingCommand (commands/LightPlanCommands.h) puts them in as one undo step and replaces the planned
// lights the rooms had; every light stays editable, and ClearPlannedLightsCommand takes them out again.
//
// Rules are registry entries: one file per room type in core/src/lightplan/rules/ with a LightPlanRuleRegistrar at
// namespace scope, so a new room type needs no edit elsewhere. Built in: living, kitchen, dining, bedroom, bathroom,
// hall, office, storage, and "other" for every room type no rule names. The outside of the ground floor (entrance
// lights, path bollards, facade uplights) has its own fixed rule.
//
// The numbers come from residential lighting practice (IES Lighting Handbook and RP-11 figures as quoted by lighting
// makers and courses, SLL guides); notes/research-light-plan.md lists them with their sources.

// The light scenes. Names in files: "day", "evening", "night". Plan::lightScene picks one; every light then takes its
// level in it (LightMarker::scenes, full when it has none).
inline constexpr std::array<std::string_view, 3> kLightScenes{"day", "evening", "night"};

// Says whether a name is one of kLightScenes.
bool isLightScene(std::string_view name);

// The share of the lamps' lumens that reaches the work plane, for the lumen method: lumens = lux x area / share.
inline constexpr double kLightUtilisation = 0.5;

// Downlights: spaced at half the ceiling height within these limits, half a spacing from the walls within these.
inline constexpr double kDownlightSpacingShare = 0.5;
inline constexpr double kMinDownlightSpacing = 0.9;
inline constexpr double kMaxDownlightSpacing = 1.8;
inline constexpr double kDownlightWallShare = 0.5;
inline constexpr double kMinDownlightWallOffset = 0.45;
inline constexpr double kMaxDownlightWallOffset = 0.9;
// A room up to this floor area gets one ceiling light in its middle instead of a grid of downlights, where its rule
// allows.
inline constexpr double kSmallRoomArea = 6.0;
// The most and least lumens one main light is given.
inline constexpr double kMinMainLumens = 300.0;
inline constexpr double kMaxMainLumens = 1600.0;
// The most lights of one layer the plan puts in one room.
inline constexpr int kMaxPlannedPerLayer = 60;

// Pendants: the bottom of the shade this far above a table or island, raised by kPendantRaise for each 0.3 m of
// ceiling above 2.44 m; spaced kPendantSpacing apart, the outer ones kPendantEndClearance in from the ends.
inline constexpr double kPendantAboveTable = 0.80;
inline constexpr double kPendantRaise = 0.075;
inline constexpr double kPendantBaseCeiling = 2.44;
inline constexpr double kPendantSpacing = 0.75;
inline constexpr double kPendantEndClearance = 0.30;
inline constexpr int kMaxPendantsPerItem = 3;
// Where the top of a table or island is taken to be when its height is not known.
inline constexpr double kTableHeight = 0.75;

// Wall lights: the middle of a sconce at kSconceHeight, kSconceSpacing apart, kept kOpeningClearance clear of the
// sides of doors and windows and kCornerClearance from corners.
inline constexpr double kSconceHeight = 1.65;
inline constexpr double kSconceSpacing = 2.7;
inline constexpr double kOpeningClearance = 0.3;
inline constexpr double kCornerClearance = 0.4;
// Mirror lights either side of a sink or mirror, their middles kVanityLightGap apart at kVanityLightHeight.
inline constexpr double kVanityLightHeight = 1.60;
inline constexpr double kVanityLightGap = 0.95;
// Bedside lights either side of a bed head, at this height and this far out past the bed's sides.
inline constexpr double kBedsideLightHeight = 1.35;
inline constexpr double kBedsideLightOut = 0.25;
// Under cabinet strips over kitchen units, under where wall cabinets usually start.
inline constexpr double kCabinetStripHeight = 1.45;
// A floor lamp beside a sofa or armchair, this far out from its side.
inline constexpr double kFloorLampOut = 0.3;
// An accent spot in the ceiling this far out in front of a shelf or picture, aimed back at it.
inline constexpr double kAccentSpotOut = 0.6;
// Low step lights along the walls of halls, at this height and spacing.
inline constexpr double kStepLightHeight = 0.30;
inline constexpr double kStepLightSpacing = 2.4;
// Outside: entrance lights beside an outer door, this far out from the door's sides; bollards along paths, set back
// from the path's edge; uplights along the outer walls, out from the wall face.
inline constexpr double kEntranceLightHeight = 1.65;
inline constexpr double kEntranceLightOut = 0.25;
inline constexpr double kBollardSpacing = 4.5;
inline constexpr double kBollardSetback = 0.4;
inline constexpr double kFacadeUplightSpacing = 3.0;
inline constexpr double kFacadeUplightOut = 0.3;
// Outside lights take the fixture's own lumens at this colour temperature.
inline constexpr double kOutsideKelvin = 3000.0;

// Colour temperature: evening caps every light at kEveningKelvin, night at kNightKelvin.
inline constexpr double kEveningKelvin = 2700.0;
inline constexpr double kNightKelvin = 2200.0;
inline constexpr double kMinKelvin = 1000.0;
inline constexpr double kMaxKelvin = 12000.0;
inline constexpr double kMaxPlannedLumens = 100000.0;

// The level a light of a role takes in a scene: by day only the main light of a room without daylight; in the evening
// the main light dimmed and every task and accent light on; at night only the accent lights, low. Outside lights are
// off by day, full in the evening and low at night.
double defaultSceneLevel(LightRole role, std::string_view scene, bool daylight, bool outside);

// A light's level in a scene: its own level there, 1 when there is no scene or the light has none for it.
double sceneLevelIn(const std::optional<std::string>& scene, const LightMarker& light);
// The same for the plan's scene.
double sceneLevelOf(const Plan& plan, const LightMarker& light);

// The colour temperature a light of so many kelvin shows in a scene (kEveningKelvin and kNightKelvin as caps).
double sceneKelvin(std::string_view scene, double kelvin);

// The red, green and blue, 0 to 1 with the largest 1, of a light of so many kelvin (a fit to the black body curve).
std::array<double, 3> kelvinColour(double kelvin);

// What a light marker gives in the plan's scene: lumens after its level, and its colour when it has a colour
// temperature. roomArea is the floor area of its room, 0 when it stands in none.
struct MarkerShine {
    double lumens = 0.0;
    double level = 1.0;
    std::optional<std::array<double, 3>> colour;
};
MarkerShine markerShine(const Plan& plan, const LightMarker& light, double roomArea);

// Checks the plan format 18 fields of a light (role and scene names, numbers in range, scenes sorted and each once,
// a well formed fixture and IES name). InvalidValue with where under path.
Status checkLightPlanFields(const LightMarker& light, const std::string& path);

// What the planner knows of one room while a rule places its lights. A rule calls the add functions; each places
// lights of one layer and gives them the room's colour temperature, the fixture's IES profile and the scene levels
// of their role.
class RoomLighting {
public:
    struct Data;
    explicit RoomLighting(Data& data);

    // The room's floor area in square metres, its ceiling height and whether a window lights it.
    double area() const;
    double ceilingHeight() const;
    bool daylight() const;

    // A grid of a ceiling fixture over the floor, spaced by the ceiling height, giving lux on the floor together.
    // A room up to kSmallRoomArea gets one smallFixture in its middle instead, when one is given.
    void addMainGrid(std::string_view fixture, double lux, std::string_view smallFixture = {});
    // One fixture in the middle of the room, giving lux on the floor.
    void addCentre(std::string_view fixture, double lux, LightRole role);
    // Pendants over each item of the categories: one to kMaxPendantsPerItem along its length.
    void addPendantsOver(const std::vector<std::string>& categories, std::string_view fixture);
    // A light on the wall each side of the head of each item of the categories, such as a bed.
    void addBesideHead(const std::vector<std::string>& categories, std::string_view fixture, double height);
    // A light on the wall either side of each item of the categories, such as a sink or a mirror.
    void addFlanking(const std::vector<std::string>& categories, std::string_view fixture, double height, double gap);
    // A light on the wall above each item of the categories along its width, such as kitchen units.
    void addAbove(const std::vector<std::string>& categories, std::string_view fixture, double height);
    // A standing light beside each item of the categories, such as a sofa.
    void addBeside(const std::vector<std::string>& categories, std::string_view fixture);
    // A ceiling fixture over the middle of each item of the categories, such as a shower or a desk.
    void addOver(const std::vector<std::string>& categories, std::string_view fixture, LightRole role);
    // A ceiling spot in front of each item of the categories, aimed at it, such as a shelf.
    void addAimedAt(const std::vector<std::string>& categories, std::string_view fixture);
    // Lights along the walls at a height and spacing, clear of doors, windows and corners, with the given role.
    void addAlongWalls(std::string_view fixture, double height, double spacing, LightRole role);

private:
    Data& data_;
};

// The lighting rule of one or more room types.
class LightPlanRule {
public:
    virtual ~LightPlanRule() = default;

    // Stable lower case id, for example "kitchen".
    virtual std::string_view id() const = 0;
    virtual std::string_view name() const = 0;
    virtual int sortKey() const = 0;
    // The room types it lights. The rule "other" lights every room type no rule names.
    virtual std::vector<std::string> roomTypes() const = 0;
    // The general light level on the floor in lux, and the colour temperature in kelvin.
    virtual double lux() const = 0;
    virtual double kelvin() const = 0;
    // Places the lights of a room.
    virtual void place(RoomLighting& room) const = 0;
};

bool registerLightPlanRule(std::unique_ptr<LightPlanRule> rule);

struct LightPlanRuleRegistrar {
    explicit LightPlanRuleRegistrar(std::unique_ptr<LightPlanRule> rule);
};

const LightPlanRule* findLightPlanRule(std::string_view id);
// The rule for a room type: the one that names it, else "other". Null only when "other" is not registered.
const LightPlanRule* lightPlanRuleFor(const std::optional<std::string>& roomType);
std::vector<const LightPlanRule*> allLightPlanRules();

// Which part of the building to plan: one room, one floor (its rooms and, for the ground floor, its outside), or the
// whole building when both are empty.
struct LightPlanScope {
    std::optional<Id> floor;
    std::optional<Id> room;
};

// What the front ends give the planner from the library. categoriesOf names the catalog categories of a placed
// asset (empty when unknown or not given). lamps are the library's lamps (category "lamp") that may stand in for a
// fixture: a lamp tagged with the fixture's id, preferring one also tagged with the room's interior style. outside
// plans the outside of the ground floor too, for a floor or building scope.
struct LightPlanInputs {
    std::function<std::vector<std::string>(const std::string& asset)> categoriesOf;
    std::vector<AssetChoice> lamps;
    bool outside = true;
};

// The planned lights of one room of a floor, or of the floor's outside when room is empty.
struct PlannedRoomLights {
    Id floor;
    std::optional<Id> room;
    std::string rule;                 // the rule used, "outside" for the outside
    std::vector<LightMarker> lights;  // ids empty, planned true, room set

    bool operator==(const PlannedRoomLights&) const = default;
};

struct LightPlanResult {
    Status status; // NotFound for an unknown floor or room
    std::vector<PlannedRoomLights> rooms;
};

// Works out the lights of a scope. Rooms whose walls do not close are left out. Never changes the plan.
LightPlanResult planLighting(const Plan& plan, const LightPlanScope& scope, const LightPlanInputs& inputs);

// The lamp of the library that stands in for a fixture in a room of an interior style, or empty for Plynth's own.
std::optional<std::string> chooseLamp(const std::vector<AssetChoice>& lamps, std::string_view fixture,
                                      const std::optional<std::string>& style);

}
