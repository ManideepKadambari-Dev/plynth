#pragma once

#include "Plan.h"
#include "Status.h"

#include <string>

namespace plynth {

// Bands, cornices and opening surrounds (plan 0.4.0, optional keys of format 10). The stream that fills this file
// adds the part makers and the problem checks here.

// Says what is wrong with the values of a band as a plain sentence, with path in the status when it is not empty.
Status checkBandValues(const FacadeBand& band, const std::string& path);

// The same for the surround of an opening.
Status checkSurroundValues(const OpeningSurround& surround, const std::string& path);

}
