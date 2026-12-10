#include "decals/BasicDecalEntry.h"

#include <memory>

namespace plynth {

namespace {

const DecalEntryRegistrar registrar(
    std::make_unique<decals::BasicDecalEntry>("decal_wall_crack", "Wall crack", "crack", 0.5, 1.2, true, false, false));

}

}
