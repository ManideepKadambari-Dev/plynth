#include "decals/BasicDecalEntry.h"

#include <memory>

namespace plynth {

namespace {

const DecalEntryRegistrar registrar(
    std::make_unique<decals::BasicDecalEntry>("decal_rust_streak", "Rust streak", "stain", 0.3, 1.2, true, false, false));

}

}
