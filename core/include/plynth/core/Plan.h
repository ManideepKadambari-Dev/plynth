#pragma once

#include "DetailSizes.h"
#include "FinishSettings.h"
#include "LightRole.h"
#include "Status.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace plynth {

// Plan coordinates are in metres. x points right and y points down, the same way as the plan image,
// so image pixel (px, py) is at (px / pixels_per_metre, py / pixels_per_metre). The image's top left
// corner is at (0, 0). The Blender side turns this into its own y up axes.

// A stable identifier such as "p12" or "p7k3q9xm2". Unique across the whole plan, never changed once given.
// Made of a letter followed by letters, digits, "_" or "-".
using Id = std::string;

inline constexpr std::string_view kFloorIdPrefix = "f";
inline constexpr std::string_view kPointIdPrefix = "p";
inline constexpr std::string_view kWallIdPrefix = "w";
inline constexpr std::string_view kRoomIdPrefix = "r";
inline constexpr std::string_view kOpeningIdPrefix = "o";
inline constexpr std::string_view kItemIdPrefix = "i";
inline constexpr std::string_view kStairIdPrefix = "s";
inline constexpr std::string_view kRoofSectionIdPrefix = "rf";
inline constexpr std::string_view kLightIdPrefix = "l";
// Plan format 8.
inline constexpr std::string_view kCladdingIdPrefix = "cz";
inline constexpr std::string_view kDeckIdPrefix = "dk";
inline constexpr std::string_view kRailingIdPrefix = "rl";
inline constexpr std::string_view kCanopyIdPrefix = "cn";
inline constexpr std::string_view kDormerIdPrefix = "dm";
inline constexpr std::string_view kSlatScreenIdPrefix = "sl";
inline constexpr std::string_view kLightStripIdPrefix = "ls";
inline constexpr std::string_view kBoundaryIdPrefix = "sb";
inline constexpr std::string_view kGateIdPrefix = "g";
inline constexpr std::string_view kSiteSurfaceIdPrefix = "ss";
// Stair cores (StairCores.h).
inline constexpr std::string_view kStairCoreIdPrefix = "sk";
inline constexpr std::string_view kFlatIdPrefix = "fa";
// Plan 0.4.0 objects (optional keys of format 10).
inline constexpr std::string_view kColumnIdPrefix = "cl";
inline constexpr std::string_view kPergolaIdPrefix = "pg";
inline constexpr std::string_view kAwningIdPrefix = "aw";
inline constexpr std::string_view kBandIdPrefix = "bd";
inline constexpr std::string_view kLightWellIdPrefix = "lw";
inline constexpr std::string_view kFrameIdPrefix = "fr";
// Plan format 12.
inline constexpr std::string_view kBayWindowIdPrefix = "bw";
// Plan format 13 (0.4.3), optional keys.
inline constexpr std::string_view kFloorVoidIdPrefix = "vd";
inline constexpr std::string_view kFixtureSetIdPrefix = "cf";
// Plan format 15 (0.5.3), optional keys.
inline constexpr std::string_view kDecalIdPrefix = "dc";
inline constexpr std::string_view kShellIdPrefix = "sh";
inline constexpr std::string_view kShellOpeningIdPrefix = "so";

// The characters a new id has after its prefix: digits and lower case letters without i, l, o and u, so none
// looks like another.
inline constexpr std::string_view kIdAlphabet = "0123456789abcdefghjkmnpqrstvwxyz";
// How many characters a new id has after its prefix.
inline constexpr std::size_t kNewIdLength = 8;
// How many random ids newId tries before it falls back to counting.
inline constexpr int kMaxIdDraws = 1000;

inline constexpr double kDefaultCeilingHeight = 3.0;
inline constexpr double kDefaultWallThickness = 0.2;
inline constexpr double kDefaultOpeningWidth = 0.9;
inline constexpr double kDefaultOpeningHeight = 2.1;
inline constexpr double kDefaultSlabThickness = 0.2;
inline constexpr double kDefaultStairWidth = 1.0;

// The range checkPlan accepts for a slab thickness, in metres.
inline constexpr double kMinSlabThickness = 0.05;
inline constexpr double kMaxSlabThickness = 1.0;

// The ranges checkPlan accepts for the plan format 15 shape fields (PlanShapes.h has the checks).
inline constexpr double kMaxWallLean = 45.0;         // degrees either way
inline constexpr double kMaxWallBatter = 2.0;        // metres either way
inline constexpr double kMinWallTopThickness = 0.05; // metres, what a battered wall keeps at its top
inline constexpr double kMaxLevelOffset = 3.0;       // metres either way
inline constexpr std::size_t kMaxShellOpenings = 64;

// How image pixels relate to metres. Empty until the user sets the scale.
struct Scale {
    std::optional<double> pixelsPerMetre;

    bool operator==(const Scale&) const = default;
};

// A corner where walls meet. cornerRadius rounds the corner with an arc of that radius when the point joins
// exactly two straight walls (see cornerRounding in WallGeometry.h); elsewhere it has no effect.
struct Point {
    Id id;
    double x = 0.0;
    double y = 0.0;
    double cornerRadius = 0.0;

    bool operator==(const Point&) const = default;
};

// A position on the plan in metres, for outlines and lines drawn on it (plan format 8). In plan.json
// {"x": 1.0, "y": 2.0}.
struct PlanXY {
    double x = 0.0;
    double y = 0.0;

    bool operator==(const PlanXY&) const = default;
};

// The two sides of a wall, as seen on the plan looking from its from point toward its to point. Right is the
// direction (-dy, dx), where (dx, dy) runs from "from" to "to"; with y pointing down that is the right hand side
// on screen.
enum class WallSide { Left, Right };

inline constexpr double kDefaultCladdingDepth = 0.02;

// A zone of cladding on one face of a wall (plan format 8): wood battens, metal or stone panels over part of the
// face, not the whole wall. start and end are measured along the wall like an opening's offset, bottom and top
// are heights above the floor. depth is how far the cladding stands out from the face. material is a catalog id
// and is required. Cladding is cut where an opening of the wall passes through it.
struct CladdingZone {
    Id id;
    WallSide side = WallSide::Right;
    double start = 0.0;
    double end = 0.0;
    double bottom = 0.0;
    double top = 0.0;
    double depth = kDefaultCladdingDepth;
    std::string material;

    bool operator==(const CladdingZone&) const = default;
};

// The size of a placed asset in metres, copied from the catalog when it is placed or swapped, so the
// footprint, fit and overlap work without the library (a project moved to another machine). width runs along
// the asset's own x, depth along its own y (back to front), height up. All above zero.
struct ItemSize {
    double width = 0.0;
    double depth = 0.0;
    double height = 0.0;

    bool operator==(const ItemSize&) const = default;
};

// A library material put on one material slot of a placed asset (plan format 9). slot is the material's name in
// the asset (AssetInfo::materials), material a materials catalog id.
struct ItemMaterial {
    std::string slot;
    std::string material;

    bool operator==(const ItemMaterial&) const = default;
};

inline constexpr std::size_t kMaxItemSlotLength = 128;

// A catalog asset that replaces a Plynth part, or one role of it (PartAssets.h, issue 149). The rules of StairAsset
// without top: id is an assets catalog id, size is copied from the catalog when it is set (so the fit is known
// without the library), materials and hiddenParts are its look with the rules of an item's. Swapping to another id
// clears the look.
struct PartAsset {
    std::string id;
    ItemSize size;
    std::vector<ItemMaterial> materials;
    std::vector<std::string> hiddenParts;

    bool operator==(const PartAsset&) const = default;
};

// What a wall is built as. Names in files: "solid", "open", "curtain", "log".
// Solid: as before. Open: bounds rooms and carries the slab and roof, but no wall is built (no solid, faces, trim,
// collision or openings); a beam may run along its top. Curtain: a glass grid with mullions instead of a solid
// (CurtainWalls.h); isSolidWall is false for it. Log (issue 140): stacked logs that cross at the corners
// (LogWalls.h); isSolidWall is false for it and it builds its own openings.
enum class WallKind { Solid, Open, Curtain, Log };

// The grid of a curtain wall (issue 112). Spacings are centre to centre in metres; transomSpacing 0 means no
// transoms. A catalog asset may replace the mullions or the glass panels (PartAssets.h).
struct CurtainGrid {
    double mullionSpacing = 1.5;
    double transomSpacing = 0.0;
    double mullionWidth = 0.05;
    double mullionDepth = 0.15;
    std::optional<std::string> frameMaterial;
    std::optional<std::string> glassMaterial;
    std::optional<PartAsset> mullionAsset; // "mullion_asset", role "mullion", fit Run along each mullion and transom
    std::optional<PartAsset> panelAsset;   // "panel_asset", role "panel", fit Panel in each grid cell

    bool operator==(const CurtainGrid&) const = default;
};

// Issue 139. Timber framing on one face of a wall (HalfTimber.h). pattern names an entry of the half-timber pattern
// registry. depth 0 is flush (built kHalfTimberFlushDepth proud so it never fights the face).
struct HalfTimber {
    std::optional<WallSide> side;      // empty: the face that looks into no room
    std::string pattern = "braced";
    double spacing = 1.2;              // post centre to post centre, at most
    double memberWidth = 0.2;          // seen from the front
    double depth = 0.03;               // out from the face
    double bottom = 0.0;               // above the floor's level
    std::optional<double> top;         // empty: the wall's top
    std::optional<std::string> material;
    std::optional<PartAsset> asset;    // "asset", role "bay", fit Panel per bay; replaces every member when it fits

