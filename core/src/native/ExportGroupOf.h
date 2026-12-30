#pragma once

#include "plynth/core/Exporter.h"
#include "plynth/core/native/NativeScene.h"

#include <vector>

namespace plynth {

// Which group of a plain export takes an object, by the order the exporter documents (Exporter.h): an exact member, a
// member of the whole kind, the first group whose filters take it, then the group that takes the rest. -1 for none.
int exportGroupOf(const std::vector<ExportGroup>& groups, const NativeInstance& instance);

}
