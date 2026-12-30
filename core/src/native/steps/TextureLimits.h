#pragma once

#include "plynth/core/ExportBudget.h"
#include "plynth/core/native/NativeScene.h"

#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

// The rules of the texture size limits a user or a quality target sets (ExportBudget.h), apart from the step that applies
// them. Without a limit no picture is touched.
namespace plynth::nativelimits {

// What shows a material or a picture.
struct Usage {
    bool shell = false;           // a wall, a floor, a roof, or nothing at all
    bool hero = false;            // a surface the user marked to keep its size
    bool decal = true;            // only decals show it
    bool small = true;            // only assets whose largest side is at most kSmallItemSize show it
    std::set<std::string> kinds;  // the kinds of part that show it, as kPartTextureKinds names them
};

// True when the budget asks for any limit.
bool hasLimits(const ExportBudget& budget);

// The kind of part an object of a plynth_kind counts as: "" for the shell, its own name for the named kinds, else "part".
std::string partKindOf(const std::string& kind);

// How each material of the scene is used, in the order of scene.materials.
std::vector<Usage> materialUsage(const NativeScene& scene, const std::vector<std::string>& heroMaterials);

// Two users of one picture together.
Usage together(const Usage& a, const Usage& b);

// The limit the size of the user's kinds of part gives, the largest of them; none when the shell shows it too or a kind
// has no size.
std::optional<int> partLimit(const Usage& usage, const PartTextureBudget& parts);

// The largest side a picture may have: the strictest of the general limit, the small item limit and the part limit. Hero
// surfaces only have the general one, and a picture only decals show has none.
std::optional<int> limitFor(const Usage& usage, const ExportBudget& budget);

// The size a picture is written at. One within the limit keeps its size. A larger one gets the limit as its longer side and
// the nearest power of two for the other.
std::pair<int, int> limitedSize(int width, int height, int limit);

// The kind of part a picture with a part limit is reported under: the one with the largest size, the first by name on a tie.
std::string reportedKind(const Usage& usage, const PartTextureBudget& parts);

}