    bool operator==(const HalfTimber&) const = default;
};

// Issue 140. A log wall (LogWalls.h). profile and notch name entries of their registries.
struct LogWall {
    std::string profile = "round";     // "round", "square", "d_shaped"
    double size = 0.25;                // log diameter or side; the wall's band
    double overhang = 0.3;             // how far logs stick out past a corner
    std::string notch = "saddle";      // "saddle", "dovetail", "butt"
    std::optional<std::string> material;
    std::optional<PartAsset> cornerAsset; // "corner_asset", role "corner", fit Box over each corner crossing

    bool operator==(const LogWall&) const = default;
};

// A wall between two points of the same floor.
// bulge bends the wall into a circular arc: the signed distance in metres from the middle of the straight
// line to the middle of the arc. Positive bends it to the right side (see WallSide). 0 is straight.
// height empty means the floor's ceiling height.
// materialInside is used on every face of the wall that looks into a room (both faces of a wall between two
// rooms), materialOutside on every face that looks into no room. Empty: see Materials.h for what is used.
struct Wall {
    Id id;
    Id from;
    Id to;
    double thickness = kDefaultWallThickness;
    std::optional<double> height;
    double bulge = 0.0;
    std::optional<std::string> materialInside;
    std::optional<std::string> materialOutside;
    std::vector<CladdingZone> cladding; // plan format 8
    // Optional, no format change (absent = as before).
    WallKind kind = WallKind::Solid;    // "kind", written only when not solid
    std::optional<double> beam;         // "beam", open walls only: depth of a beam under the ceiling along the wall
    std::optional<CurtainGrid> curtain; // "curtain", curtain walls only; empty uses the defaults of CurtainGrid
    // Plan 0.4.3, optional, written only when set.
    std::optional<HalfTimber> halfTimber; // "half_timber"
    std::optional<LogWall> log;           // "log", log walls only; empty uses the defaults
    // Plan format 15 (issue 136), written only when not 0. lean tips the wall sideways from its centre line, in
    // degrees from -kMaxWallLean to kMaxWallLean: the top of the wall moves lean degrees off the vertical toward the
    // right side (WallSide) when positive, toward the left when negative, 0 is upright. batter pulls the top of both
    // faces in by this many metres on each side (a wall that narrows toward the top), or out when negative, from
    // -kMaxWallBatter to kMaxWallBatter, never so far that the top is thinner than kMinWallTopThickness
    // (PlanShapes.h). Both 0 is a vertical wall of constant thickness, as in older files.
    double lean = 0.0;   // "lean"
    double batter = 0.0; // "batter"

    bool operator==(const Wall&) const = default;
};

// Issue 154. A false ceiling below a room's ceiling (FalseCeilings.h). style names an entry of the false ceiling
// style registry: "flat", "stepped", "cove", "coffered".
struct FalseCeiling {
    std::string style = "flat";
    double drop = 0.3;                 // underside below the room's ceiling
    double border = 0.6;               // width of the stepped or cove band along the walls
    double step = 0.1;                 // how much higher the middle is for stepped, cove and coffered
    bool coveLight = true;             // cove only: a hidden light strip in the cove
    double cofferSize = 1.2;           // coffered only
    std::optional<std::string> material;
    std::optional<PartAsset> asset;    // "asset", role "false_ceiling", fit Box over the room; rectangular rooms only

    bool operator==(const FalseCeiling&) const = default;
};

// An enclosed area bounded by walls, with a room type such as "kitchen" once the user picks one.
// wallMaterial is used on the wall faces that look into this room when the wall itself names no inside
// material (plan format 4). Materials are catalog ids; the plan keeps them even when the library lacks them.
struct Room {
    Id id;
    std::optional<std::string> type;
    std::vector<Id> walls;
    std::optional<std::string> floorMaterial;
    std::optional<std::string> wallMaterial;
    std::optional<std::string> ceilingMaterial;
    // Plan 0.4.3, optional, written only when set.
    std::optional<FalseCeiling> falseCeiling;   // "false_ceiling"
    std::optional<std::string> interiorStyle;   // "interior_style" (issue 156), the id of the style last applied
    // Plan format 15 (issue 134), written only when not 0. How far this room's floor stands above (positive) or below
    // (negative) the floor's level, in metres from -kMaxLevelOffset to kMaxLevelOffset. Its walls, slab and ceiling
    // follow; Floor::stepsAtDoors says whether doors to a room at another level get steps. 0 is at the floor's level.
    double levelOffset = 0.0; // "level_offset"
    // Plan format 15 (issue 134), written only when set. The room's own ceiling height in metres, for a taller or lower
    // room than its floor's ceiling_height. From half to three times the floor's ceiling height (PlanShapes.h).
    std::optional<double> ceilingHeight; // "ceiling_height"
    // Plan format 15 (issue 266), written only when not at the default. A room whose ceiling goes above its floor's
    // ceiling height is double height (DoubleHeight.h): the floor above is cut away over it. galleryRailing says whether
    // the opening gets a guard rail on the upper floor (written only when false) and galleryRailingStyle names the
    // railing style of it (written only when set, glass otherwise).
    bool galleryRailing = true;                      // "gallery_railing"
    std::optional<std::string> galleryRailingStyle;  // "gallery_railing_style"

    bool operator==(const Room&) const = default;
};

enum class OpeningType { Door, Window, Plain };

// Which jamb of an opening a door hangs on. Start is the jamb nearer the wall's from point, End the one
// nearer its to point.
enum class HingeEnd { Start, End };

// How a catalog door or window is fitted into its opening (plan format 9). Names in files:
//   "stretch"           width and height stretched to the opening, depth kept (what every older plan does)
//   "keep_proportions"  scaled the same on all three axes to the largest size that fits inside the opening,
//                       centred across it and standing on the sill
//   "repeat"            windows only: copies side by side across the opening, as many as round(opening width /
//                       asset width), at least 1, each stretched to its share of the width and to the height
//   "leaf_only"         the asset is only a leaf or a sash: it is stretched to the opening's inner outline (the
//                       opening less kOpeningFrameWidth, BuildGeometry.h) and Plynth builds its own frame round it
enum class OpeningFit { Stretch, KeepProportions, Repeat, LeafOnly };

// Plynth's own frame and trim of one opening, each empty to follow the default (plan format 9).
// frame: Plynth's frame round a fitted catalog door or window. Empty: on for leaf_only, off otherwise. The fill
//   Plynth builds when no asset is fitted always has its frame.
// casing and sill: this opening's door casing and window sill. Empty: the project's trim settings (TrimSettings).
// casingProfile: a trim profile id (TrimProfiles.h) for this opening's casing. Empty: the project's.
struct OpeningTrim {
    std::optional<bool> frame;
    std::optional<bool> casing;
    std::optional<bool> sill;
    std::optional<std::string> casingProfile;

    bool operator==(const OpeningTrim&) const = default;
};

// The furthest an opening's depth may be from the wall's centre line, as a plan format rule, in metres. Commands
// also keep it within half the wall's thickness (checkOpeningFitting, OpeningAssets.h).
inline constexpr double kMaxOpeningDepth = 1.0;

// A frame standing out from a wall face round an opening: a plain box when profile is empty, a moulding swept
// round the outline when profile names a trim profile (TrimProfiles.h). Optional, no format change.
struct OpeningSurround {
    double depth = 0.25;               // out from the face
    double width = 0.15;               // band width seen from the front
    std::optional<WallSide> side;      // empty: the face that looks into no room
    std::optional<std::string> profile;
    bool bottom = true;                // false leaves the bottom off (a door, or a sill below)
    std::optional<std::string> material;
    std::optional<PartAsset> asset;    // "asset", role "surround", fit Box round the opening's outer outline

    bool operator==(const OpeningSurround&) const = default;
};

// Issue 135 (plan format 15). A screen panel with a pattern cut through it, the fill of an opening whose fill is "jali"
// (a wall span or a free panel is an opening with a plain type). pattern names an entry of the jali pattern registry,
// or "image" for a user picture that is the mask: image is then its path relative to the project folder (forward
// slashes), and is empty for a registry pattern. thickness is the panel's thickness and depth how far the pattern
// is cut through, both in metres, depth at most thickness. A catalog asset may replace the panel (role "jali", fit
// Box over the opening, PartAssets.h) with Plynth's panel as the fallback.
struct JaliFill {
    std::string pattern = "lattice";
    std::optional<std::string> image;
    double thickness = 0.05;
    double depth = 0.05;
    std::optional<PartAsset> asset; // "asset"

    bool operator==(const JaliFill&) const = default;
};

// A door, window or plain cutout in a wall.
// offset is measured along the wall's true centre line (along the arc for a curved wall) from its "from"
// point to the centre of the opening, and width along the same line. sill is the height of the bottom of
// the opening above the floor. shape names an entry in the opening shape registry (OpeningShapes.h), for
// example "rectangle" or "round_arch". hinge and swing say where a door hangs and which side of the wall
// it opens toward; they are kept for every type but only doors use them now. frame is a catalog asset id,
// set from milestone 6 on.
struct Opening {
    Id id;
    Id wall;
    double offset = 0.0;
    OpeningType type = OpeningType::Door;
    std::string shape = "rectangle";
    double width = kDefaultOpeningWidth;
    double height = kDefaultOpeningHeight;
    double sill = 0.0;
    HingeEnd hinge = HingeEnd::Start;
    WallSide swing = WallSide::Right;
    std::optional<std::string> frame;
    // With no frame, a rectangular door or window gets a catalog door or window that fits (OpeningAssets.h).
    // False keeps the fill Plynth builds (plan format 7).
    bool autoFrame = true;
    // The kind of fill Plynth builds when no catalog door or window is fitted (plan format 8): an entry of the
    // opening fill registry (Facade.h), for example "sliding_door" for a door or "glass_wall" for a window that
    // runs floor to ceiling. Empty: the type's own fill, a hinged door or a framed window. Kept when the fill is
    // not registered.
    std::optional<std::string> fill;

