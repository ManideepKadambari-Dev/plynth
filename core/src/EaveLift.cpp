#include "plynth/core/EaveLift.h"

namespace plynth {

// Checks the eave lift values. Filled in with the lift itself.
Status checkEaveLift(const RoofSettings& settings, const std::string& path)
{
    (void)settings;
    (void)path;
    return {};
}

// Gives the faces back as they are until the lift is built.
std::vector<RoofFace> applyEaveLift(const RoofInput& input, std::vector<RoofFace> faces)
{
    (void)input;
    return faces;
}

}
