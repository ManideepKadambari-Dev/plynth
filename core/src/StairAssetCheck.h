#pragma once

#include "plynth/core/Plan.h"
#include "plynth/core/Status.h"

#include <string>

namespace plynth {

// Checks the asset of a stair by the plan format 9 rules, giving InvalidValue with a plain sentence. base is the
// stair's place in the plan file for the "where" of the status, or empty when there is none.
Status checkStairAssetValues(const Stair& stair, const std::string& base);

}
