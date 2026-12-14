#pragma once

#include "DetailSizes.h"
#include "FinishSettings.h"
#include "Geometry.h"
#include "Plan.h"
#include "Status.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Architectural details (issue 298): the small parts that make a building look finished. Each one has a Plynth made
// version and a catalog asset swap (PartAssets.h, host "details", part id kDetailsPartId):
//   skirting, cornice, casing, sill  the trim of TrimSettings (Trim.h), now with rules per room type and edges rounded
//                                    by material; trim profiles are registry entries (TrimProfiles.h), the shadow gap,
//                                    weathered sill and slab edge profiles are among them
//   coping                           a coping on every flat roof parapet: the part maker "copings"
//   slab_edge                        a band at every floor line over the slab's edge: the part maker "slab_edges"
// Copings follow the parapet's outline grown by their overhang, so their corners are mitred and each is one closed
// solid; a slab edge is swept along the outside faces of the walls, mitred at the corners and stopped at openings.
// Sizes come from DetailSizes.h.

// The part id every detail asset is set on, for "plynth part asset" and the app's asset group.
inline constexpr std::string_view kDetailsPartId = "details";

// The asset roles of kDetailsPartId, as the host lists them.
inline constexpr std::string_view kSkirtingRole = "skirting";
inline constexpr std::string_view kCorniceRole = "cornice";
inline constexpr std::string_view kCasingRole = "casing";
inline constexpr std::string_view kSillRole = "sill";
inline constexpr std::string_view kCopingRole = "coping";
inline constexpr std::string_view kSlabEdgeRole = "slab_edge";

// The asset field of one detail role. Null for an unknown role.
std::optional<PartAsset>* detailAssetField(PlanDetails& details, std::string_view role);
const std::optional<PartAsset>* detailAssetField(const PlanDetails& details, std::string_view role);

// What a material is made of, for how round its edges are. Names: "metal", "glass", "timber", "plaster", "brick",
// "tile", "stone", "concrete", "other".
enum class BevelClass { Metal, Glass, Timber, Plaster, Brick, Tile, Stone, Concrete, Other };

std::string_view bevelClassName(BevelClass bevelClass);

// The class of a material id by the words in it, checked in this order: metal (steel, metal, alumin, iron, brass,
// copper, zinc, chrome, bronze), glass (glass, glazing), timber (wood, oak, pine, timber, walnut, plank, teak, birch,
// maple, cedar, bamboo), stone (stone, marble, granite, slate, limestone, sandstone, travertine, terrazzo), concrete
// (concrete, cement), brick (brick), tile (tile, ceramic, porcelain), plaster (paint, plaster, render, stucco, gypsum).
// Case is ignored. Other when none matches or the id is empty.
BevelClass bevelClassOf(std::string_view materialId);

// How far the edges of a part of this class are rounded, in metres (DetailSizes.h): metal 0.5 mm, glass 0.3 mm,
// timber 2 mm, plaster and brick 3 mm, tile 1 mm, stone and concrete 5 mm, other 2 mm.
double materialBevel(BevelClass bevelClass);

// The rounding a trim profile of this material gets: materialBevel, at most kMaxTrimBevel.
double trimBevel(std::string_view materialId);

// A profile outline (TrimProfiles.h, anticlockwise with y up, x out from the wall) with its outer corners cut by a
// chamfer of size on each side, as a real board's arris. A corner is cut when it turns outward by more than 20
// degrees, lies off the wall (x above 1e-6), both its edges are at least 2.5 times size long, and it is not held:
// keepBottom keeps the corners at y 0 (a skirting standing on the floor) and keepTop those at the outline's top (a
// cornice against the ceiling). The outline as it is when size is not above 1e-5.
std::vector<Vec2> bevelledOutline(const std::vector<Vec2>& outline, double size, bool keepBottom, bool keepTop);

// The built-in rule for skirting or a cornice in a room type: off for skirting and cornices in wet rooms, where tiles
// run to the floor and moisture rules out plaster mouldings (bathroom, washroom, toilet, wc, shower, ensuite, laundry,
// utility), and in service rooms (storage, garage, plant, store), on everywhere else and for a room without a type.
// Only skirting and cornices have rules: every other kind is true.
bool builtInRoomTrim(const std::optional<std::string>& roomType, TrimKind kind);

// Whether rooms of this type get skirting or a cornice: the plan's RoomTypeTrim entry for the type when it sets the
// kind, else builtInRoomTrim.
bool roomGetsTrim(const PlanDetails& details, const std::optional<std::string>& roomType, TrimKind kind);

// The plan's entry for a room type. Null when there is none.
const RoomTypeTrim* findRoomTypeTrim(const PlanDetails& details, std::string_view roomType);

// Checks the details: coping thickness kMinCopingThickness to kMaxCopingThickness and overhang kMinCopingOverhang to
// kMaxCopingOverhang, slab edge height kMinSlabEdgeHeight to kMaxSlabEdgeHeight and depth kMinSlabEdgeDepth to
// kMaxSlabEdgeDepth, the slab edge profile a well formed lower case name, materials and room types valid names, each
// room type once, every asset by checkPartAssetValues. InvalidValue with path in the status.
Status checkPlanDetails(const PlanDetails& details, const std::string& path);

// True when the details are the defaults, so the plan leaves them out of its file.
bool isDefaultDetails(const PlanDetails& details);

// The details a style preset brings (Styles.h applyStyle), by its id: "modern" turns slab edge bands on with the
// slab edge profile and keeps copings; "cottage" keeps copings with a deeper overhang of 0.06 m; "industrial" turns
// copings off (a metal capping is a catalog asset) and slab edges off. Empty for any other id, which leaves the
// details as they are.
std::optional<PlanDetails> styleDetails(std::string_view styleId, const PlanDetails& current);

}
