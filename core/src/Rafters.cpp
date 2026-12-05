#include "plynth/core/Rafters.h"

namespace plynth {

// Checks the rafter values. Filled in with the rafters themselves.
Status checkExposedRaftersValues(const ExposedRafters& rafters, const std::string& path)
{
    (void)rafters;
    (void)path;
    return {};
}

// No rafters are placed until they are built.
std::vector<RafterPlace> rafterLayout(const RoofInput& input, const std::vector<RoofFace>& faces,
                                      const ExposedRafters& rafters)
{
    (void)input;
    (void)faces;
    (void)rafters;
    return {};
}

}
