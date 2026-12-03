#pragma once

#include "Plan.h"
#include "Status.h"

#include <string>

namespace plynth {

// Columns and open walls (plan 0.4.0, optional keys of format 10). The stream that fills this file adds the column
// shape registry, the part makers and the problem checks here.

// Says what is wrong with the values of a column as a plain sentence, with path in the status when it is not empty.
Status checkColumnValues(const Column& column, const std::string& path);

// The same for the kind and beam of a wall: a beam only on an open wall.
Status checkOpenWallValues(const Wall& wall, const std::string& path);

}