    // Plan format 9. fit and trim as above. depth is where the middle of the door, window or built fill sits
    // across the wall: metres from the wall's centre line toward its right side (WallSide). Empty: on the centre
    // line, as before.
    OpeningFit fit = OpeningFit::Stretch;
    OpeningTrim trim;
    std::optional<double> depth;
    std::optional<OpeningSurround> surround; // "surround", written only when set (optional, no format change)
    // Plan format 12, optional. corner true joins this window with the window on the other wall at the corner
    // (issue 130). cornerPost is the width of a post at the corner, empty is glass to glass. cornerPostAsset is
    // role "corner_post", fit Post, and needs cornerPost.
    bool corner = false;                       // "corner"
    std::optional<double> cornerPost;          // "corner_post"
    std::optional<PartAsset> cornerPostAsset;  // "corner_post_asset"
    // Plan format 15 (issue 134), optional, written only when set. A catalog asset that replaces the steps Plynth builds
    // at this opening when it joins two room levels (SplitLevels.h), role "level_step", fit Box over the steps.
    std::optional<PartAsset> stepsAsset;       // "steps_asset"
    // Plan format 15, optional, written only when set. The pattern of a jali screen (JaliFill). It is used when fill
    // is "jali" and kept as it is when the fill is something else.
    std::optional<JaliFill> jali;              // "jali"

    bool operator==(const Opening&) const = default;
};

// One parameter value of a placed generator (Generators.h): a number (lengths in metres, angles in degrees,
// whole numbers too), yes or no, or text (a choice id, or a material id where empty text means the neutral
// look). In plan.json a number, true or false, a string, or null for empty text.
using GeneratorValue = std::variant<double, bool, std::string>;

struct GeneratorParamValue {
    std::string id;
    GeneratorValue value;

    bool operator==(const GeneratorParamValue&) const = default;
};

// The generator an item runs instead of placing an asset (plan format 6), and its parameter values, sorted by
// id with each id once. name is the generator's id, the file stem of Library/generators/<name>.py. The plan
// keeps it even when the library on this machine does not have that generator.
struct GeneratorUse {
    std::string name;
    std::vector<GeneratorParamValue> params;

    bool operator==(const GeneratorUse&) const = default;
};

// A catalog asset a stair is built from instead of its type's steps (plan format 9, StairAssets.h). id is an
// assets catalog id. size is the asset's size when it was put on (AssetInfo::size), kept in the plan like an
// item's size so the hole is known without the library. top is the height of the asset's top step above its
// bottom, above 0 and at most size.height. materials and hiddenParts are its look, with the rules of Item's.
struct StairAsset {
    std::string id;
    ItemSize size;
    double top = 0.0;
    std::vector<ItemMaterial> materials;
    std::vector<std::string> hiddenParts;

    bool operator==(const StairAsset&) const = default;
};

// A catalog asset placed on a floor (DESIGN.md section 7.6), or a generator placed like one (DESIGN.md 7.10).
// A generator item has generator set and asset empty; its size comes from its parameters (generatorSize in
// Generators.h). Everything else below means the same for both kinds.
// x and y are the centre of the footprint on the plan, which is where the asset's pivot (the bottom centre
// of its bounding box) goes. z is the height of the asset's bottom above the floor.
// rotation is in degrees from 0 up to 360, clockwise as seen on the plan. At 0 the asset's front faces +y
// (down the plan image); the Blender build turns it into Blender's axes as Items.h says.
// room is the room the item stands in, kept up to date by the item and room commands. Empty when it stands
// in no room.
// wall is set for a wall-mounted item (a TV, shelf or picture). Its back then lies flush against one face of
// that wall: the plan view moves it along the wall and the wall view sets its height (z). x, y and rotation
// are still stored, and the item commands keep them flush; a wall that is moved later can leave it off its
// wall, which itemProblems reports (Items.h).
struct Item {
    Id id;
    std::string asset;
    std::optional<Id> room;
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double rotation = 0.0;
    std::optional<Id> wall;
    // The size the item has on the plan and in the build. An asset item at its library size has the size the library
    // gave when it was placed; one the user resized (plan format 19) has the size they chose, and assetSize then
    // holds the library size, which the asset mesh has before it is scaled to size.
    ItemSize size;
    // Plan format 19, asset items only. The library size of the asset when size was chosen by hand. Empty: size is
    // the library size. Written only when set. The size_changed check compares the library with this, not with size.
    std::optional<ItemSize> assetSize;
    std::optional<GeneratorUse> generator;
    // The item of the same floor this one stands on (plan format 8), such as a sofa on a rug or a lamp on a table.
    // z is then the top of that item (its z plus its height), and the item commands keep it so when the lower item
    // moves or changes size. Empty: it stands on the floor, or hangs on its wall. Stacking.h has the rules.
    std::optional<Id> on;

    // Plan format 9, asset items only (both empty for a generator item). materials puts library materials on
    // slots of the asset, sorted by slot, each slot once. hiddenParts are object names of the asset
    // (AssetInfo::parts) the build leaves out, sorted, each once. Swapping the asset clears both.
    std::vector<ItemMaterial> materials;
    std::vector<std::string> hiddenParts;

    // Plan format 14. tiltX and tiltY lean the item, in degrees from -180 to 180, after the turn on the plan
    // (rotation): tiltX about the item's own left to right axis, positive tipping its top toward its front, tiltY
    // about its own front to back axis, positive tipping its top toward its right. Both 0 is upright, as in older
    // files. onCeiling hangs the item from its room's ceiling: its top (z plus height) is at the underside of the
    // room's ceiling, false ceiling included, and the item commands keep it there when that changes. A ceiling
    // item has no wall and stands on nothing (Items.h itemMountKind).
    double tiltX = 0.0;
    double tiltY = 0.0;
    bool onCeiling = false;

    bool operator==(const Item&) const = default;
};

// Says whether an item runs a generator rather than placing an asset.
bool isGeneratorItem(const Item& item);

// The library size of an item's asset: assetSize when the user resized the item, otherwise its size.
ItemSize itemAssetSize(const Item& item);

// The factor along each of the asset's own axes that scales its mesh to the item's size: size over library size.
// All 1 for an item at its library size and for a generator item.
ItemSize itemSizeScale(const Item& item);

// Where a floor's plan image sits, in metres (plan format 5). Image pixel (px, py) of that floor is at
// (px / pixels_per_metre + x, py / pixels_per_metre + y), so an upper floor's image can be lined up with the
// floor below (imageToPlan in Geometry.h). Every floor shares the plan's one scale.
struct ImageOffset {
    double x = 0.0;
    double y = 0.0;

    bool operator==(const ImageOffset&) const = default;
};

// Which way an L or U shaped stair turns, and which way a spiral stair winds, as seen on the plan while
// climbing.
enum class StairTurn { Left, Right };

// A stair from its floor up to the next floor in plan order (DESIGN.md section 7.8, plan format 5). It is
// marked once, on the lower floor. type names an entry of the stair type registry (Stairs.h), for example
// "straight" or "u_shape". x and y are the middle of the front edge of the bottom step. rotation is the climb
// direction in degrees from 0 up to 360, the same way as an item's front (itemFront in Items.h): at 0 the stair
// climbs toward +y, turned clockwise as seen on the plan. width is the width of each flight. The step count
// and footprint are worked out from the floor heights (stairLayout in Stairs.h). material is a catalog id;
// empty uses the project's stair default.
struct Stair {
    Id id;
    std::string type = "straight";
    double x = 0.0;
    double y = 0.0;
    double rotation = 0.0;
    double width = kDefaultStairWidth;
    StairTurn turn = StairTurn::Right;
    std::optional<std::string> material;
    // Plan format 8. rise empty: the stair climbs to the next floor as above. Set: outside steps that climb this
    // many metres from the floor's level, to a deck, a porch or a door sill, with no floor above needed and no
    // hole cut. cheeks adds a solid side wall along both sides of the flight. railing builds its railings.
    std::optional<double> rise;
    bool cheeks = false;
    bool railing = true;
    // Plan format 9. Set: the stair is built from this catalog asset, and type says what kind of stair it is
    // (StairAssets.h); width, cheeks and material are kept for when it is taken off, and unused meanwhile. railing
    // then builds only the guard round the hole. Empty: the type builds the steps, as before.
    std::optional<StairAsset> asset;
    // Optional, no format change (absent = as before). toFloor: the floor this stair finally reaches. Set, a flight
    // of the same type, place and width stands on every floor from this one up to the floor below toFloor, each
    // climbing its own floor, with a hole through every slab in between (withStairFlights in Stairs.h). Empty: the
    // stair reaches the next floor only. landingStart and landingEnd: the depth in metres of a flat landing before
    // the first step (at the floor's level) and after the last step (at the level reached); empty builds none.
    std::optional<Id> toFloor;
    std::optional<double> landingStart;
    std::optional<double> landingEnd;
    // Optional, no format change. True: marked on this floor, the stair descends to the floor below (or to toFloor,
    // which is then below this floor). Written only when true.
    bool down = false;

    bool operator==(const Stair&) const = default;
};

