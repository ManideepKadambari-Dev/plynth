#include "plynth/core/HalfTimber.h"

#include <memory>

namespace plynth {

namespace {

// Square panels: only the posts and rails, nothing inside the bays.
class PanelsPattern final : public HalfTimberPattern {
public:
    std::string_view id() const override { return "panels"; }
    std::string_view name() const override { return "Square panels"; }
    int sortKey() const override { return 10; }

    // No members inside a bay.
    std::vector<TimberMember> members(const TimberBay& bay, const HalfTimber& timber) const override
    {
        (void)bay;
        (void)timber;
        return {};
    }
};

const HalfTimberPatternRegistrar registrar(std::make_unique<PanelsPattern>());

}

}
