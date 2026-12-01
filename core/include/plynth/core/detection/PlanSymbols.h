#pragma once

#include "../Geometry.h"
#include "../Plan.h"
#include "../Status.h"
#include "Detection.h"
#include "GrayImage.h"

#include <cstddef>
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Symbol detection finds drawn symbols in a plan image and returns them as optional proposals: furniture (bed,
// sofa, table with chairs, toilet, basin, bath, shower, kitchen counter, stove, fridge, and plain footprints for
// closed shapes inside rooms that match nothing), railings (thin lines along open edges of balconies and decks)
// and stairs (evenly spaced treads). It is classic image processing: ink is split into thick strokes (walls) and
// thin strokes, the thin strokes are grouped, and each group is matched against the built-in symbol set. Nothing
// is learned.
//
// Like wall proposals, these are not part of the plan. They are listed, edited if the user wishes, and then
// accepted with ApplySymbolsCommand (commands/SymbolCommands.h), which uses the same commands as placing by hand.
// A detected result measures positions in metres from the image's top left corner. symbolsOnPlan gives the same
// proposals in plan coordinates, and markExistingSymbols compares them with the floor.

inline constexpr double kDefaultSymbolMinScore = 0.55;
inline constexpr double kDefaultDetectedRailingHeight = 1.0;
inline constexpr std::string_view kFootprintKind = "footprint"; // a closed shape that matched no symbol

// Settings that steer symbol detection.
struct SymbolParams {
    bool furniture = true;      // propose furniture from the symbol set
    bool footprints = true;     // also propose closed shapes inside rooms that match no symbol
    bool railings = true;
    bool stairs = true;
    // Same meaning as in DetectionParams: from 0 to 1, higher counts lighter grey as ink.
    double sensitivity = kDefaultDetectionSensitivity;
    // Dark strokes at least this thick are walls and are left out. Thinner strokes are symbols.
    double minWallThickness = kDefaultMinWallThickness;
    // From 0 to 1. A symbol is proposed only when it matches at least this well.
    double minScore = kDefaultSymbolMinScore;
    // The height proposed railings get, in metres.
    double railingHeight = kDefaultDetectedRailingHeight;
    // Room outlines in metres from the image's corner, used to keep footprints inside rooms and railings
    // outside them. Empty: the straight wall detector finds the rooms first.
    std::vector<std::vector<Vec2>> roomRings;

    bool operator==(const SymbolParams&) const = default;
};

// InvalidValue when a number is not finite, minWallThickness is not above zero, railingHeight is outside 0.3 to
// 3 metres, or sensitivity or minScore is outside 0 to 1.
Status checkSymbolParams(const SymbolParams& params);

// A proposed piece of furniture: a marker with a size and a direction. It is edited like any item.
struct ProposedFurniture {
    std::string kind;        // "bed", "sofa", "table", "toilet", "basin", "bath", "shower", "kitchen_counter",
                             // "stove", "fridge", or kFootprintKind
    std::string symbol;      // id of the symbol set entry it matched; empty for a footprint
    Vec2 centre;             // metres
    double width = 0.0;      // across the item, at rotation 0 along x (as ItemSize::width)
    double depth = 0.0;      // front to back, at rotation 0 along y
    double height = 0.0;     // a typical height for the kind; the asset's own height is used when it has one
    double rotation = 0.0;   // degrees from 0 up to 360, as Item::rotation: the front faces +y turned clockwise
    double score = 0.0;      // from 0 to 1
    // The library asset picked for it (assignSymbolAssets in catalog/SymbolAssets.h); empty when the library has
    // none of that kind. The size above is then the asset's size.
    std::string asset;
    bool accepted = true;    // the user may untick it; ApplySymbolsCommand skips unticked proposals
    ProposalState state = ProposalState::New;

    bool operator==(const ProposedFurniture&) const = default;
};

// A proposed railing line. points are in order along the line; the style is a railing style id.
struct ProposedRailing {
    std::vector<Vec2> points;
    bool closed = false;
    double height = kDefaultDetectedRailingHeight;
    std::string style = "posts_rails";
    double score = 0.0;
    bool doubleLine = false; // drawn as two parallel lines
    bool dashed = false;     // drawn with gaps
    bool posts = false;      // drawn with post marks along it
    bool accepted = true;
    ProposalState state = ProposalState::New;

    bool operator==(const ProposedRailing&) const = default;
};

// A proposed stair: where its bottom step starts, which way it climbs and how wide it is. It becomes a straight
// stair; the type, turn and rise are the user's to set.
struct ProposedStair {
    Vec2 start;               // middle of the front edge of the bottom step, as Stair::x and y
    double rotation = 0.0;    // degrees, as Stair::rotation: the climb is +y turned clockwise
    double width = 0.0;       // metres
    double length = 0.0;      // metres from the bottom edge to the top edge of the treads seen
    int treads = 0;           // tread lines seen
    double going = 0.0;       // metres between tread lines
    bool arrow = false;       // an arrow was drawn
    bool directionKnown = false; // the climb direction came from an arrow; otherwise it is a guess to check
    double score = 0.0;
    bool accepted = true;
    ProposalState state = ProposalState::New;

    bool operator==(const ProposedStair&) const = default;
};

// Everything one symbol detection run found. Valid results have finite numbers, sizes above zero and at least two
// points in each railing.
struct SymbolProposals {
    Status status;
    bool cancelled = false; // stopped early; the lists are then empty
    double pixelsPerMetre = 0.0;
    int imageWidth = 0;
    int imageHeight = 0;
    SymbolParams params;
    std::vector<ProposedFurniture> furniture;
    std::vector<ProposedRailing> railings;
    std::vector<ProposedStair> stairs;
    double elapsedMs = 0.0;
};

// Finds symbols in the image. The params are checked first (InvalidValue), the scale must be finite and above
// zero, and the image must not be empty (ImageError). A stop asked for gives an ok status with cancelled set.
// Safe to call from several threads at once. Never changes a plan.
SymbolProposals detectSymbols(const GrayImage& image, double pixelsPerMetre, const SymbolParams& params,
                              std::stop_token stop = {});

// Checks the rules of a valid result. InvalidValue naming the first broken rule.
Status checkSymbolProposals(const SymbolProposals& proposals);

// A copy in plan coordinates: every position moved by the floor's image offset, as imageToPlan does. The only
// place this shift is worked out for symbols. Give it a detected result, never one it has already moved.
SymbolProposals symbolsOnPlan(const Floor& floor, SymbolProposals detected);

// Sets the state of every proposal against what the floor has now. The proposals are in plan coordinates.
// Furniture is Existing when an item of the floor has its centre within 0.25 m. A railing is Existing when
// points along it, every 0.1 m, are all within 0.15 m of one railing of the floor. A stair is Existing when a
// stair of the floor starts within 0.5 m of it. Overlaps is not used.
void markExistingSymbols(const Floor& floor, SymbolProposals& proposals);

// How many proposals of each kind there are, for the app panel and the CLI answer.
struct SymbolCounts {
    std::size_t furniture = 0;
    std::size_t newFurniture = 0;
    std::size_t footprints = 0;
    std::size_t furnitureWithAsset = 0; // new, accepted and with a library asset
    std::size_t railings = 0;
    std::size_t newRailings = 0;
    std::size_t stairs = 0;
    std::size_t newStairs = 0;

    bool operator==(const SymbolCounts&) const = default;
};

SymbolCounts countSymbols(const SymbolProposals& proposals);

// The drawing surface a symbol draws itself on. Coordinates run from 0 to 1 across the symbol's width (x, from
// its left to its right as seen from behind it) and from 0 at its back to 1 at its front (y). The drawing is
// stretched to the real size, so give it as if the item were a square. Lines are one stroke wide.
class SymbolCanvas {
public:
    virtual ~SymbolCanvas() = default;
    virtual void line(double x0, double y0, double x1, double y1) = 0;
    // An outline of the box from (x, y) with the given width and depth.
    virtual void box(double x, double y, double width, double depth) = 0;
    // An outline of the ellipse with this centre and these radii.
    virtual void ellipse(double cx, double cy, double rx, double ry) = 0;
};

// One symbol of the built-in set. Symbols are registry entries: each lives in a file in
// core/src/detection/detectors/ and registers itself with a SymbolRegistrar, so adding one never means editing
// existing code. Symbols keep no state between calls.
class Symbol {
public:
    virtual ~Symbol() = default;

    // Stable lower case id, for example "bed_double".
    virtual std::string_view id() const = 0;
    // The kind of furniture it stands for, for example "bed". Several symbols can share a kind.
    virtual std::string_view kind() const = 0;
    // Short name for the app, for example "Double bed".
    virtual std::string_view name() const = 0;
    // The sizes it is believed at, in metres, with the front at +y: width across, depth front to back.
    virtual double minWidth() const = 0;
    virtual double maxWidth() const = 0;
    virtual double minDepth() const = 0;
    virtual double maxDepth() const = 0;
    // A typical height in metres, for a marker with no asset.
    virtual double height() const = 0;
    // The turn in degrees after which the drawing looks the same, for example 180 for a counter with its sink in
    // the middle. A symbol that looks different at every turn has 360, the default. Detection reports a
    // direction from 0 up to this number, since the drawing cannot say which equivalent direction is the front.
    virtual double rotationPeriod() const { return 360.0; }
    // Draws the symbol.
    virtual void draw(SymbolCanvas& canvas) const = 0;
};

// Adds a symbol to the registry. Returns false and drops it when its id is taken or not a well formed lower case
// name, or its kind is not.
bool registerSymbol(std::unique_ptr<Symbol> symbol);

// Registers a symbol while the program starts, for example
// const SymbolRegistrar registrar(std::make_unique<BedSymbol>());
struct SymbolRegistrar {
    explicit SymbolRegistrar(std::unique_ptr<Symbol> symbol);
};

// The symbol with this id. Null when there is none.
const Symbol* findSymbol(std::string_view id);

// Every registered symbol, sorted by id.
std::vector<const Symbol*> allSymbols();

// The kinds of furniture the set knows, sorted and without repeats.
std::vector<std::string> symbolKinds();

}