// A light's level in one light scene (LightPlan.h): scene names an entry of kLightScenes, level runs from 0 (off)
// to 1 (full).
struct SceneLevel {
    std::string scene;
    double level = 1.0;

    bool operator==(const SceneLevel&) const = default;
};

// A light marker (plan format 7): where the build puts a point light. x and y are plan metres, z is the height
// above the floor, from 0 to the floor's ceiling height. room is the room it stands in, kept up to date by the
// light and room commands like an item's room. No fixture is built: a lamp is a catalog asset.
struct LightMarker {
    Id id;
    LightKind kind = LightKind::Ceiling;
    std::optional<Id> room;
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    // Plan format 14. A lamp asset of the library that stands in for the marker: the build puts it where the marker is, its
    // first bulb (AssetLight::offset) at the marker's place. A lamp that carries lights gives them in place of the
    // marker's light (issue 291); one without keeps the marker's light (power, colour, place). Empty: the marker is only
    // a light, as before. A missing or unusable asset leaves just the light.
    std::optional<std::string> asset;
    // Plan format 18 (issues 297 and 299), each written only when set. LightPlan.h has the rules.
    std::optional<std::string> fixture;   // "fixture": a fixture type (LightFixtures.h) Plynth builds round the light
    std::optional<LightRole> role;        // "role": main, task or accent
    double rotation = 0.0;                // "rotation": degrees on the plan, the way a wall fixture faces, like an item's
    std::optional<double> lumens;         // "lumens": its output; empty takes markerLumens (LightOutput.h)
    std::optional<double> kelvin;         // "kelvin": its colour temperature; empty is the warm white of older plans
    std::optional<std::string> ies;       // "ies": the IES profile that shapes its beam (IesProfiles.h)
    bool iesBrightness = false;           // "ies_brightness": the profile's own brightness instead of lumens
    std::vector<SceneLevel> scenes;       // "scenes": its level in each light scene, sorted by scene, each once
    bool planned = false;                 // "planned": made by the light plan, which clears and replaces it

    bool operator==(const LightMarker&) const = default;
};

// Issue 137. Rafter ends and beams seen under a roof's overhang (Rafters.h).
struct ExposedRafters {
    double spacing = 0.6;
    double width = 0.075;
    double depth = 0.2;
    double tail = 0.0;                 // past the fascia line
    std::optional<std::string> material;
    std::optional<PartAsset> asset;    // "asset", role "rafter", fit Box per rafter, tilted by rotation_x

    bool operator==(const ExposedRafters&) const = default;
};

// Issue 143. A roof covering other than the type's plain one (RoofCoverings.h). type names an entry of the covering
// registry, built in "thatch".
struct RoofCovering {
    std::string type = "thatch";
    double thickness = 0.35;
    double rounding = 0.15;            // radius of the rounded eaves, verges and ridge
    std::optional<std::string> material;

    bool operator==(const RoofCovering&) const = default;
};

// How a roof section is built (DESIGN.md section 7.9). type names an entry of the roof type registry
// (Roofs.h): "flat" (with a parapet), "gable", "hip", "shed" or "sawtooth". pitch is in degrees above
// horizontal, overhang is how far a pitched roof (or a flat one without a parapet) reaches past the outer wall
// faces, parapet is the height of the low wall round a flat roof (0 for none). direction is in degrees from 0
// up to 360, clockwise on the plan from +x: the ridge of a gable or sawtooth roof runs along it, and a shed
// roof falls toward it. Empty direction means automatic (see Roofs.h). Each type says which fields it uses.
// Plan format 8 adds the fields of the two pitch and curved types (Roofs.h): secondPitch is the upper pitch of a
// gambrel or mansard and the eaves pitch of a bonnet, breakRatio the share of the run the lower slope covers
// (0.1 to 0.9), ridgeOffset moves the ridge of a saltbox or the valley of a butterfly across the section as a
// share of its width (-0.45 to 0.45, 0 is the middle), and rise is the height in metres of a barrel, dome or bow
// roof and of the glazed band of a clerestory.
struct RoofSettings {
    std::string type = "flat";
    double pitch = 30.0;
    double overhang = 0.3;
    double parapet = 0.6;
    std::optional<double> direction;
    double secondPitch = 15.0;
    double breakRatio = 0.5;
    double ridgeOffset = 0.0;
    double rise = 1.0;
    // Plan 0.4.3, optional. eave_lift and eave_curve are written only when eaveLift is not 0, the others when set.
    double eaveLift = 0.0;             // "eave_lift" (issue 142): metres the eaves rise at the corners, 0 none
    double eaveCurve = 0.3;            // "eave_curve": share of each eave edge the lift curves over, 0.1 to 0.5
    std::optional<RoofCovering> covering;  // "covering"
    std::optional<ExposedRafters> rafters; // "rafters"

    bool operator==(const RoofSettings&) const = default;
};

// A raised open floor outside the walls: a porch, deck, veranda or terrace (plan format 8). outline is a simple
// polygon on the plan, at least three points, the first not repeated. top is the height of the walking surface
// above the floor's level, thickness how deep the deck is under it. skirt closes the sides from the deck down to
// the ground (the floor's level). Materials empty: the project's deck default (MaterialDefaults.h).
struct Deck {
    Id id;
    std::vector<PlanXY> outline;
    double top = 0.6;
    double thickness = 0.15;
    std::optional<std::string> material;
    bool skirt = true;
    std::optional<std::string> skirtMaterial;

    bool operator==(const Deck&) const = default;
};

// A railing along a line drawn on the plan (plan format 8): along a balcony, terrace, deck or porch edge. points
// is the line, at least two points; closed joins the last back to the first. It stands on the top of its host
// deck when host is set, otherwise base metres above the floor's level. style names an entry of the railing style
// registry (Railings.h), for example "posts_rails" or "glass". Materials empty: the project's railing and glass
// defaults.
struct Railing {
    Id id;
    std::vector<PlanXY> points;
    bool closed = false;
    std::optional<Id> host;
    double base = 0.0;
    double height = 1.0;
    std::string style = "posts_rails";
    std::optional<std::string> material;
    std::optional<std::string> glassMaterial;

    // Plan format 9. Catalog assets repeated along the railing (RailingAssets.h): postAsset stands at every post
    // place instead of the style's posts, panelAsset fills each gap between posts instead of the style's infill and
    // glass. The style's rails stay. Empty: the style's own pieces.
    std::optional<std::string> postAsset;
    std::optional<std::string> panelAsset;

    bool operator==(const Railing&) const = default;
};

// A roof over an open area with no walls under it: a porch roof, veranda, carport or a deep slab canopy (plan
// format 8). outline is drawn on the plan like a deck's. height is the underside above the floor's level.
// roof is built over the outline by its roof type, as a roof section is; a flat type with parapet 0 makes a
// plain slab with a fascia band thickness deep. Columns are generator items placed under it. Materials empty:
// the project's roof or flat_roof default for the covering, the neutral soffit and fascia looks otherwise.
struct Canopy {
    Id id;
    std::vector<PlanXY> outline;
    double height = 2.7;
    double thickness = 0.25;
    RoofSettings roof{"flat", 30.0, 0.0, 0.0, std::nullopt};
    std::optional<std::string> material;
    std::optional<std::string> undersideMaterial;
    std::optional<std::string> fasciaMaterial;

    bool operator==(const Canopy&) const = default;
};

// A dormer in a pitched roof of this floor's roof sections (plan format 8): a small box with its own roof and a
// window in its front, cut cleanly into the main roof. (x, y) is the middle of its front on the plan; the front
// faces down the slope of the roof plane it stands on. type is "gable" or "shed", pitch its own roof's pitch,
// width across the front, depth from the front back into the main roof. The window is windowWidth by
// windowHeight, sill windowSill above the dormer's floor line. Materials empty: wall_outside for the cheeks and
// front, the roof default for its roof.
struct Dormer {
    Id id;
    double x = 0.0;
    double y = 0.0;
    std::string type = "gable";
    double width = 1.6;
    double depth = 1.5;
    double pitch = 30.0;
    double windowWidth = 0.9;
    double windowHeight = 1.0;
    double windowSill = 0.2;
    std::optional<std::string> material;
    std::optional<std::string> roofMaterial;

    bool operator==(const Dormer&) const = default;
};

// A screen of slats standing in front of a wall (plan format 8): vertical timber battens or fins as on modern
// villas, beside a window or a glass balcony. wall is a wall of this floor and side the face it stands before.
// start and end are measured along the wall like an opening's offset; empty means from the start and to the end of
// the wall. offset is the gap from the wall face to the back of the slats. bottom and top are heights above the
// floor's level, top empty means the wall's height. Slats are slatWidth across and slatDepth out from the wall,
// gap apart, standing upright (direction "vertical") or lying level (direction "horizontal"). Material empty: the
// project's deck default, a timber look.
struct SlatScreen {
    Id id;
    Id wall;
    WallSide side = WallSide::Right;
    std::optional<double> start;
    std::optional<double> end;
    double offset = 0.1;
    double bottom = 0.0;
    std::optional<double> top;
    double slatWidth = 0.06;
    double slatDepth = 0.04;
    double gap = 0.04;
    std::string direction = "vertical";
    std::optional<std::string> material;

    bool operator==(const SlatScreen&) const = default;
};

// A strip of light along a line (plan format 8): a cove, a soffit or an overhang edge, a slab edge, or the steps
// of a stair. points is the line, at least two points, z the height above the floor's level. For kind Step,
// stair names a stair of this floor and the strip runs under the nose of every step; points is then empty.
// power is in watts per metre.
struct LightStrip {
    Id id;
    LightStripKind kind = LightStripKind::Cove;
    std::vector<PlanXY> points;
    double z = 2.9;
    std::optional<Id> stair;
    double power = 10.0;

