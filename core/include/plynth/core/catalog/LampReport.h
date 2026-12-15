#pragma once

#include "../BlenderJob.h"
#include "AssetInfo.h"
#include "AssetLight.h"
#include "AssetMount.h"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Issue 296: what Plynth found on a lamp asset after its import, so a lamp that hangs the wrong way, has no bulb or
// shines from outside its bulb is seen without looking at it in an engine. "plynth assets lamps" shows it.

// One thing wrong with a lamp asset. The codes:
//   not_checked         the mount check has not run on it
//   no_mount            the mount check found no face it is fixed by
//   needs_turn          its mounting face is not where its kind needs it (top, back or bottom)
//   no_light            it carries no light
//   not_measured        its lights have bulb slots but its pieces were never measured
//   no_bulb             a light's bulb slots have no piece
//   light_outside_bulb  a light sits outside every bulb piece of its slots
//   too_few_lights      it has more bulb pieces than lights
// A note uses the same form and is not a problem:
//   mount_unsure        the mount check proposes a turn but is less than kMountApplyConfidence sure of it
struct LampProblem {
    std::string code;
    std::string message;

    bool operator==(const LampProblem&) const = default;
};

// The report of one lamp asset.
struct LampReport {
    std::string assetId;
    std::optional<AssetMount> mount;  // empty when the mount check has not run
    std::vector<AssetPiece> bulbs;    // the separate pieces of every bulb slot of its lights, touching ones joined
    std::vector<AssetLight> lights;
    std::vector<LampProblem> problems; // in the order of the codes above
    std::vector<LampProblem> notes;    // what is worth a look but not wrong, such as an unsure mount proposal

    bool operator==(const LampReport&) const = default;
};

// How far in metres a light may stand outside its bulb's box and still count as inside it: rounding, and the glass
// of a bulb whose light sits right at its surface.
inline constexpr double kBulbInsideTolerance = 0.01;

// The category id that marks an asset as a lamp.
inline constexpr std::string_view kLampCategory = "lamp";

// Says whether a point lies inside a piece's box, give or take kBulbInsideTolerance.
bool pointInPiece(const std::array<double, 3>& point, const AssetPiece& piece);

// The shape a light shines from, as the report names it: "tube" for a point light with a length, else its type
// ("point", "spot" or "rect").
std::string lampLightShape(const AssetLight& light);

// Works out the report of a lamp from what its info.json holds: the mount check's result, its lights and the measured
// pieces of its materials (empty when they were never measured).
LampReport lampReport(std::string_view assetId, const std::optional<AssetMount>& mount, const std::vector<AssetLight>& lights,
                      const std::optional<std::vector<AssetMaterialPieces>>& pieces);

// The report of an asset from its info.json.
LampReport lampReportOf(const AssetInfo& info);

// Says whether an asset counts as a lamp for the report: it is in the lamp category or carries a light.
bool isLampAsset(const AssetInfo& info);

// The answer form of a report: asset, ok (no problems), mount (or null), bulbs, lights, problems and notes. Lengths in
// metres, positions in the asset's own frame (x right, y back, z up, from its bottom centre).
Json lampReportToJson(const LampReport& report);

}
