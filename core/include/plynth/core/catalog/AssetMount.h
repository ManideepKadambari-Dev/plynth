#pragma once

#include "../BlenderJob.h"
#include "../Status.h"
#include "AssetLight.h"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// How an asset is meant to be fixed (issue 293): hung from a ceiling, fixed to a wall, or standing on a floor or a
// table. Unknown when neither its words nor its shape say.
enum class MountKind { Unknown, Ceiling, Wall, Stand };

// A side of an asset in its own frame (AssetLight.h): top is +z, bottom -z, back +y, front -y, left -x and right +x
// (left and right as seen when looking at its front).
enum class MountFace { Top, Bottom, Back, Front, Left, Right };

// The lower case names used in info.json and by the CLI: "unknown", "ceiling", "wall", "stand".
std::string_view mountKindName(MountKind kind);
std::optional<MountKind> mountKindFromName(std::string_view name);

// The lower case names: "top", "bottom", "back", "front", "left", "right".
std::string_view mountFaceName(MountFace face);
std::optional<MountFace> mountFaceFromName(std::string_view name);

// The face that must carry the mount for a kind: top for a ceiling item, back for a wall item, bottom for a standing
// one. Empty for Unknown.
std::optional<MountFace> expectedMountFace(MountKind kind);

// The kind a set of words points to: the store's own category (such as BlenderKit's "ceiling-light"), the asset's
// categories and tags, and its name. Each text is split into words. "pendant", "chandelier", "ceiling",
// "suspension" and "hanging" say Ceiling; "sconce", or "wall" with a light word, a mirror, clock, picture or painting
// say Wall; "floor", "table", "desk", "bedside" or "standing" with a light word, or "torchiere" or "bollard", say Stand. The first
// text that names exactly one kind wins, in the order store category, categories, tags, name. Unknown when none does.
MountKind mountKindFromWords(std::string_view storeCategory, const std::vector<std::string>& categories,
                             const std::vector<std::string>& tags, std::string_view name);

// Quarter turns in degrees about X, then Y, then Z (world axes), each 0, 90, 180 or 270, as the cleanup job and
// "assets orient" apply them.
using QuarterTurns = std::array<int, 3>;

// Turns a direction or position by quarter turns.
std::array<double, 3> turnVector(const std::array<double, 3>& v, const QuarterTurns& turns);

// The face an asset's face becomes after the turns.
MountFace turnedFace(MountFace face, const QuarterTurns& turns);

// The quarter turns that bring a face to the expected face of a kind: the fewest turns that are not 0, then the
// smallest total. For a wall item the top is kept up when that is possible; for the others the front is kept
// facing front when that is possible. All 0 when the face is already right or the kind is Unknown.
QuarterTurns mountTurns(MountFace face, MountKind kind);

// The quarter turns that make the given side the front (-y) and the given side the top (+z), as they are stored.
// Empty when the two sides are the same or opposite, because a top must be at a right angle to the front. All 0
// when the asset already faces that way. Chosen by the fewest turns, then the smallest total.
std::optional<QuarterTurns> turnsForFrontAndTop(MountFace front, MountFace top);

// What the mount check found for an asset, kept as info.json "mount".
struct AssetMount {
    MountKind kind = MountKind::Unknown;
    // Where the mount is now, in the asset's frame as it is stored. Empty when it was not found.
    std::optional<MountFace> face;
    double confidence = 0.0;    // 0 to 1: how sure the check is of face
    QuarterTurns turns{0, 0, 0}; // what would put face where kind needs it; all 0 when it is right
    // The turns the import applied by itself, all 0 when it applied none.
    QuarterTurns applied{0, 0, 0};
    std::string reason;          // one plain sentence on what was found

    bool operator==(const AssetMount&) const = default;
};

// A mount is applied at import only when its kind came from the words (not Unknown) and confidence is at least this.
inline constexpr double kMountApplyConfidence = 0.6;

// Says whether the check proposes a turn: a face was found and it is not where its kind needs it.
bool mountProposesTurn(const AssetMount& mount);

// Says whether a mount still needs turning: the check proposes a turn and is at least kMountApplyConfidence sure.
bool mountNeedsTurn(const AssetMount& mount);

// Says whether the check proposes a turn but is less than kMountApplyConfidence sure of it. Such a proposal is shown
// as unsure and never warned about on items or in the lamp report's problems.
bool mountUnsure(const AssetMount& mount);

// The file form and back. mountFromJson gives BadFile with a JSON pointer below where.
Json mountToJson(const AssetMount& mount);
Status mountFromJson(const Json& json, const std::string& where, AssetMount& mount);

// The mount after the asset was turned by these quarter turns: the face moves with it, the turns still needed are
// worked out again, and applied is left as it was.
AssetMount turnedMount(const AssetMount& mount, const QuarterTurns& turns);

// A light that follows its asset when the asset is turned: offset and facing are turned, and the offset is moved so
// it stays at the same place on the model, whose pivot is the bottom centre of its box before (oldHeight) and after
// (newHeight) the turn.
AssetLight turnedLight(const AssetLight& light, const QuarterTurns& turns, double oldHeight, double newHeight);

// A measured piece that follows its asset when the asset is turned, the same way as turnedLight: its centre turns and
// moves with the pivot, and its box takes the turned sizes.
AssetPiece turnedPiece(const AssetPiece& piece, const QuarterTurns& turns, double oldHeight, double newHeight);

}