    bool operator==(const LightStrip&) const = default;
};

// A flat: a named group of rooms on one floor behind one front door. rooms are rooms of the same floor, each in
// at most one flat. frontDoor is an opening of type door on the same floor, on a wall of one of the flat's rooms,
// opening onto a corridor room (flatProblems in Flats.h checks it). Optional: a plan without flats is unchanged.
struct Flat {
    Id id;
    std::string name;
    std::vector<Id> rooms;
    std::optional<Id> frontDoor;

    bool operator==(const Flat&) const = default;
};

// A column standing on a floor (Columns.h). shape names an entry of the column shape registry.
struct Column {
    Id id;
    double x = 0.0;
    double y = 0.0;
    std::string shape = "round";
    double width = 0.3;                // diameter or side at the foot
    std::optional<double> topWidth;    // tapering shapes only; empty is width
    std::optional<double> height;      // empty: the floor's ceiling height
    double base = 0.0;                 // height of a plinth block at the foot, 0 none
    double capital = 0.0;              // height of a capital block at the top, 0 none
    double rotation = 0.0;
    std::optional<std::string> material;
    std::optional<PartAsset> asset;    // "asset", role "column", fit Post

    bool operator==(const Column&) const = default;
};

// A pergola: posts, beams along the outline and rafters across it, open above (Pergolas.h). Edges within
// kPergolaWallReach of an outer wall face get a ledger on the wall instead of posts.
struct Pergola {
    Id id;
    std::vector<PlanXY> outline;
    double height = 2.6;               // underside of the beams above the floor's level
    std::optional<double> direction;   // rafters run along it, degrees like a roof's; empty automatic
    std::string postShape = "square";  // a column shape
    double postWidth = 0.15;
    double postSpacing = 3.0;          // most distance between posts along a free edge
    double beamDepth = 0.2;
    double beamWidth = 0.1;
    double rafterDepth = 0.15;
    double rafterWidth = 0.05;
    double rafterSpacing = 0.4;
    double slatSpacing = 0.0;          // battens across the rafters, 0 none
    std::optional<std::string> covering; // "slats" (battens) or "glass" (a pane on the rafters); empty none
    std::optional<std::string> material;
    std::optional<std::string> postMaterial;
    // "asset", role "pergola", fit Box over the outline's rectangle along the rafters (only for a rectangular
    // outline, otherwise part_asset_cannot_fit). "post_asset", role "post", fit Post at every post place.
    std::optional<PartAsset> asset;
    std::optional<PartAsset> postAsset;

    bool operator==(const Pergola&) const = default;
};

// An awning on a wall face (Awnings.h). style names an entry of the awning style registry.
struct Awning {
    Id id;
    Id wall;
    WallSide side = WallSide::Right;
    std::optional<double> start;       // along the wall like a slat screen's; empty whole wall
    std::optional<double> end;
    double height = 2.4;               // where it meets the wall, above the floor's level
    double projection = 1.2;
    double pitch = 20.0;               // degrees below level
    double valance = 0.2;              // the hanging front strip, 0 none
    std::string style = "sloped";
    std::optional<std::string> material;
    std::optional<std::string> frameMaterial;
    std::optional<PartAsset> asset;    // "asset", role "awning", fit Box over span, projection and drop

    bool operator==(const Awning&) const = default;
};

// A band or a cornice along the outside faces of a floor's walls (FacadeTrim.h). Names in files for kind:
// "band" (a string course at a height), "cornice" (at the top of the walls).
enum class BandKind { Band, Cornice };

struct FacadeBand {
    Id id;
    BandKind kind = BandKind::Band;
    std::string profile = "square";    // a trim profile id
    std::optional<double> height;      // bottom above the floor's level; empty for a cornice: the wall top
    double profileHeight = 0.2;
    double profileDepth = 0.1;
    std::vector<Id> walls;             // empty: every outside face of the floor's solid walls
    std::optional<std::string> material;
    std::optional<PartAsset> asset;    // "asset", role "band", fit Run along every straight piece of the band

    bool operator==(const FacadeBand&) const = default;
};

// A light well beside a floor below ground (BelowGround.h): an outline on that floor's plan, dug from ground level
// down to the floor's level (or depth below ground when set), with retaining walls and an optional grating on top.
struct LightWell {
    Id id;
    std::vector<PlanXY> outline;
    std::optional<double> depth;
    double wallThickness = 0.2;
    bool grating = false;
    std::optional<std::string> material;
    std::optional<PartAsset> gratingAsset; // "grating_asset", role "grating", fit Box over the well's top; needs grating

    bool operator==(const LightWell&) const = default;
};

// A bay window standing out from a wall (BayWindows.h, issue 131). shape names an entry of the bay shape registry,
// built in "canted", "box" and "bow".
struct BayWindow {
    Id id;
    Id wall;
    std::optional<WallSide> side;      // empty: the face that looks into no room
    double offset = 0.0;               // centre along the wall, like an opening's
    double width = 2.4;                // at the wall
    double projection = 0.8;
    std::string shape = "canted";
    double angle = 45.0;               // canted sides, degrees from the wall
    double base = 0.0;                 // bottom of the bay above the floor's level; above 0 is an oriel
    double sill = 0.5;                 // glass bottom above base
    double height = 1.6;               // glass height on each floor
    std::optional<Id> toFloor;         // the highest floor it runs through; empty: this floor only
    std::string roofType = "hip";      // a roof type; "flat" gives a sill top
    double roofPitch = 30.0;
    std::optional<std::string> material;
    std::optional<std::string> roofMaterial;
    std::optional<std::string> frameMaterial;
    std::optional<PartAsset> asset;    // "asset", role "bay", fit Box over the whole bay

    bool operator==(const BayWindow&) const = default;
};

// Issue 133. A hole through the floor of this floor and the slab and ceiling below, up through every floor to
// toFloor, for double height rooms and atria. A guard rail stands on every floor it opens, along the free edges.
struct FloorVoid {
    Id id;
    std::vector<PlanXY> outline;
    std::optional<Id> toFloor;         // the highest floor it runs through; empty: this floor only
    bool railing = true;
    std::string railingStyle = "glass"; // a railing style
    double railingHeight = 1.0;
    std::optional<std::string> railingMaterial;
    std::optional<std::string> glassMaterial;
    std::optional<PartAsset> postAsset;  // "post_asset", role "post", fit Post at every post place
    std::optional<PartAsset> panelAsset; // "panel_asset", role "panel", fit Panel in each gap between posts

    bool operator==(const FloorVoid&) const = default;
};

// Issue 155. A set of ceiling fixtures in one room. kind names an entry of the fixture kind registry: "downlight",
// "supply_vent", "return_vent", "linear_diffuser", "sprinkler", "smoke_detector", "access_panel". layout:
// "grid" (spacing apart, edgeOffset from the walls), "edge" (along the walls edgeOffset in, spacing apart),
// "count" (count spread evenly), "point" (one at at).
struct FixtureSet {
    Id id;
    Id room;
    std::string kind = "downlight";
    std::string layout = "grid";
    double spacing = 1.2;
    int count = 4;
    double edgeOffset = 0.6;
    std::optional<PlanXY> at;
    double rotation = 0.0;
    std::optional<double> power;       // downlights: watts each; empty: the kind's default
    std::optional<std::string> material;
    std::optional<PartAsset> asset;    // "asset", role "fixture", fit Box at every fixture

    bool operator==(const FixtureSet&) const = default;
};

// Where a decal sticks (issue 125, plan format 15). Names in files: "wall", "floor", "ceiling".
enum class DecalSurface { Wall, Floor, Ceiling };

// Issue 125 (plan format 15). A decal: a stain, crack, leak or mark laid on a surface as cheap detail. decal is an id of
// the decal library (names an entry of the decal catalog, which Plynth does not check, like a material id). x and y
// are where its centre is on the plan; z is its centre's height above the floor's level for a wall decal and is 0 on
// a floor or a ceiling. A wall decal names its wall and the side it is on (WallSide, as seen on the plan), a floor or
// ceiling decal names neither. width and height are in metres on the surface, rotation turns it in the surface's
// plane in degrees from 0 up to 360. A catalog asset may replace the decal (role "decal", fit Box, PartAssets.h) with
// Plynth's decal as the fallback.
struct Decal {
    Id id;
    std::string decal;
    DecalSurface surface = DecalSurface::Wall;
    std::optional<Id> wall;           // "wall", wall decals only
    std::optional<WallSide> side;     // "side", wall decals only
    double x = 0.0;
    double y = 0.0;
    double z = 1.0;
    double width = 0.5;
    double height = 0.5;
    double rotation = 0.0;
    std::optional<PartAsset> asset;   // "asset"
    // "style", plan format 16 (issue 126): the id of the style that laid this decal, so applying another style can take
    // it away again. Empty for a decal the user placed; written only when set.
    std::optional<std::string> style;

    bool operator==(const Decal&) const = default;
};

// A hole through a shell, on its surface at angle degrees round the shell's centre. angle runs from 0 up
// to 360, 0 toward plan +x and growing toward plan +y. width, height and sill are in metres, sill above the floor.
struct ShellOpening {
    Id id;
    OpeningType type = OpeningType::Door;
    std::string shape = "rectangle";
    double angle = 0.0;
    double width = kDefaultOpeningWidth;
    double height = kDefaultOpeningHeight;
    double sill = 0.0;

