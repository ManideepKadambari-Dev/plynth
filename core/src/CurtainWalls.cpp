#include "plynth/core/CurtainWalls.h"

namespace plynth {

// Stub until the curtain wall stream: every grid is accepted.
Status checkCurtainGrid(const CurtainGrid& grid, const std::string& path)
{
    (void)grid;
    (void)path;
    return {};
}

// Stub until the curtain wall stream: an empty layout.
CurtainLayout curtainLayout(const CurtainGrid& grid, double length, double height,
                            const std::vector<std::pair<double, double>>& breaks)
{
    (void)grid;
    (void)length;
    (void)height;
    (void)breaks;
    return {};
}

}
