#pragma once

#include "BuildGeometry.h"
#include "Choices.h"
#include "Plan.h"
#include "Status.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Catalog doors and windows fitted into openings (DESIGN.md section 7.13a). An opening's frame names an asset
// and always wins. Otherwise, when picking is on, a rectangular door or window gets an asset of category
// "door" or "window" whose width and height need at most kMaxOpeningAssetStretch of stretch. Other shapes,
// plain openings and openings with no fitting asset keep the fill Plynth builds.
//
// Conventions for door and window assets: the front faces -Y like every asset, a door's leaf hangs on its
// left jamb seen from the front, and the asset's size is the size of the hole it fills.
//
// Fitting (plan format 9): the opening's fit says how the asset fills the opening (OpeningFit in Plan.h), its
// trim whether Plynth's frame, casing and sill are built, and its depth where across the wall it sits. Picking an
// asset (chooseOpeningAsset) does not depend on the fit.

inline constexpr double kMaxOpeningAssetStretch = 0.1;

inline constexpr std::string_view kDoorCategory = "door";
inline constexpr std::string_view kWindowCategory = "window";

// Where an opening's asset goes in the world: its pivot (bottom centre) at location, turned about Z by
// rotationZ (radians), scaled by scale along its own axes. scale.x below zero mirrors it, for a door that
// hangs on the other jamb.
struct OpeningAssetBuild {
    std::string asset;
    Vec3 location;
    double rotationZ = 0.0;
    Vec3 scale{1.0, 1.0, 1.0};

    bool operator==(const OpeningAssetBuild&) const = default;
};

// How much an asset of this size must be stretched to fill an opening: the larger of |width / opening width - 1|
// and |height / opening height - 1|, so 0.1 is 10 percent.
double openingAssetStretch(const Opening& opening, const ItemSize& size);

// The asset an opening gets: its frame when set, whatever the choices hold. Otherwise, when autoPick is on and
// the opening is a rectangular door or window with no registered fill (Facade.h, openingFill) that is no corner
// window (Plan.h Opening::corner), the asset of its
// category (kDoorCategory or kWindowCategory) with the least stretch, at most kMaxOpeningAssetStretch (with 1e-9
// to spare); with seed 0 the least stretch wins and ties go to the smaller id, with another seed seededChoice
// picks among all that fit, keyed by the opening id. Empty when none applies.
std::optional<std::string> chooseOpeningAsset(const Opening& opening, bool autoPick,
                                              const std::vector<AssetChoice>& assets, std::uint32_t seed);

// Places an asset of a size into an opening of a floor at a level with the stretch fit, as every plan before
// format 9 builds it. The pivot goes to the bottom centre of the opening on the wall's centre line:
// OpeningBuild::centre at Z = elevation plus the sill. Width and height are stretched to the opening, depth is
// kept.
// A door's front faces its swing side, and it is mirrored (scale.x below zero) when its hinge jamb is on the
// right seen from that side. A window's front faces outside: outsideOnRight is true when the wall's right side
// looks into no room, or when both sides or neither do, so a window between two rooms faces right.
OpeningAssetBuild openingAssetBuild(const OpeningBuild& opening, double elevation, std::string_view asset,
                                    const ItemSize& size, bool outsideOnRight);

// The same for every fit, one entry per copy (more than one only for repeat), left to right along the wall from
// its Start jamb. The turn and mirroring are as above. Then, by opening.fit:
//   Stretch          as openingAssetBuild.
//   KeepProportions  one scale on all axes, the smaller of opening width / width and opening height / height,
//                    the pivot at the opening's centre along the wall and on the sill.
//   Repeat           n = max(1, round(opening width / width)) copies, each stretched to opening width / n and to
//                    the height, depth kept, their centres opening width / n apart.
//   LeafOnly         stretched to the inner outline's box (OpeningBuild::innerOutline), the pivot on its bottom.
// Every copy's location is then moved opening.depth metres along OpeningBuild::right.
std::vector<OpeningAssetBuild> openingAssetBuilds(const OpeningBuild& opening, double elevation,
                                                  std::string_view asset, const ItemSize& size,
                                                  bool outsideOnRight);

// Says whether Plynth builds its frame round the catalog asset of an opening: trim.frame when set, otherwise true
// for the leaf_only fit and false for the others.
bool plynthFrameOn(const Opening& opening);

// The faces of a wall, for placing a door or window flush with one of them.
enum class OpeningFace { Centre, Outside, Inside };

// The depth that puts a door or window fillDepth metres deep flush with a face of its wall: 0 for the centre,
// otherwise half the wall's thickness less half fillDepth, toward the wall side that looks into no room for
// Outside (the right side when both or neither do, as for windows above) and the other side for Inside. Never
// beyond half the thickness. The CLI's "--depth outside" and the app's buttons use it.
double openingDepthAt(OpeningFace face, const Floor& floor, const Opening& opening, double fillDepth);

// The names used by the CLI for a face: "centre", "outside", "inside", and the face for a name. Empty for an
// unknown name.
std::string_view openingFaceName(OpeningFace face);
std::optional<OpeningFace> openingFaceFromName(std::string_view name);

// Checks the fitting a command would set on an opening of a floor: the format 9 rules of checkPlan, repeat only
// on a window, and depth within half its wall's thickness. InvalidValue with a plain sentence, for example
// "Repeat fits windows only." or "The depth 0.3 m is more than half the wall's thickness (0.1 m).".
Status checkOpeningFitting(const Floor& floor, const Opening& opening, OpeningFit fit, const OpeningTrim& trim,
                           const std::optional<double>& depth);

}
