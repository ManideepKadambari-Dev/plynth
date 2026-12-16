#include "plynth/core/DisplayNames.h"

#include "plynth/core/RoomTypes.h"
#include "plynth/core/catalog/AssetCatalog.h"
#include "plynth/core/catalog/CatalogNames.h"
#include "plynth/core/catalog/MaterialCatalog.h"

namespace plynth {

// Words for an id: "oak_planks" gives "Oak planks".
std::string wordsFromId(std::string_view id)
{
    return catalogNameFromStem(id);
}

// A material's name from the catalog, or words made from its id.
std::string materialDisplayName(const MaterialCatalog* catalog, std::string_view id)
{
    if (catalog != nullptr) {
        if (const auto record = catalog->material(id); record && !record->name.empty()) return record->name;
    }
    return wordsFromId(id);
}

// An asset's name from the catalog, or words made from its id.
std::string assetDisplayName(const AssetCatalog* catalog, std::string_view id)
{
    if (catalog != nullptr) {
        if (const auto record = catalog->asset(id); record && !record->name.empty()) return record->name;
    }
    return wordsFromId(id);
}

// A floor's own name, or "Floor N" by its place from the lowest floor.
std::string floorDisplayName(const Plan& plan, const Floor& floor)
{
    if (!floor.name.empty()) return floor.name;
    const auto index = floorIndex(plan, floor.id);
    return "Floor " + std::to_string(index ? *index + 1 : std::size_t{1});
}

// A room's name, numbered when an earlier room of its floor has the same name.
std::string roomDisplayName(const Floor& floor, const Room& room)
{
    const std::string base = roomTypeName(room.type);
    int number = 0;
    bool found = false;
    for (const Room& other : floor.rooms) {
        if (roomTypeName(other.type) == base) ++number;
        if (other.id == room.id) {
            found = true;
            break;
        }
    }
    if (!found || number <= 1) return base;
    return base + " " + std::to_string(number);
}

}
