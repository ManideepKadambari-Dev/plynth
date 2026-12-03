#pragma once

#include "Plan.h"
#include "Status.h"

#include <string>

namespace plynth {

// Awnings (plan 0.4.0, optional keys of format 10). The stream that fills this file adds the awning style registry,
// the part maker and the problem checks here.

// Says what is wrong with the values of an awning as a plain sentence, with path in the status when it is not empty.
Status checkAwningValues(const Awning& awning, const std::string& path);

}
