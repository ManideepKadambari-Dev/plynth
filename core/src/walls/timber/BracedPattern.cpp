#include "plynth/core/HalfTimber.h"

#include <cmath>
#include <memory>

namespace plynth {

namespace {

// One diagonal brace in each bay, leaning one way and the other in turn along the wall.
class BracedPattern final : public HalfTimberPattern {
public:
    std::string_view id() const override { return "braced"; }
    std::string_view name() const override { return "Braced"; }
    int sortKey() const override { return 20; }

    // A brace from one bottom corner of the bay to the opposite top corner.
    std::vector<TimberMember> members(const TimberBay& bay, const HalfTimber& timber) const override
    {
        const double pitch = bay.right - bay.left + timber.memberWidth;
        const double middle = (bay.left + bay.right) / 2.0;
        const long slot = pitch > 0.0 ? static_cast<long>(std::floor(middle / pitch)) : 0;
        if (slot % 2 == 0) return {{{bay.left, bay.bottom}, {bay.right, bay.top}}};
        return {{{bay.right, bay.bottom}, {bay.left, bay.top}}};
    }
};

const HalfTimberPatternRegistrar registrar(std::make_unique<BracedPattern>());

}

}