    bool operator==(const ShellOpening&) const = default;
};

// Issue 141 (plan format 15). A shell building: one curved surface that is wall and roof together, standing on the
// outline. type names an entry of the shell type registry ("vault", "dome", "hyperbolic" and others; it is only a
// well formed name here and the build reports one that is not registered). outline is the foot of the shell, at
// least three points; rise is the height of its top above the floor's level and thickness the thickness of the
// surface, both in metres. openings are cut through it. The shell is part of the building's shell, so it has no asset swap.
struct Shell {
    Id id;
    std::string type = "dome";
    std::vector<PlanXY> outline;
    double rise = 3.0;
    double thickness = 0.3;
    std::optional<std::string> material;
    std::vector<ShellOpening> openings;

    bool operator==(const Shell&) const = default;
};

// One storey. image is a path in UTF-8 with forward slashes, relative to the project folder
// (for example "plans/floor1.png"). It may be absolute only in memory, before the project is first saved.
// slabThickness is the slab between this floor's ceiling and the next floor (or the roof): the next floor's
// level is this floor's level plus ceilingHeight plus slabThickness (floorElevations in BuildGeometry.h).
struct Floor {
    Id id;
    std::string name;
    std::optional<std::string> image;
    double ceilingHeight = kDefaultCeilingHeight;
    std::vector<Point> points;
    std::vector<Wall> walls;
    std::vector<Room> rooms;
    std::vector<Opening> openings;
    std::vector<Item> items;
    double slabThickness = kDefaultSlabThickness;
    ImageOffset imageOffset;
    std::vector<Stair> stairs;
    std::vector<LightMarker> lights;
    // Plan format 8.
    std::vector<Deck> decks;
    std::vector<Railing> railings;
    std::vector<Canopy> canopies;
    std::vector<Dormer> dormers;
    std::vector<LightStrip> lightStrips;
    std::vector<SlatScreen> slatScreens; // written to the file only when there are some
    std::vector<Flat> flats;             // written to the file only when there are some
    // Plan 0.4.0, each written to the file only when not empty.
    std::vector<Column> columns;         // "columns"
    std::vector<Pergola> pergolas;       // "pergolas"
    std::vector<Awning> awnings;         // "awnings"
    std::vector<FacadeBand> bands;       // "bands"
    std::vector<LightWell> lightWells;   // "light_wells"
    // Plan format 12.
    std::vector<BayWindow> bayWindows;   // "bay_windows"
    // Plan 0.4.3, each written only when not empty.
    std::vector<FloorVoid> voids;         // "voids"
    std::vector<FixtureSet> fixtures;     // "ceiling_fixtures"
    // Plan format 15, each written only when not at its default or not empty.
    std::vector<Decal> decals;            // "decals"
    std::vector<Shell> shells;            // "shells"
    // Doors between rooms at different levels (Room::levelOffset) get steps. False leaves them without steps.
    bool stepsAtDoors = true;             // "steps_at_doors", written only when false

    bool operator==(const Floor&) const = default;
};

// The kinds of site boundary. Names in files: "fence" (posts and rails in a railing style), "wall" (a solid
// boundary wall).
enum class BoundaryKind { Fence, Wall };

// A gate in a site boundary. offset is measured along the boundary's line from its first point to the gate's
// centre, width along the same line.
struct Gate {
    Id id;
    double offset = 0.0;
    double width = 1.0;
    bool sliding = false;
    std::optional<std::string> material;

    bool operator==(const Gate&) const = default;
};

// A fence or boundary wall drawn round the site. Its line is drawn like a railing's. style is a railing style
// for a fence and is not used for a wall. Material empty: the project's fence or boundary_wall default.
struct SiteBoundary {
    Id id;
    BoundaryKind kind = BoundaryKind::Fence;
    std::vector<PlanXY> points;
    bool closed = false;
    double height = 1.2;
    double thickness = 0.1;
    std::string style = "posts_rails";
    std::optional<std::string> material;
    std::vector<Gate> gates;

    bool operator==(const SiteBoundary&) const = default;
};

// The kinds of flat site surface. Names in files: "path", "driveway", "paving", "lawn".
enum class SiteSurfaceKind { Path, Driveway, Paving, Lawn };

// A flat surface laid on the ground: an outline drawn like a deck's, thickness above the ground. Material empty:
// the project's paving default, or ground for a lawn.
struct SiteSurface {
    Id id;
    SiteSurfaceKind kind = SiteSurfaceKind::Path;
    std::vector<PlanXY> outline;
    double thickness = 0.05;
    std::optional<std::string> material;

    bool operator==(const SiteSurface&) const = default;
};

// The ground plane round the building: a rectangle reaching margin metres past everything built, cut round the
// floors below ground level. Material empty: the project's ground default.
struct SiteGround {
    bool enabled = false;
    double margin = 10.0;
    std::optional<std::string> material;

    bool operator==(const SiteGround&) const = default;
};

// Everything round the building (plan format 8), on the plan of the ground floor and at ground level.
struct Site {
    SiteGround ground;
    std::vector<SiteBoundary> boundaries;
    std::vector<SiteSurface> surfaces;

    bool operator==(const Site&) const = default;
};

// The plinth or foundation band at the bottom of the outer walls of the ground floor (plan format 8): height
// above ground level, stepOut how far it stands out from the outer wall faces. Material empty: the project's
// foundation default.
struct Foundation {
    bool enabled = false;
    double height = 0.45;
    double stepOut = 0.03;
    std::optional<std::string> material;

    bool operator==(const Foundation&) const = default;
};

// Settings for one roof section that differ from the plan's default. Roof sections are not drawn: they are
// worked out from the floors (roofAreas in Roofs.h), so an entry is tied to the section of its floor whose
// area holds the anchor point (x, y). An entry whose anchor lies in no section any more is kept and reported
// as unused. material is the catalog id of the roof covering; empty uses the project's roof or flat_roof
// default.
struct RoofSection {
    Id id;
    Id floor;
    double x = 0.0;
    double y = 0.0;
    RoofSettings settings;
    std::optional<std::string> material;

    bool operator==(const RoofSection&) const = default;
};

// What a stair core is. Names in files: "stair" (written as nothing), "lift".
enum class CoreKind { Stair, Lift };

// A stair core: walls round a stair that run through a range of floors, with a door on each floor and one shaft
// cut through every slab in the range (StairCores.h). outline is a simple polygon in plan metres, at least three
// points, the first not repeated, along the centre line of the walls. fromFloor and toFloor are floor ids, the
// range is inclusive and fromFloor is the lower one. The walls are made at build time and are not part of any
// floor. material is the catalog id of the wall faces, empty for the project's wall default. The door is cut in
// the outline edge from point doorEdge to the next point, in its middle, on every floor of the range.
struct StairCore {
    Id id;
    std::vector<PlanXY> outline;
    Id fromFloor;
    Id toFloor;
    double thickness = kDefaultWallThickness;
    std::optional<std::string> material;
    int doorEdge = 0;
    double doorWidth = 0.9;
    double doorHeight = 2.1;
    // Plan format 12, written only for a lift (issue 112). pitDepth goes below the lowest floor's level, overrun above
    // the highest floor's ceiling through its roof, car puts a lift car at the lowest floor.
    CoreKind kind = CoreKind::Stair;   // "kind"
    double pitDepth = 1.2;             // "pit_depth"
    double overrun = 1.0;              // "overrun"
    bool car = true;                   // "car"
    std::optional<PartAsset> liftDoorAsset; // "lift_door_asset", role "lift_door", fit Box in each floor's door
    std::optional<PartAsset> carAsset;      // "car_asset", role "car", fit Box inside the shaft

    bool operator==(const StairCore&) const = default;
};

// A projecting frame on a span of a wall over a range of floors (FacadeTrim.h, issue 128): one deep box, open in
// the middle, standing out from one face of the wall. wall is a wall of fromFloor that gives the face and the span:
// start and end are metres along its centre line. The frame reaches from the level of fromFloor to the top of
// the slab of toFloor (the level of the floor above it), so it joins the slabs it passes. depth is how far it
// stands out from the face, thickness the width of each side seen from the front. top and bottom say whether the
// top and bottom sides are there. Optional, written to the file only when there are some.
struct FacadeFrame {
    Id id;
    Id wall;
    double start = 0.0;
    double end = 1.0;
    std::optional<WallSide> side;      // empty: the face that looks into no room
    Id fromFloor;
    Id toFloor;
    double depth = 0.6;
    double thickness = 0.3;
    bool top = true;
    bool bottom = true;
    std::optional<std::string> material;
    std::optional<PartAsset> asset;    // "asset", role "frame", fit Box

    bool operator==(const FacadeFrame&) const = default;
};

// A ruined version of the whole building, the same each time for the same seed (Ruins.h, issue 113).
struct Ruin {
    int seed = 1;
    double amount = 0.5;               // 0.05 to 1
    bool roofs = true;                 // roofs and slabs broken too
    bool glass = true;                 // glass and doors left out
    bool rubble = true;
    std::optional<PartAsset> rubbleAsset; // "rubble_asset", role "rubble", fit Scatter at every heap

    bool operator==(const Ruin&) const = default;
};

// A texture placement change on one surface (SurfaceUvs.h, issue 148), named by its part slot (PartSlots.h, for
// example "Wall_w3_Left" or "Floor_r2") so it survives rebuilds as the slot names do. Offsets are in metres along
// the surface's U and V, rotation in degrees, tileSize is metres per repeat (empty: the material's).
struct SurfaceUv {
    std::string slot;
    double offsetU = 0.0;
    double offsetV = 0.0;
    double rotation = 0.0;
    std::optional<double> tileSize;

