#include "decals/BasicDecalEntry.h"

#include <memory>

namespace plynth {

namespace {

const DecalEntryRegistrar registrar(
    std::make_unique<decals::BasicDecalEntry>("decal_leak_streaks", "Leak streaks", "leak", 0.8, 1.0, true, false, false));

}

}
