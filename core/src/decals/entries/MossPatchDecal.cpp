#include "decals/BasicDecalEntry.h"

#include <memory>

namespace plynth {

namespace {

const DecalEntryRegistrar registrar(
    std::make_unique<decals::BasicDecalEntry>("decal_moss_patch", "Moss patch", "dirt", 0.8, 0.6, true, true, false));

}

}