    bool operator==(const SurfaceUv&) const = default;
};

// Architectural details (issue 298, plan format 18, ArchDetails.h): parapet copings, slab edge bands, the catalog
// assets that replace Plynth's trim and details, and which room types get skirting and cornices. Written as the plan's
// "details" only when it is not the default.

// A coping on top of every flat roof parapet: thickness tall, overhang past each face of the parapet. Off in a plan
// that does not say, so older plans build as before; a new project turns it on (NewProject.h).
struct CopingDetail {
    bool enabled = false;
    double thickness = kCopingThickness;
    double overhang = kCopingOverhang;
    std::optional<std::string> material; // empty: the project's outside wall material

    bool operator==(const CopingDetail&) const = default;
};

// A band round the outside walls at every floor line above the lowest floor, over the slab's edge. profile names a
// trim profile (TrimProfiles.h).
struct SlabEdgeDetail {
    bool enabled = false;
    std::string profile = "slab_edge";
    double height = kSlabEdgeHeight;
    double depth = kSlabEdgeDepth;
    std::optional<std::string> material; // empty: the project's outside wall material

    bool operator==(const SlabEdgeDetail&) const = default;
};

// Skirting and cornices in the rooms of one room type, over the built-in rule for that type (ArchDetails.h). Empty
// keeps the built-in rule.
struct RoomTypeTrim {
    std::string roomType;
    std::optional<bool> skirting;
    std::optional<bool> cornice;

    bool operator==(const RoomTypeTrim&) const = default;
};

struct PlanDetails {
    CopingDetail coping;                    // "coping"
    SlabEdgeDetail slabEdge;                // "slab_edge"
    // "assets": the catalog asset for each detail role of the part "details" (PartAssets.h). Empty: Plynth's own.
    std::optional<PartAsset> skirtingAsset; // "skirting", fit Run along every straight piece
    std::optional<PartAsset> corniceAsset;  // "cornice", fit Run
    std::optional<PartAsset> casingAsset;   // "casing", fit Box round the casing of each door face
    std::optional<PartAsset> sillAsset;     // "sill", fit Run
    std::optional<PartAsset> copingAsset;   // "coping", fit Run along every parapet side
    std::optional<PartAsset> slabEdgeAsset; // "slab_edge", fit Run
    std::vector<RoomTypeTrim> roomTypes;    // "room_types", each room type once

    bool operator==(const PlanDetails&) const = default;
};

// Everything the user marks on the plan. Saved as plan.json. Floors are listed from the lowest up.
// roof is the default for every roof section without an entry of its own in roofSections.
// groundFloor (plan format 8) is the floor at ground level; floors below it in plan order lie below the ground,
// each one floor rise lower than the floor above it (Storeys.h). Empty: the lowest floor is at ground level.
struct Plan {
    Scale scale;
    std::vector<Floor> floors;
    RoofSettings roof;
    std::vector<RoofSection> roofSections;
    std::optional<Id> groundFloor;
    Site site;
    Foundation foundation;
    // Optional: written to the file only when there are some. A plan without cores builds as before.
    std::vector<StairCore> stairCores;
    // Optional like stairCores: projecting frames over a range of floors.
    std::vector<FacadeFrame> frames;
    // Plan format 12, each written only when set or not empty.
    std::optional<Ruin> ruin;              // "ruin"
    std::vector<SurfaceUv> surfaceUvs;     // "surface_uvs", sorted by slot, each slot once
    // Plan 0.4.3, written only when set.
    std::optional<std::string> interiorStyle; // "interior_style": the style last applied to the whole building
    // Plan format 18, written only when not the default.
    PlanDetails details;                      // "details"
    // Plan format 18, written only when set. The light scene the build and the exports use (LightPlan.h): every
    // light takes its level in that scene. Empty: every light at full, as before.
    std::optional<std::string> lightScene; // "light_scene"

    bool operator==(const Plan&) const = default;
};

// Makes a plan with one empty floor "f1" named "Floor 1", no image and no scale.
Plan makeEmptyPlan();

// Finds a floor by its id. Null when there is none.
Floor* findFloor(Plan& plan, std::string_view floorId);
const Floor* findFloor(const Plan& plan, std::string_view floorId);

// Finds the floor that holds the point, wall, room, opening, item, stair or light with this id, and from plan
// format 8 the cladding zone, deck, railing, canopy, dormer, light strip or slat screen. Null when there is none.
Floor* findFloorContaining(Plan& plan, std::string_view objectId);
const Floor* findFloorContaining(const Plan& plan, std::string_view objectId);

// Where a floor is in plan order, from 0 at the lowest. Empty when there is no floor with this id.
std::optional<std::size_t> floorIndex(const Plan& plan, std::string_view floorId);

// The floor right above or below one, in plan order. Null for the top or the lowest floor, or an unknown id.
const Floor* floorAbove(const Plan& plan, std::string_view floorId);
const Floor* floorBelow(const Plan& plan, std::string_view floorId);

// Finds a roof section entry by its id. Null when there is none.
RoofSection* findRoofSection(Plan& plan, std::string_view id);
const RoofSection* findRoofSection(const Plan& plan, std::string_view id);

// Finds a stair core by its id. Null when there is none.
StairCore* findStairCore(Plan& plan, std::string_view id);
const StairCore* findStairCore(const Plan& plan, std::string_view id);

// Finds a projecting frame by its id. Null when there is none.
FacadeFrame* findFrame(Plan& plan, std::string_view id);
const FacadeFrame* findFrame(const Plan& plan, std::string_view id);

// Finds a bay window on a floor by its id. Null when there is none.
BayWindow* findBayWindow(Floor& floor, std::string_view id);
const BayWindow* findBayWindow(const Floor& floor, std::string_view id);

// Finds a floor void or a ceiling fixture set on a floor by its id. Null when there is none.
FloorVoid* findFloorVoid(Floor& floor, std::string_view id);
const FloorVoid* findFloorVoid(const Floor& floor, std::string_view id);
FixtureSet* findFixtureSet(Floor& floor, std::string_view id);
const FixtureSet* findFixtureSet(const Floor& floor, std::string_view id);

// Find a decal or a shell on a floor by its id. Null when there is none. A shell's openings are inside the shell.
Decal* findDecal(Floor& floor, std::string_view id);
const Decal* findDecal(const Floor& floor, std::string_view id);
Shell* findShell(Floor& floor, std::string_view id);
const Shell* findShell(const Floor& floor, std::string_view id);

// Find one object on a floor by its id. Null when there is none.
Point* findPoint(Floor& floor, std::string_view id);
const Point* findPoint(const Floor& floor, std::string_view id);
Wall* findWall(Floor& floor, std::string_view id);
const Wall* findWall(const Floor& floor, std::string_view id);
// The id of the first wall in plan order, on the first floor that has one. Empty when the plan has no wall.
Id firstWallId(const Plan& plan);
Room* findRoom(Floor& floor, std::string_view id);
const Room* findRoom(const Floor& floor, std::string_view id);
Opening* findOpening(Floor& floor, std::string_view id);
const Opening* findOpening(const Floor& floor, std::string_view id);
Item* findItem(Floor& floor, std::string_view id);
const Item* findItem(const Floor& floor, std::string_view id);
Stair* findStair(Floor& floor, std::string_view id);
const Stair* findStair(const Floor& floor, std::string_view id);
LightMarker* findLight(Floor& floor, std::string_view id);
const LightMarker* findLight(const Floor& floor, std::string_view id);

// Says whether any floor, object, roof section entry or site object in the plan already uses this id.
bool idInUse(const Plan& plan, std::string_view id);

// Makes an id that no floor, object or roof section of the plan has: the prefix, a digit, then seven characters
// of kIdAlphabet with at least one letter, for example "i7k3q9xm2", drawn at random and again while in use.
// Removed ids are not remembered: a new id matches one only by chance, about once in 343 billion. When
// kMaxIdDraws tries were all in use, which a working source never gives, it is the prefix and one more than the
// highest number present, counting on while that is in use.
Id newId(const Plan& plan, std::string_view prefix);

// Says whether text is a well formed id.
bool isValidId(std::string_view id);

