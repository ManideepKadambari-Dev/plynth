#include "plynth/core/HalfTimber.h"

#include <cmath>
#include <memory>

namespace plynth {

namespace {

// Close studding: upright studs between the posts, with gaps about as wide as the studs.
class CloseStuddingPattern final : public HalfTimberPattern {
public:
    std::string_view id() const override { return "close_studding"; }
    std::string_view name() const override { return "Close studding"; }
    int sortKey() const override { return 30; }

    // Upright studs spread evenly across the bay.
    std::vector<TimberMember> members(const TimberBay& bay, const HalfTimber& timber) const override
    {
        const double width = bay.right - bay.left;
        const double w = timber.memberWidth;
        if (w <= 0.0 || width < 3.0 * w) return {};
        const int count = static_cast<int>(std::lround((width - w) / (2.0 * w)));
        std::vector<TimberMember> out;
        for (int k = 1; k <= count; ++k) {
            const double x = bay.left + width * k / (count + 1);
            out.push_back({{x, bay.bottom}, {x, bay.top}});
        }
        return out;
    }
};

const HalfTimberPatternRegistrar registrar(std::make_unique<CloseStuddingPattern>());

}

}
