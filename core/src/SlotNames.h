#pragma once

#include "NotedScope.h"

#include <map>
#include <string>

// The names material slots got in a plan of the whole building. A slot gets its material's name as an ending only when
// it shows two or more materials in the building, so a plan of a few floors alone would name slots otherwise.
namespace plynth {

// The final names by base name and then by material.
using SlotNames = std::map<std::string, std::map<std::string, std::string>>;

// A material a slot did not show before gets its name as an ending, and a slot that was not there keeps its plain name.
using SlotNameScope = NotedScope<SlotNames>;

}
