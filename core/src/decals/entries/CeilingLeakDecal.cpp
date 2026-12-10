#include "decals/BasicDecalEntry.h"

#include <memory>

namespace plynth {

namespace {

const DecalEntryRegistrar registrar(
    std::make_unique<decals::BasicDecalEntry>("decal_ceiling_leak", "Ceiling leak", "leak", 1.0, 1.0, false, false, true));

}

}
