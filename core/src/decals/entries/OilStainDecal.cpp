#include "decals/BasicDecalEntry.h"

#include <memory>

namespace plynth {

namespace {

const DecalEntryRegistrar registrar(
    std::make_unique<decals::BasicDecalEntry>("decal_oil_stain", "Oil stain", "stain", 0.8, 0.6, false, true, false));

}

}
