#include "decals/BasicDecalEntry.h"

#include <memory>

namespace plynth {

namespace {

const DecalEntryRegistrar registrar(
    std::make_unique<decals::BasicDecalEntry>("decal_floor_crack", "Floor crack", "crack", 1.2, 0.5, false, true, false));

}

}
