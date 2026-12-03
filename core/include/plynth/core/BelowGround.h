#pragma once

#include "Plan.h"
#include "Status.h"

#include <string>

namespace plynth {

// Floors below ground, light wells and stairs that go down (plan 0.4.0, optional keys of format 10). The stream that
// fills this file adds the light well part maker, the down stair target and the problem checks here.

// Says what is wrong with the values of a light well as a plain sentence, with path in the status when it is not empty.
Status checkLightWellValues(const LightWell& well, const std::string& path);

}
