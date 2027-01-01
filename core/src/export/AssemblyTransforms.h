#pragma once

#include <plynth/core/ExportAssembly.h>

#include <array>

namespace plynth {

// The transform of a 4 by 4 matrix given row by row with the position in the last column, in the building's frame.
AssemblyTransform transformOfMatrix(const std::array<double, 16>& m);

}
