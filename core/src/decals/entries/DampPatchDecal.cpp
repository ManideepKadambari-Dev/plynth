#include "decals/BasicDecalEntry.h"

#include <memory>

namespace plynth {

namespace {

const DecalEntryRegistrar registrar(
    std::make_unique<decals::BasicDecalEntry>("decal_damp_patch", "Damp patch", "stain", 1.0, 0.8, true, false, true));

}

}
