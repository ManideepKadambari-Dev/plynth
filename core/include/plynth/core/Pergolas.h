#pragma once

#include "Plan.h"
#include "Status.h"

#include <string>

namespace plynth {

// Pergolas (plan 0.4.0, optional keys of format 10). The stream that fills this file adds the post layout, the part
// maker and the problem checks here.

// Says what is wrong with the values of a pergola as a plain sentence, with path in the status when it is not empty.
Status checkPergolaValues(const Pergola& pergola, const std::string& path);

}
