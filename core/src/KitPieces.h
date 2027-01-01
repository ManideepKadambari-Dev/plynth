#pragma once

#include "NotedScope.h"

#include "plynth/core/Kit.h"

#include <map>
#include <string>
#include <vector>

// The kit pieces of a whole building. Equal walls share the piece of the first one found, so a kit of a few floors alone
// would take its shapes from other walls.
namespace plynth {

struct KitPieces {
    std::vector<KitPiece> pieces;               // in the order found
    std::map<std::string, KitPlacement> first;  // the placement each piece was found at, by its id
};

using KitPieceScope = NotedScope<KitPieces>;

}
