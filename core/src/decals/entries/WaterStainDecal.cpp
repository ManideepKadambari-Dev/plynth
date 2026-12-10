#include "decals/BasicDecalEntry.h"

#include <memory>

namespace plynth {

namespace {

const DecalEntryRegistrar registrar(
    std::make_unique<decals::BasicDecalEntry>("decal_water_stain", "Water stain", "stain", 0.9, 0.9, true, false, true));

}

}
