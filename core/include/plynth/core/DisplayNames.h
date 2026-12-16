#pragma once

#include "Plan.h"

#include <string>
#include <string_view>

namespace plynth {

class AssetCatalog;
class MaterialCatalog;

// Issues 305 and 315: the names the app shows in place of ids. Ids stay in tooltips and in the CLI.

// Words for an id or raw name: "oak_planks" gives "Oak planks" (catalogNameFromStem).
std::string wordsFromId(std::string_view id);

// A material's or asset's name: the catalog's name when catalog is given and has the id, otherwise wordsFromId.
std::string materialDisplayName(const MaterialCatalog* catalog, std::string_view id);
std::string assetDisplayName(const AssetCatalog* catalog, std::string_view id);

// A floor's name, or "Floor N" by its place from the lowest when the name is empty. Never the id.
std::string floorDisplayName(const Plan& plan, const Floor& floor);

// A room's name: roomTypeName of its type, with a number when earlier rooms of its floor show the same name
// ("Bedroom", "Bedroom 2").
std::string roomDisplayName(const Floor& floor, const Room& room);

}
