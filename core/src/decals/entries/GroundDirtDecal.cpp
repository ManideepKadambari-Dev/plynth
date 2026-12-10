#include "decals/BasicDecalEntry.h"

#include <memory>

namespace plynth {

namespace {

const DecalEntryRegistrar registrar(
    std::make_unique<decals::BasicDecalEntry>("decal_ground_dirt", "Ground dirt", "dirt", 1.6, 0.5, true, false, false));

}

}
