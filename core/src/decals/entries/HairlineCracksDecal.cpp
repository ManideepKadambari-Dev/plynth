#include "decals/BasicDecalEntry.h"

#include <memory>

namespace plynth {

namespace {

const DecalEntryRegistrar registrar(
    std::make_unique<decals::BasicDecalEntry>("decal_hairline_cracks", "Hairline cracks", "crack", 0.9, 0.9, true, true, true));

}

}
