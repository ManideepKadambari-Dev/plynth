#include "plynth/core/HalfTimber.h"

#include <memory>

namespace plynth {

namespace {

// A saltire cross in each bay: both diagonals.
class CrossPattern final : public HalfTimberPattern {
public:
    std::string_view id() const override { return "cross"; }
    std::string_view name() const override { return "Cross"; }
    int sortKey() const override { return 40; }

    // Both diagonals of the bay.
    std::vector<TimberMember> members(const TimberBay& bay, const HalfTimber& timber) const override
    {
        (void)timber;
        return {{{bay.left, bay.bottom}, {bay.right, bay.top}}, {{bay.right, bay.bottom}, {bay.left, bay.top}}};
    }
};

const HalfTimberPatternRegistrar registrar(std::make_unique<CrossPattern>());

}

}
