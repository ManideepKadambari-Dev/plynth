#pragma once

#include "../BuildProblem.h"
#include "../Plan.h"
#include "../Status.h"
#include "AssetInfo.h"

#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// What a placed asset's material slots and parts are, from its catalog entry, for the app's Look group and the
// CLI's "item look". Slots are AssetInfo::materials; parts are AssetInfo::parts.

// Checks that an asset has a material slot of this name. NotFound "The asset sofa has no material called Fabric.
// It has: Fabric, Wood." naming them.
Status checkItemSlot(const AssetInfo& asset, std::string_view slot);

// Checks that an asset has a part of this name. NotFound naming the parts it has. InvalidValue "This asset was
// imported before parts were listed. Refresh it in the Assets window first." when its parts are unknown.
Status checkItemPart(const AssetInfo& asset, std::string_view part);

// The look problems of an item whose asset is known, found by core in step "check", in this order:
// item_slot_missing (warning: a slot of Item::materials is not in the asset any more; the material is not put on)
// and item_part_missing (warning: a hidden part is not in the asset any more). Each with the floor, the item and
// step kCheckStep. An asset whose parts are unknown gives no item_part_missing.
std::vector<BuildProblem> itemLookProblems(const Floor& floor, const Item& item, const AssetInfo& asset);

}