// Checks every rule of the plan format and returns the first problem found, with where set to a JSON
// pointer such as "/floors/0/walls/1/to". Rules: at least one floor, ids well formed and unique across the
// plan, walls join two different points of their own floor, rooms list walls of their own floor,
// openings sit on a wall of their own floor, all numbers finite, thickness, width, height, ceiling height
// and pixels per metre above zero, corner radius, offset and sill zero or more, wall height above zero when set.
// Items: asset a well formed name, room and wall (when set) a room and a wall of their own floor, z zero or
// more, rotation from 0 up to 360, every size above zero. Whether an item fits its room or overlaps anything
// is not part of the format; itemProblems in Items.h reports that. A generator item instead has an empty
// asset, a generator name that is a well formed lower case name (letters a to z, digits and "_", starting with
// a letter, at most 64), parameter ids of the same form, each once and sorted, and finite numbers. Whether the
// generator exists or its values fit its declaration is not part of the format either.
// Floors (format 5): slab thickness from kMinSlabThickness to kMaxSlabThickness, image offset finite.
// Stairs: type a well formed name (registered or not, like opening shapes), width from kMinStairWidth to
// kMaxStairWidth (Stairs.h), rotation from 0 up to 360, material well formed when set. Whether a stair has a
// floor above and fits is not part of the format; stairProblems in Stairs.h reports that.
// Roof settings (the default and each entry): type a well formed name, pitch from 0 to kMaxRoofPitch, overhang
// from 0 to kMaxRoofOverhang, parapet from 0 to kMaxParapet (Roofs.h), direction from 0 up to 360 when set.
// Roof section entries: floor a floor of the plan, anchor finite, material well formed when set.
// Lights (format 7): x and y finite, z from 0 to the floor's ceiling height, room (when set) a room of their
// own floor.
// Whether an opening fits its wall, and whether its shape is registered, is not part of the format: commands
// refuse openings that do not fit (checkOpeningFit in Openings.h), and openingProblems lists the ones that
// stopped fitting after a wall changed. So a file from another machine with a custom shape still loads.
// Format 8: every number finite. Cladding: start below end, bottom below top, both from 0, depth from 0.005 to
// 0.2, material a well formed name. Opening fill well formed when set. Item on: an item of the same floor, not
// the item itself, no loop of items standing on each other, and never set together with wall. Stair rise from
// 0.1 to 6 when set. Roof settings: secondPitch from 0 to kMaxRoofPitch, breakRatio from 0.1 to 0.9,
// ridgeOffset from -0.45 to 0.45, rise from 0.1 to 10. Decks, canopies and site surfaces: an outline of at
// least three points with an area above 0.01 square metres; deck top from 0 to 10 and thickness from 0.05 to 1;
// canopy height from 1 to 20 and thickness from 0.05 to 1. Railings and boundaries: at least two points,
// height from 0.3 to 3 (boundaries 0.3 to 4), thickness from 0.02 to 1, style well formed; a railing host is a
// deck of the same floor and its base from 0 to 20; a site surface thickness from 0 to 0.5; a gate's centre lies
// on its boundary's line (offset from 0 to the line's length) with width from 0.5 to 6. Dormers: type well
// formed, width and depth from 0.5 to 6, pitch from kMinPitchedRoofPitch to kMaxRoofPitch, the window from
// 0.2 m on each side and inside the front. Light strips: at least two points except kind step, which needs a
// stair of the same floor; z from 0 to the floor's ceiling height; power from 0 to 200. Slat screens: checkSlatScreenValues (SlatScreens.h); the wall may be gone, the build reports it. groundFloor a floor of
// the plan when set. Site ground margin from 0 to 500; foundation height from 0.05 to 2 and stepOut from 0 to
// 0.3. Whether an outline crosses itself, a railing or deck fits, a dormer lies on a pitched roof, or a fill,
// railing style or roof type is registered is not part of the format; the build reports it.
// Format 9: opening fit any of the four, repeat only on a window; trim casingProfile a well formed lower case name
// when set; depth finite and from -kMaxOpeningDepth to kMaxOpeningDepth when set. Item materials: slot 1 to
// kMaxItemSlotLength characters with no control characters, sorted and each once, material a well formed name;
// hiddenParts well formed lower case names, sorted and each once; both empty on a generator item. Railing
// postAsset and panelAsset well formed names when set. Whether a slot or part is in the asset, or an asset is in
// the library, is not part of the format; the build reports it.
// Stair asset (format 9): id a well formed name; size sides finite and above 0; top finite, above 0 and at most
// size.height; materials and hiddenParts by the rules of an item's; no asset on a ramp.
// Plan format 12: every PartAsset by checkPartAssetValues; the curtain grid, bay windows, lift fields, ruin and
// surface placements by the check*Values of their own headers (CurtainWalls.h, BayWindows.h, StairCores.h, Ruins.h,
// SurfaceUvs.h).
// Plan 0.4.3: half-timber, log walls, false ceilings, floor voids, fixture sets, roof coverings, exposed rafters and
// the eave lift by the check*Values of their own headers, every new PartAsset by checkPartAssetValues, the interior
// style ids well formed names. Log settings are allowed only on a log wall.
// Plan format 15: the shape fields by the checks of PlanShapes.h (room level offset, wall lean and batter, jali fill,
// decals, shells and their openings), every new PartAsset by checkPartAssetValues, and the ids of decals, shells and
// shell openings unique across the plan. A decal whose wall is gone is allowed: the build reports it.
// Plan format 18: the details by checkPlanDetails (ArchDetails.h).
Status checkPlan(const Plan& plan);

// Checks one part asset: id well formed, size sides finite and above 0, materials and hiddenParts by the rules of an
// item's. path is the JSON pointer of the asset, put into the problem's where.
Status checkPartAssetValues(const PartAsset& asset, const std::string& path);

// Find one plan format 8 object on a floor by its id. Null when there is none.
Deck* findDeck(Floor& floor, std::string_view id);
const Deck* findDeck(const Floor& floor, std::string_view id);
Railing* findRailing(Floor& floor, std::string_view id);
const Railing* findRailing(const Floor& floor, std::string_view id);
Canopy* findCanopy(Floor& floor, std::string_view id);
const Canopy* findCanopy(const Floor& floor, std::string_view id);
Dormer* findDormer(Floor& floor, std::string_view id);
const Dormer* findDormer(const Floor& floor, std::string_view id);
LightStrip* findLightStrip(Floor& floor, std::string_view id);
const LightStrip* findLightStrip(const Floor& floor, std::string_view id);
SlatScreen* findSlatScreen(Floor& floor, std::string_view id);
const SlatScreen* findSlatScreen(const Floor& floor, std::string_view id);
Flat* findFlat(Floor& floor, std::string_view id);
const Flat* findFlat(const Floor& floor, std::string_view id);
Column* findColumn(Floor& floor, std::string_view id);
const Column* findColumn(const Floor& floor, std::string_view id);
Pergola* findPergola(Floor& floor, std::string_view id);
const Pergola* findPergola(const Floor& floor, std::string_view id);
Awning* findAwning(Floor& floor, std::string_view id);
const Awning* findAwning(const Floor& floor, std::string_view id);
FacadeBand* findBand(Floor& floor, std::string_view id);
const FacadeBand* findBand(const Floor& floor, std::string_view id);
LightWell* findLightWell(Floor& floor, std::string_view id);
const LightWell* findLightWell(const Floor& floor, std::string_view id);

// Finds a cladding zone by its id, with the wall that holds it. Null when there is none.
CladdingZone* findCladding(Floor& floor, std::string_view id, Wall** wall = nullptr);
const CladdingZone* findCladding(const Floor& floor, std::string_view id, const Wall** wall = nullptr);

// Find a site boundary, a gate (with its boundary) or a site surface by its id. Null when there is none.
SiteBoundary* findBoundary(Plan& plan, std::string_view id);
const SiteBoundary* findBoundary(const Plan& plan, std::string_view id);
Gate* findGate(Plan& plan, std::string_view id, SiteBoundary** boundary = nullptr);
const Gate* findGate(const Plan& plan, std::string_view id, const SiteBoundary** boundary = nullptr);
SiteSurface* findSiteSurface(Plan& plan, std::string_view id);
const SiteSurface* findSiteSurface(const Plan& plan, std::string_view id);

// The floor at ground level: Plan::groundFloor when set, otherwise the lowest floor.
const Floor& groundLevelFloor(const Plan& plan);

// The names used in files for the format 8 kinds, and the kind for a name. Empty for an unknown name.
std::string_view boundaryKindName(BoundaryKind kind);
std::optional<BoundaryKind> boundaryKindFromName(std::string_view name);
std::string_view siteSurfaceKindName(SiteSurfaceKind kind);
std::optional<SiteSurfaceKind> siteSurfaceKindFromName(std::string_view name);

// The name used in files for an opening type: "door", "window" or "plain".
std::string_view openingTypeName(OpeningType type);

// The opening type for a name used in files. Empty when the name is unknown.
std::optional<OpeningType> openingTypeFromName(std::string_view name);

// The name used in files for a wall side: "left" or "right".
std::string_view wallSideName(WallSide side);

// The wall side for a name used in files. Empty when the name is unknown.
std::optional<WallSide> wallSideFromName(std::string_view name);

// The other side of a wall.
WallSide otherSide(WallSide side);

// The name used in files for a hinge end: "start" or "end".
std::string_view hingeEndName(HingeEnd end);

// The hinge end for a name used in files. Empty when the name is unknown.
std::optional<HingeEnd> hingeEndFromName(std::string_view name);

// The other end of an opening.
HingeEnd otherEnd(HingeEnd end);

// The name used in files for a stair turn: "left" or "right".
std::string_view stairTurnName(StairTurn turn);

// The stair turn for a name used in files. Empty when the name is unknown.
std::optional<StairTurn> stairTurnFromName(std::string_view name);

// The names used in files for a wall kind and a band kind, and the kind for a name. Empty for an unknown name.
std::string_view wallKindName(WallKind kind);
std::optional<WallKind> wallKindFromName(std::string_view name);

// The names used in files for a core kind, and the kind for a name. Empty for an unknown name.
std::string_view coreKindName(CoreKind kind);
std::optional<CoreKind> coreKindFromName(std::string_view name);
std::string_view bandKindName(BandKind kind);
std::optional<BandKind> bandKindFromName(std::string_view name);

// The name used in files for an opening fit, and the fit for a name. Empty for an unknown name.
std::string_view openingFitName(OpeningFit fit);
std::optional<OpeningFit> openingFitFromName(std::string_view name);

// The names used in files for a decal surface, and the surface for a name. Empty for an unknown name.
std::string_view decalSurfaceName(DecalSurface surface);
std::optional<DecalSurface> decalSurfaceFromName(std::string_view name);

}
